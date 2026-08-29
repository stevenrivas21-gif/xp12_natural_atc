/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/radio.hpp"

#include "atc/brain.hpp"
#include "atc/brief.hpp"
#include "atc/session.hpp"
#include "atc/spoken.hpp"
#include "audio/audio_player.hpp"
#include "audio/audio_recorder.hpp"
#include "audio/timescale.hpp"
#include "core/dispatch.hpp"
#include "core/logging.hpp"
#include "net/mistral.hpp"
#include "persist/settings.hpp"
#include "sim/traffic_context.hpp"
#include "sim/xplane_context.hpp"

#include <XPLMProcessing.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace atc::radio {
namespace {

std::atomic<Status> status_{Status::Idle};
std::vector<Entry> log_;
std::string last_error_;
std::mutex log_mutex_;

// Guards against a second transmission being started while one is still
// in flight. The pilot can hold the button again, but nothing happens
// until the controller has finished answering - same as a real radio.
std::atomic<bool> busy_{false};
bool recording_ = false;

constexpr float kMinTransmissionSecs = 0.35f;
constexpr float kMaxTransmissionSecs = 30.0f;

void set_error(const std::string &e) {
  std::lock_guard<std::mutex> lock(log_mutex_);
  last_error_ = e;
}

void add_entry(Entry e) {
  std::lock_guard<std::mutex> lock(log_mutex_);
  log_.push_back(std::move(e));
  constexpr size_t kMax = 200;
  if (log_.size() > kMax)
    log_.erase(log_.begin(), log_.begin() + static_cast<long>(log_.size() - kMax));
}

double now_secs() { return static_cast<double>(XPLMGetElapsedTime()); }

// Device capture runs at 44.1 or 48 kHz; the transcriber wants 16 kHz
// mono float. Linear interpolation is more than enough for speech that
// is about to be band-limited by a radio effect anyway.
std::vector<float> to_16k_float(const std::vector<int16_t> &pcm,
                                unsigned rate) {
  if (pcm.empty() || rate == 0)
    return {};
  if (rate == 16000) {
    std::vector<float> out(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i)
      out[i] = pcm[i] / 32768.0f;
    return out;
  }
  const double ratio = 16000.0 / static_cast<double>(rate);
  const size_t out_len = static_cast<size_t>(pcm.size() * ratio);
  std::vector<float> out(out_len);
  for (size_t i = 0; i < out_len; ++i) {
    const double src = static_cast<double>(i) / ratio;
    const size_t i0 = static_cast<size_t>(src);
    const size_t i1 = std::min(i0 + 1, pcm.size() - 1);
    const double frac = src - static_cast<double>(i0);
    const double v = pcm[i0] * (1.0 - frac) + pcm[i1] * frac;
    out[i] = static_cast<float>(v / 32768.0);
  }
  return out;
}

bool radio_is_usable(const xplane_context::XPlaneContext &ctx,
                     std::string &why) {
  if (!net::mistral::has_api_key()) {
    why = "No Mistral API key. Open Settings and paste your key.";
    return false;
  }
  if (!settings::skip_radio_power_check() && !ctx.com_radio_powered) {
    why = "The COM radio is not powered. Turn on the avionics, or switch off "
          "the radio power check in Settings.";
    return false;
  }
  return true;
}

// ── Step 4: speak the reply ─────────────────────────────────────

std::string voice_for(Facility f) {
  switch (f) {
  case Facility::Ground:
  case Facility::Delivery:
    return settings::voice_ground();
  case Facility::Approach:
  case Facility::Departure:
  case Facility::Center:
    return settings::voice_center();
  default:
    return settings::voice_tower();
  }
}

void finish(bool spoke_ok) {
  (void)spoke_ok;
  busy_.store(false);
  status_.store(Status::Idle);
}

void speak_reply(const brain::Reply &reply, Facility facility) {
  net::mistral::Error err;
  uint32_t rate = 0;
  std::vector<int16_t> pcm =
      net::mistral::speak(reply.speech, voice_for(facility), rate, err);

  if (pcm.empty()) {
    // The words are already committed and shown in the transcript, so the
    // pilot is not left guessing - but they should hear that something
    // came through and failed, the way a broken transmission sounds.
    dispatch::on_main([err] {
      set_error(err.message.empty() ? "The controller's voice could not be "
                                      "synthesised."
                                    : err.message);
      audio_player::play_squelch_burst(settings::active_com());
      finish(false);
    });
    return;
  }

  pcm = audio::change_rate(pcm, rate, settings::speech_rate());

  dispatch::on_main([pcm = std::move(pcm), rate] {
    audio_player::play_pcm(pcm, rate, 1, settings::volume());
    status_.store(Status::Transmitting);
    busy_.store(false);
  });
}

// ── Step 3: work out the reply ──────────────────────────────────

void think(Brief brief, std::vector<Turn> history, std::string transcript) {
  const brain::Reply reply = brain::respond(brief, history, transcript);

  dispatch::on_main([brief = std::move(brief), reply, transcript]() mutable {
    // The pilot's own transmission goes in the log first, so the order
    // reads the way it was heard.
    add_entry(Entry{true, "You", transcript, "", false});
    add_turn(true, transcript, brief.controller.name, now_secs());

    if (!reply.spoke) {
      finish(false);
      return;
    }

    // A callsign the model heard is only adopted when it really is in
    // what the pilot said - the model does not get to name the aircraft.
    if (!reply.heard_callsign.empty() && !callsign_known(brief.controller) &&
        spoken::callsign_matches(transcript, reply.heard_callsign)) {
      remember_callsign(brief.controller,
                        spoken::callsign_key(reply.heard_callsign),
                        reply.heard_callsign);
    }

    commit(reply.action, brief.proposal, state().assign);

    Entry e;
    e.from_pilot = false;
    e.speaker = reply.controller.empty() ? "ATC" : reply.controller;
    e.text = reply.display;
    e.note = reply.understood;
    e.degraded = reply.used_fallback;
    add_entry(e);
    add_turn(false, reply.display, reply.controller, now_secs());

    if (reply.used_fallback && !reply.diagnostic.empty())
      logging::info("radio: spoke the fallback (%s)", reply.diagnostic.c_str());

    const Facility facility = brief.controller.facility;
    dispatch::async([reply, facility] { speak_reply(reply, facility); });
  });
}

// ── Step 2: transcript in hand, build the brief ─────────────────

void on_transcript(const std::string &text) {
  if (text.empty()) {
    set_error("Nothing was heard on that transmission.");
    audio_player::play_squelch_burst(settings::active_com());
    finish(false);
    return;
  }

  const auto &ctx = xplane_context::get();
  Brief brief = build(ctx, traffic_context::current(), text);

  if (!brief.controller.valid()) {
    // Transmitting on a frequency nobody is listening on. Silence is the
    // correct answer, and it is also the honest one.
    add_entry(Entry{true, "You", text, "", false});
    add_entry(Entry{false, "--",
                    "(no reply - nobody is on this frequency)", "", false});
    finish(false);
    return;
  }

  std::vector<Turn> history = state().history;
  dispatch::async([brief = std::move(brief), history = std::move(history),
                   text]() mutable {
    think(std::move(brief), std::move(history), text);
  });
}

// ── Step 1: audio in hand, transcribe ───────────────────────────

void transcribe_and_continue(std::vector<float> pcm, std::string bias) {
  net::mistral::Error err;
  const std::string text = net::mistral::transcribe(pcm, bias, err);
  dispatch::on_main([text, err] {
    if (err.failed)
      set_error(err.message);
    on_transcript(text);
  });
}

} // namespace

void init() {
  status_.store(Status::Idle);
  busy_.store(false);
  recording_ = false;
}

void stop() {
  if (recording_) {
    audio_recorder::stop_recording();
    recording_ = false;
  }
}

void on_ptt_pressed() {
  if (busy_.load()) {
    logging::info("radio: transmit blocked - still handling the last call");
    return;
  }
  const auto &ctx = xplane_context::get();
  std::string why;
  if (!radio_is_usable(ctx, why)) {
    set_error(why);
    return;
  }
  set_error("");
  audio_recorder::start_recording();
  recording_ = true;
  status_.store(Status::Listening);
  audio_player::play_ptt_click();
}

void on_ptt_released() {
  if (!recording_)
    return;
  recording_ = false;
  audio_recorder::stop_recording();

  const float secs = audio_recorder::duration_seconds();
  if (secs < kMinTransmissionSecs) {
    // A stray tap on the button, not a transmission.
    audio_recorder::take_pcm();
    status_.store(Status::Idle);
    return;
  }
  if (secs > kMaxTransmissionSecs) {
    audio_recorder::take_pcm();
    set_error("That transmission was too long - keep it under half a minute.");
    status_.store(Status::Idle);
    return;
  }

  const unsigned rate = audio_recorder::sample_rate_hz();
  std::vector<float> pcm = to_16k_float(audio_recorder::take_pcm(), rate);
  if (pcm.empty()) {
    set_error("The microphone produced no audio. Check the input device and "
              "microphone permission.");
    status_.store(Status::Idle);
    return;
  }

  busy_.store(true);
  status_.store(Status::Thinking);
  audio_player::play_ptt_click();

  const Brief brief =
      build(xplane_context::get(), traffic_context::current(), "");
  std::string bias = brain::transcription_bias(brief);
  dispatch::async([pcm = std::move(pcm), bias = std::move(bias)]() mutable {
    transcribe_and_continue(std::move(pcm), std::move(bias));
  });
}

void submit_text(const std::string &text) {
  if (text.empty() || busy_.load())
    return;
  const auto &ctx = xplane_context::get();
  std::string why;
  if (!radio_is_usable(ctx, why)) {
    set_error(why);
    return;
  }
  set_error("");
  busy_.store(true);
  status_.store(Status::Thinking);
  on_transcript(text);
}

void update() {
  // Playback finishing is the end of the exchange.
  if (status_.load() == Status::Transmitting && !audio_player::is_playing())
    status_.store(Status::Idle);
}

Status status() { return status_.load(); }

const char *status_label() {
  switch (status_.load()) {
  case Status::Listening:
    return "Listening";
  case Status::Thinking:
    return "Working";
  case Status::Transmitting:
    return "Receiving";
  case Status::Idle:
    break;
  }
  return "Ready";
}

const std::vector<Entry> &log() { return log_; }

void clear_log() {
  std::lock_guard<std::mutex> lock(log_mutex_);
  log_.clear();
}

std::string last_error() {
  std::lock_guard<std::mutex> lock(log_mutex_);
  return last_error_;
}

} // namespace atc::radio

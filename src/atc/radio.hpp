/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_RADIO_HPP
#define ATC_RADIO_HPP

#include <string>
#include <vector>

// The pilot-facing side of the radio: what happens between pressing the
// transmit button and hearing an answer.
//
// The pipeline alternates between threads on purpose. Capture and
// playback need the X-Plane main thread; transcription, the model and
// speech synthesis are network calls that must never touch it. Each hop
// goes through dispatch, and the sim state a step depends on is read on
// the main thread and carried into the worker as a copy.
namespace atc::radio {

enum class Status {
  Idle,
  Listening,   // transmit button held, microphone open
  Thinking,    // transcribing and working out the reply
  Transmitting // the controller is speaking
};

void init();
void stop();

// Called every flight loop from the main thread.
void update();

void on_ptt_pressed();
void on_ptt_released();

// Feed a typed transmission through everything downstream of the
// microphone. Same pipeline, same reply, no speech recognition.
void submit_text(const std::string &text);

Status status();
const char *status_label();

// One line of the radio log, as shown in the transcript panel.
struct Entry {
  bool from_pilot = false;
  std::string speaker; // "You" or the controller's name
  std::string text;
  std::string note;    // what the controller understood, or an error
  bool degraded = false; // spoken from the fallback rather than the model
};

const std::vector<Entry> &log();
void clear_log();

// Non-empty while something is wrong the user needs to know about: no
// API key, no microphone, the network is down.
std::string last_error();

} // namespace atc::radio

#endif // ATC_RADIO_HPP

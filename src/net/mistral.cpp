/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "net/mistral.hpp"

#include "core/logging.hpp"
#include "net/http.hpp"
#include "persist/keychain.hpp"
#include "persist/settings.hpp"

#include <curl/curl.h>
#include <json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>

namespace net::mistral {
namespace {

constexpr const char *kBase = "https://api.mistral.ai";

std::string api_key_;
std::mutex key_mutex_;

std::string api_key() {
  std::lock_guard<std::mutex> lock(key_mutex_);
  return api_key_;
}

size_t write_to_string(char *ptr, size_t size, size_t nmemb, void *userdata) {
  auto *out = static_cast<std::string *>(userdata);
  const size_t bytes = size * nmemb;
  out->append(ptr, bytes);
  return bytes;
}

size_t write_to_vec(char *ptr, size_t size, size_t nmemb, void *userdata) {
  auto *buf = static_cast<std::vector<uint8_t> *>(userdata);
  const size_t bytes = size * nmemb;
  const auto *p = reinterpret_cast<uint8_t *>(ptr);
  buf->insert(buf->end(), p, p + bytes);
  return bytes;
}

void fill_error(Error &err, const http::HttpResult &res) {
  err.failed = !res.success;
  err.transient = res.transient;
  err.message = res.error_message;
}

// Voxtral occasionally locks into repeating a single word. It is
// unmistakable and always garbage, so drop the transcript rather than
// feed a hundred copies of "climb" into the conversation.
bool is_repeat_loop(const std::string &text) {
  constexpr int kMaxRun = 5;
  std::istringstream ss(text);
  std::string tok, prev;
  int run = 0;
  while (ss >> tok) {
    std::transform(tok.begin(), tok.end(), tok.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    while (!tok.empty() && std::ispunct(static_cast<unsigned char>(tok.back())))
      tok.pop_back();
    if (tok.empty())
      continue;
    run = (tok == prev) ? run + 1 : 1;
    if (run > kMaxRun)
      return true;
    prev = tok;
  }
  return false;
}

} // namespace

void refresh_credentials() {
  std::string key = keychain::get("com.natural_atc.mistral", "default");
  if (key.empty()) {
    // A key saved by the previous plugin on this machine is the same
    // Mistral key; adopt it once so the user does not have to paste it
    // again, and file it under our own service from then on.
    key = keychain::get("com.xp_wellys_atc.mistral", "default");
    if (!key.empty()) {
      keychain::set("com.natural_atc.mistral", "default", key);
      logging::info("mistral: adopted the existing Mistral key from the "
                    "previous plugin's keychain entry");
    }
  }
  {
    std::lock_guard<std::mutex> lock(key_mutex_);
    api_key_ = key;
  }
  if (!key.empty())
    logging::info("mistral: API key loaded (...%s)",
                  http::last4(key).c_str());
  else
    logging::info("mistral: no API key configured");
}

bool has_api_key() { return !api_key().empty(); }

std::string key_hint() {
  const std::string k = api_key();
  return k.empty() ? std::string{} : http::last4(k);
}

// ── Speech to text ──────────────────────────────────────────────

std::string transcribe(const std::vector<float> &pcm, const std::string &bias,
                       Error &err) {
  err = Error{};
  const std::string key = api_key();
  if (key.empty()) {
    err.failed = true;
    err.message = "No Mistral API key configured.";
    return {};
  }
  if (pcm.empty())
    return {};

  const std::vector<uint8_t> wav = http::pcm_float32_to_wav(pcm);
  const std::string model = settings::stt_model();
  logging::info("[STT] %s, %zu samples (%.1fs)", model.c_str(), pcm.size(),
                pcm.size() / 16000.0);

  CURL *curl = curl_easy_init();
  if (!curl) {
    err.failed = true;
    err.message = "curl init failed";
    return {};
  }

  curl_mime *mime = curl_mime_init(curl);
  curl_mimepart *part = curl_mime_addpart(mime);
  curl_mime_name(part, "file");
  curl_mime_data(part, reinterpret_cast<const char *>(wav.data()), wav.size());
  curl_mime_filename(part, "audio.wav");
  curl_mime_type(part, "audio/wav");

  part = curl_mime_addpart(mime);
  curl_mime_name(part, "model");
  curl_mime_data(part, model.c_str(), CURL_ZERO_TERMINATED);

  part = curl_mime_addpart(mime);
  curl_mime_name(part, "language");
  curl_mime_data(part, "en", CURL_ZERO_TERMINATED);

  if (!bias.empty()) {
    part = curl_mime_addpart(mime);
    curl_mime_name(part, "prompt");
    curl_mime_data(part, bias.c_str(), CURL_ZERO_TERMINATED);
  }

  const std::string url = std::string(kBase) + "/v1/audio/transcriptions";
  const std::string auth = "Authorization: Bearer " + key;
  curl_slist *headers = curl_slist_append(nullptr, auth.c_str());

  std::string body;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_string);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  http::apply_default_timeouts(curl, http::CallKind::Stt);

  http::HttpResult res;
  for (int attempt = 0; attempt < 2; ++attempt) {
    body.clear();
    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    res = http::interpret(static_cast<int>(rc), code, body, "STT");
    if (res.success || !res.transient)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
  }

  curl_mime_free(mime);
  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (!res.success) {
    fill_error(err, res);
    logging::error("[STT] %s", res.error_message.c_str());
    return {};
  }

  try {
    const auto j = nlohmann::json::parse(body);
    std::string text = j.value("text", std::string{});
    if (is_repeat_loop(text)) {
      logging::error("[STT] discarding a repeat-loop transcript");
      return {};
    }
    logging::info("[STT] \"%s\"", text.c_str());
    return text;
  } catch (const std::exception &e) {
    err.failed = true;
    err.message = std::string("transcript parse error: ") + e.what();
    logging::error("[STT] %s", err.message.c_str());
    return {};
  }
}

// ── Chat ────────────────────────────────────────────────────────

std::string chat(const std::vector<Message> &messages, bool json_mode,
                 int timeout_secs, Error &err) {
  err = Error{};
  const std::string key = api_key();
  if (key.empty()) {
    err.failed = true;
    err.message = "No Mistral API key configured.";
    return {};
  }

  nlohmann::json msgs = nlohmann::json::array();
  for (const Message &m : messages)
    msgs.push_back({{"role", m.role}, {"content", m.content}});

  nlohmann::json req = {
      {"model", settings::chat_model()},
      {"messages", msgs},
      // Warmth needs a little room; facts do not come from here, so the
      // temperature only affects wording.
      {"temperature", 0.45},
      {"max_tokens", 400},
  };
  if (json_mode)
    req["response_format"] = {{"type", "json_object"}};
  const std::string payload = req.dump();

  CURL *curl = curl_easy_init();
  if (!curl) {
    err.failed = true;
    err.message = "curl init failed";
    return {};
  }

  const std::string url = std::string(kBase) + "/v1/chat/completions";
  const std::string auth = "Authorization: Bearer " + key;
  curl_slist *headers = curl_slist_append(nullptr, auth.c_str());
  headers = curl_slist_append(headers, "Content-Type: application/json");

  std::string body;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_string);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  http::apply_default_timeouts(curl, http::CallKind::Lm);
  if (timeout_secs > 0)
    http::set_read_timeout(curl, timeout_secs);

  http::HttpResult res;
  for (int attempt = 0; attempt < 2; ++attempt) {
    body.clear();
    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    res = http::interpret(static_cast<int>(rc), code, body, "LM");
    if (res.success || !res.transient)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (!res.success) {
    fill_error(err, res);
    logging::error("[LM] %s", res.error_message.c_str());
    return {};
  }

  try {
    const auto j = nlohmann::json::parse(body);
    const auto &choices = j.at("choices");
    if (choices.empty()) {
      err.failed = true;
      err.message = "empty completion";
      return {};
    }
    return choices[0].at("message").value("content", std::string{});
  } catch (const std::exception &e) {
    err.failed = true;
    err.message = std::string("completion parse error: ") + e.what();
    logging::error("[LM] %s", err.message.c_str());
    return {};
  }
}

// ── Text to speech ──────────────────────────────────────────────

std::vector<int16_t> speak(const std::string &text, const std::string &voice_id,
                           uint32_t &sample_rate_hz, Error &err) {
  err = Error{};
  sample_rate_hz = 0;
  const std::string key = api_key();
  if (key.empty()) {
    err.failed = true;
    err.message = "No Mistral API key configured.";
    return {};
  }
  if (text.empty() || voice_id.empty())
    return {};

  nlohmann::json req = {
      {"input", text},
      {"voice_id", voice_id},
      {"response_format", "wav"},
  };
  const std::string model = settings::tts_model();
  if (!model.empty())
    req["model"] = model;
  const std::string payload = req.dump();

  CURL *curl = curl_easy_init();
  if (!curl) {
    err.failed = true;
    err.message = "curl init failed";
    return {};
  }

  const std::string url = std::string(kBase) + "/v1/audio/speech";
  const std::string auth = "Authorization: Bearer " + key;
  curl_slist *headers = curl_slist_append(nullptr, auth.c_str());
  headers = curl_slist_append(headers, "Content-Type: application/json");

  std::vector<uint8_t> raw;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_vec);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &raw);
  http::apply_default_timeouts(curl, http::CallKind::Tts);

  http::HttpResult res;
  for (int attempt = 0; attempt < 2; ++attempt) {
    raw.clear();
    const CURLcode rc = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    const size_t excerpt = std::min<size_t>(raw.size(), 160);
    res = http::interpret(
        static_cast<int>(rc), code,
        std::string(reinterpret_cast<const char *>(raw.data()), excerpt),
        "TTS");
    if (res.success || !res.transient)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
  }

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (!res.success) {
    fill_error(err, res);
    logging::error("[TTS] %s", res.error_message.c_str());
    return {};
  }

  // Voxtral answers with {"audio_data": "<base64 wav>"} whatever
  // response_format asked for. Detect the envelope by its leading brace
  // and unwrap; a raw container is handled too, in case that changes.
  std::vector<uint8_t> audio = std::move(raw);
  uint32_t declared_rate = 0;
  std::string declared_format;
  if (!audio.empty() && audio.front() == '{') {
    try {
      const auto j = nlohmann::json::parse(audio.begin(), audio.end());
      std::string b64 = j.value("audio_data", std::string{});
      if (b64.empty())
        b64 = j.value("audio", std::string{});
      if (b64.empty()) {
        err.failed = true;
        err.message = "TTS envelope had no audio";
        return {};
      }
      declared_rate = j.value("sample_rate", 0u);
      declared_format = j.value("format", std::string{});
      audio = http::base64_decode(b64);
    } catch (const std::exception &e) {
      err.failed = true;
      err.message = std::string("TTS envelope parse error: ") + e.what();
      return {};
    }
  }

  if (declared_format == "pcm" && declared_rate > 0) {
    if (audio.size() % 2 != 0) {
      err.failed = true;
      err.message = "TTS PCM payload has an odd byte count";
      return {};
    }
    std::vector<int16_t> pcm(audio.size() / 2);
    std::memcpy(pcm.data(), audio.data(), audio.size());
    sample_rate_hz = declared_rate;
    return pcm;
  }

  std::vector<int16_t> pcm = http::wav_to_pcm_int16(audio, sample_rate_hz);
  if (pcm.empty() || sample_rate_hz < 8000 || sample_rate_hz > 48000) {
    err.failed = true;
    err.message = "TTS audio could not be decoded";
    logging::error("[TTS] decode failed (%zu bytes, rate %u)", audio.size(),
                   sample_rate_hz);
    return {};
  }
  logging::info("[TTS] %zu samples at %u Hz", pcm.size(), sample_rate_hz);
  return pcm;
}

const std::vector<std::pair<std::string, std::string>> &voice_catalog() {
  static const std::vector<std::pair<std::string, std::string>> v = {
      {"en_paul_confident", "Paul - confident (US)"},
      {"en_paul_neutral", "Paul - neutral (US)"},
      {"en_paul_calm", "Paul - calm (US)"},
      {"gb_oliver_neutral", "Oliver - neutral (GB)"},
      {"gb_oliver_confident", "Oliver - confident (GB)"},
      {"gb_amelia_neutral", "Amelia - neutral (GB)"},
      {"en_jessica_neutral", "Jessica - neutral (US)"},
      {"en_jessica_confident", "Jessica - confident (US)"},
      {"en_marcus_neutral", "Marcus - neutral (US)"},
      {"gb_charlotte_neutral", "Charlotte - neutral (GB)"},
  };
  return v;
}

} // namespace net::mistral

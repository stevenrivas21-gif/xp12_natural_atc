/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef NET_MISTRAL_HPP
#define NET_MISTRAL_HPP

#include <cstdint>
#include <string>
#include <vector>

// The plugin's single inference provider: Voxtral for hearing the pilot,
// Mistral chat for understanding and phrasing, Voxtral TTS for the voice.
//
// Every call here blocks and must run on a dispatch worker. None of them
// touch the X-Plane SDK.
namespace net::mistral {

// Reads the API key out of the credential store and caches it. Call once
// at startup and again whenever the user saves a new key.
void refresh_credentials();
bool has_api_key();
// Last four characters of the configured key, for the UI. Never the key.
std::string key_hint();

struct Error {
  bool failed = false;
  bool transient = false;
  std::string message;
};

// ── Speech to text ──────────────────────────────────────────────

// `pcm` is 16 kHz mono float in [-1, 1]. `bias` is free text - the
// airport, the runway, the pilot's callsign, nearby fixes - which
// measurably improves recognition of the things that matter here.
// Returns an empty string on failure, with the reason in `err`.
std::string transcribe(const std::vector<float> &pcm_16k_mono,
                       const std::string &bias, Error &err);

// ── Chat ────────────────────────────────────────────────────────

struct Message {
  std::string role; // "system", "user", "assistant"
  std::string content;
};

// One chat completion. `json_mode` asks the server for a strict JSON
// object, which is how the controller reply is returned. `timeout_secs`
// exists because the controller has an always-correct fallback and
// should fail fast rather than leave the pilot waiting.
std::string chat(const std::vector<Message> &messages, bool json_mode,
                 int timeout_secs, Error &err);

// ── Text to speech ──────────────────────────────────────────────

// Synthesises `text` in `voice_id`. Returns 16-bit mono PCM and reports
// its sample rate. Voxtral answers with a JSON envelope containing a
// base64 WAV regardless of the requested format; that is unwrapped here.
std::vector<int16_t> speak(const std::string &text,
                           const std::string &voice_id,
                           uint32_t &sample_rate_hz, Error &err);

// The voices Voxtral offers, as (id, label) pairs for the settings UI.
const std::vector<std::pair<std::string, std::string>> &voice_catalog();

} // namespace net::mistral

#endif // NET_MISTRAL_HPP

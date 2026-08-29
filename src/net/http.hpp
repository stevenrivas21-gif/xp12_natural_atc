/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 *
 * Small libcurl + audio-container helper layer shared by every network
 * client in the plugin (Mistral STT / chat / TTS, SimBrief). Plugin-side
 * only: nothing in src/atc/ may include this, because the ATC brain must
 * stay testable without a network stack.
 */

#ifndef NET_HTTP_HPP
#define NET_HTTP_HPP

#include <cstdint>
#include <string>
#include <vector>

// Forward-declare CURL so callers that already include <curl/curl.h>
// match the same opaque pointer type.
typedef void CURL;

namespace net::http {

// Which kind of call we're making. Drives the default read timeout —
// TTS needs more headroom than transcription or chat because the server
// generates the whole utterance before it starts streaming bytes back.
enum class CallKind { Stt, Lm, Tts };

// Apply the standard timeout set to `curl`:
//   CURLOPT_CONNECTTIMEOUT = 5  (fail fast when there is no network)
//   CURLOPT_TIMEOUT        = 30 (Stt/Lm) or 45 (Tts)
void apply_default_timeouts(CURL *curl, CallKind kind);

// Override the read timeout after apply_default_timeouts().
void set_read_timeout(CURL *curl, long seconds);

// Result of a single curl_easy_perform() attempt, plus a flag telling
// the caller whether retrying makes sense.
struct HttpResult {
  long http_code = 0;
  int curl_code = 0; // CURLcode; kept as int to avoid pulling in curl.h
  bool success = false;
  bool transient = false;    // retry-worthy: timeout, conn reset, 5xx, 429
  std::string error_message; // human-readable summary for the UI banner
};

// Build an HttpResult from the (rc, http_code, response_body) triple a
// curl_easy_perform() call produced. `tag` prefixes the error message.
HttpResult interpret(int curl_code, long http_code,
                     const std::string &response_body, const char *tag);

// Last 4 characters of `api_key` (or the whole string if shorter). Used
// in log lines so we can identify which key was used without leaking it.
std::string last4(const std::string &api_key);

// Encode 16 kHz mono float PCM (range [-1, 1]) as a minimal canonical
// WAV file — what /v1/audio/transcriptions accepts as its "file" part.
std::vector<uint8_t> pcm_float32_to_wav(const std::vector<float> &pcm_16k_mono);

// Decode a canonical PCM WAV file into raw int16 mono samples and report
// the sample rate. Returns an empty vector on parse failure.
std::vector<int16_t> wav_to_pcm_int16(const std::vector<uint8_t> &wav,
                                      uint32_t &sample_rate_hz);

// Standard RFC-4648 base64 decode; skips whitespace and padding so
// JSON-escaped payloads round-trip cleanly.
std::vector<uint8_t> base64_decode(const std::string &s);

} // namespace net::http

#endif // NET_HTTP_HPP

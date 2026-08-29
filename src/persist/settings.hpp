/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef PERSIST_SETTINGS_HPP
#define PERSIST_SETTINGS_HPP

#include <string>

// Everything the user can configure, persisted to
// <plugin>/config/settings.json. The Mistral API key is deliberately
// NOT here — it lives in the OS credential store, see persist/keychain.
namespace settings {

void init();
void stop();
void save();

// ── Identity ────────────────────────────────────────────────────
// How the pilot identifies on frequency, written the way it is said:
// "November One Two Three Alpha Bravo", "Delta Two One". ATC never
// uses this until the pilot has actually said it on the frequency —
// this is only what we match a heard callsign against.
const std::string &callsign();
void set_callsign(const std::string &v);

// ICAO type code the pilot files as, e.g. "C172". Empty means "read it
// from the aircraft".
const std::string &aircraft_type();
void set_aircraft_type(const std::string &v);

// ── Mistral ─────────────────────────────────────────────────────
const std::string &chat_model();      // default "mistral-small-latest"
const std::string &stt_model();       // default "voxtral-mini-2507"
const std::string &tts_model();       // default "voxtral-mini-tts-2603"
const std::string &voice_tower();
const std::string &voice_ground();
const std::string &voice_center();
const std::string &voice_atis();
void set_chat_model(const std::string &v);
void set_stt_model(const std::string &v);
void set_tts_model(const std::string &v);
void set_voice_tower(const std::string &v);
void set_voice_ground(const std::string &v);
void set_voice_center(const std::string &v);
void set_voice_atis(const std::string &v);

bool api_key_saved();
void set_api_key_saved(bool v);

// ── Radio / audio ───────────────────────────────────────────────
int active_com();          // 1 or 2
void set_active_com(int v);
float volume();            // 0.0 - 1.0
void set_volume(float v);
// Playback rate applied to synthesised speech. 1.0 is whatever the TTS
// produced; the default is faster because Voxtral reads ATC copy at a
// narration pace rather than a radio pace.
float speech_rate();
void set_speech_rate(float v);
bool skip_radio_power_check();
void set_skip_radio_power_check(bool v);
// Silence X-Plane's own ATC chatter while the plugin is running.
bool disable_default_atc();
void set_disable_default_atc(bool v);

// ── Flight plan ─────────────────────────────────────────────────
int simbrief_pilot_id();   // 0 = not configured
void set_simbrief_pilot_id(int v);

// ── Traffic ─────────────────────────────────────────────────────
// Master switch for reading nearby aircraft out of the TCAS datarefs.
bool traffic_features_enabled();
void set_traffic_features_enabled(bool v);

// ── Diagnostics ─────────────────────────────────────────────────
bool debug_logging();
void set_debug_logging(bool v);
// Types a transmission instead of speaking it — the whole pipeline
// downstream of transcription runs identically.
bool text_input_enabled();
void set_text_input_enabled(bool v);

// ── Window geometry ─────────────────────────────────────────────
float window_x();
float window_y();
float window_w();
float window_h();
void set_window_geometry(float x, float y, float w, float h);

} // namespace settings

#endif // PERSIST_SETTINGS_HPP

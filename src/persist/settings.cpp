/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "persist/settings.hpp"

#include "core/logging.hpp"
#include "core/paths.hpp"

#include <json.hpp>

#include <algorithm>
#include <fstream>
#include <mutex>

namespace settings {
namespace {

struct Values {
  std::string callsign = "November One Two Three Alpha Bravo";
  std::string aircraft_type;

  std::string chat_model = "mistral-small-latest";
  std::string stt_model = "voxtral-mini-2507";
  std::string tts_model = "voxtral-mini-tts-2603";
  std::string voice_tower = "en_paul_confident";
  std::string voice_ground = "en_paul_neutral";
  std::string voice_center = "gb_oliver_neutral";
  std::string voice_atis = "gb_oliver_neutral";
  bool api_key_saved = false;

  int active_com = 1;
  float volume = 1.0f;
  float speech_rate = 1.18f;
  bool skip_radio_power_check = false;
  bool disable_default_atc = true;

  int simbrief_pilot_id = 0;

  bool traffic_features_enabled = true;

  bool debug_logging = false;
  bool text_input_enabled = true;

  float window_x = -1.0f;
  float window_y = -1.0f;
  float window_w = 620.0f;
  float window_h = 560.0f;
};

Values v_;
std::mutex mutex_;
bool dirty_ = false;

std::string file_path() { return paths::config_dir() + "/settings.json"; }

template <typename T>
void read(const nlohmann::json &j, const char *key, T &out) {
  auto it = j.find(key);
  if (it == j.end() || it->is_null())
    return;
  try {
    out = it->get<T>();
  } catch (const std::exception &) {
    logging::error("settings: ignoring malformed value for '%s'", key);
  }
}

} // namespace

void init() {
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string path = file_path();
  std::ifstream in(path);
  if (!in) {
    logging::info("settings: no settings.json yet, using defaults");
    dirty_ = true;
    return;
  }
  try {
    nlohmann::json j;
    in >> j;
    read(j, "callsign", v_.callsign);
    read(j, "aircraft_type", v_.aircraft_type);
    read(j, "chat_model", v_.chat_model);
    read(j, "stt_model", v_.stt_model);
    read(j, "tts_model", v_.tts_model);
    read(j, "voice_tower", v_.voice_tower);
    read(j, "voice_ground", v_.voice_ground);
    read(j, "voice_center", v_.voice_center);
    read(j, "voice_atis", v_.voice_atis);
    read(j, "api_key_saved", v_.api_key_saved);
    read(j, "active_com", v_.active_com);
    read(j, "volume", v_.volume);
    read(j, "speech_rate", v_.speech_rate);
    read(j, "skip_radio_power_check", v_.skip_radio_power_check);
    read(j, "disable_default_atc", v_.disable_default_atc);
    read(j, "simbrief_pilot_id", v_.simbrief_pilot_id);
    read(j, "traffic_features_enabled", v_.traffic_features_enabled);
    read(j, "debug_logging", v_.debug_logging);
    read(j, "text_input_enabled", v_.text_input_enabled);
    read(j, "window_x", v_.window_x);
    read(j, "window_y", v_.window_y);
    read(j, "window_w", v_.window_w);
    read(j, "window_h", v_.window_h);
    logging::info("settings: loaded %s", path.c_str());
  } catch (const std::exception &e) {
    logging::error("settings: parse error (%s) - using defaults", e.what());
  }
  // Clamp anything a hand-edit could have put out of range.
  v_.active_com = (v_.active_com == 2) ? 2 : 1;
  v_.volume = std::max(0.0f, std::min(1.0f, v_.volume));
  v_.speech_rate = std::max(0.7f, std::min(1.6f, v_.speech_rate));
}

void save() {
  std::lock_guard<std::mutex> lock(mutex_);
  nlohmann::json j;
  j["callsign"] = v_.callsign;
  j["aircraft_type"] = v_.aircraft_type;
  j["chat_model"] = v_.chat_model;
  j["stt_model"] = v_.stt_model;
  j["tts_model"] = v_.tts_model;
  j["voice_tower"] = v_.voice_tower;
  j["voice_ground"] = v_.voice_ground;
  j["voice_center"] = v_.voice_center;
  j["voice_atis"] = v_.voice_atis;
  j["api_key_saved"] = v_.api_key_saved;
  j["active_com"] = v_.active_com;
  j["volume"] = v_.volume;
  j["speech_rate"] = v_.speech_rate;
  j["skip_radio_power_check"] = v_.skip_radio_power_check;
  j["disable_default_atc"] = v_.disable_default_atc;
  j["simbrief_pilot_id"] = v_.simbrief_pilot_id;
  j["traffic_features_enabled"] = v_.traffic_features_enabled;
  j["debug_logging"] = v_.debug_logging;
  j["text_input_enabled"] = v_.text_input_enabled;
  j["window_x"] = v_.window_x;
  j["window_y"] = v_.window_y;
  j["window_w"] = v_.window_w;
  j["window_h"] = v_.window_h;

  std::ofstream out(file_path());
  if (!out) {
    logging::error("settings: cannot write %s", file_path().c_str());
    return;
  }
  out << j.dump(2) << "\n";
  dirty_ = false;
}

void stop() {
  if (dirty_)
    save();
}

// Every accessor takes the same lock: the UI writes on the main thread
// while a worker may be reading a model name mid-request.
#define GETTER(type, name)                                                     \
  type name() {                                                                \
    std::lock_guard<std::mutex> lock(mutex_);                                  \
    return v_.name;                                                            \
  }
#define STR_GETTER(name)                                                       \
  const std::string &name() { return v_.name; }
#define SETTER(type, name)                                                     \
  void set_##name(type value) {                                                \
    {                                                                          \
      std::lock_guard<std::mutex> lock(mutex_);                                \
      v_.name = value;                                                         \
      dirty_ = true;                                                           \
    }                                                                          \
    save();                                                                    \
  }

STR_GETTER(callsign)
STR_GETTER(aircraft_type)
STR_GETTER(chat_model)
STR_GETTER(stt_model)
STR_GETTER(tts_model)
STR_GETTER(voice_tower)
STR_GETTER(voice_ground)
STR_GETTER(voice_center)
STR_GETTER(voice_atis)

SETTER(const std::string &, callsign)
SETTER(const std::string &, aircraft_type)
SETTER(const std::string &, chat_model)
SETTER(const std::string &, stt_model)
SETTER(const std::string &, tts_model)
SETTER(const std::string &, voice_tower)
SETTER(const std::string &, voice_ground)
SETTER(const std::string &, voice_center)
SETTER(const std::string &, voice_atis)

GETTER(bool, api_key_saved)
SETTER(bool, api_key_saved)
GETTER(int, active_com)
SETTER(int, active_com)
GETTER(float, volume)
SETTER(float, volume)
GETTER(float, speech_rate)
SETTER(float, speech_rate)
GETTER(bool, skip_radio_power_check)
SETTER(bool, skip_radio_power_check)
GETTER(bool, disable_default_atc)
SETTER(bool, disable_default_atc)
GETTER(int, simbrief_pilot_id)
SETTER(int, simbrief_pilot_id)
GETTER(bool, traffic_features_enabled)
SETTER(bool, traffic_features_enabled)
GETTER(bool, debug_logging)
SETTER(bool, debug_logging)
GETTER(bool, text_input_enabled)
SETTER(bool, text_input_enabled)
GETTER(float, window_x)
GETTER(float, window_y)
GETTER(float, window_w)
GETTER(float, window_h)

#undef GETTER
#undef STR_GETTER
#undef SETTER

// Geometry changes every frame the window is dragged, so this one does
// not write the file — the UI debounces and calls save() when the drag
// settles.
void set_window_geometry(float x, float y, float w, float h) {
  std::lock_guard<std::mutex> lock(mutex_);
  v_.window_x = x;
  v_.window_y = y;
  v_.window_w = w;
  v_.window_h = h;
  dirty_ = true;
}

} // namespace settings

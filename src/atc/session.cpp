/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/session.hpp"

#include "core/logging.hpp"
#include "sim/airspace_db.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace atc {
namespace {

State state_;

using FT = xplane_context::FrequencyType;

Facility facility_from_freq_type(FT ft) {
  switch (ft) {
  case FT::DELIVERY:
    return Facility::Delivery;
  case FT::GROUND:
    return Facility::Ground;
  case FT::TOWER:
    return Facility::Tower;
  case FT::APPROACH:
    return Facility::Approach;
  case FT::DEPARTURE:
    return Facility::Departure;
  case FT::UNICOM:
  case FT::CTAF:
    return Facility::Unicom;
  case FT::ATIS:
    return Facility::Atis;
  case FT::UNKNOWN:
    break;
  }
  return Facility::Unknown;
}

// Turn "GENEVA APP" into "Geneva Approach" - atc.dat labels are upper
// case and abbreviated, and both would be read badly by the voice.
std::string humanize_facility_name(std::string raw, Facility fallback) {
  if (raw.empty())
    return {};
  static const std::pair<const char *, const char *> kExpand[] = {
      {" APP", " Approach"},   {" DEP", " Departure"}, {" TWR", " Tower"},
      {" GND", " Ground"},     {" DEL", " Delivery"},  {" CTR", " Center"},
      {" RADAR", " Radar"},    {" INFO", " Information"},
      {" ATIS", " Information"}};

  // Title-case the whole thing first.
  bool at_word_start = true;
  for (char &c : raw) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (std::isalpha(u)) {
      c = at_word_start ? static_cast<char>(std::toupper(u))
                        : static_cast<char>(std::tolower(u));
      at_word_start = false;
    } else {
      at_word_start = true;
    }
  }
  for (const auto &[abbrev, full] : kExpand) {
    // The title-casing above already lowered the abbreviation, so match
    // on its title-cased shape.
    std::string needle = abbrev;
    for (size_t i = 2; i < needle.size(); ++i)
      needle[i] = static_cast<char>(
          std::tolower(static_cast<unsigned char>(needle[i])));
    const size_t pos = raw.find(needle);
    if (pos != std::string::npos && pos + needle.size() == raw.size()) {
      raw.replace(pos, needle.size(), full);
      return raw;
    }
  }
  // No recognised suffix: append the facility role so the name is
  // still a sensible thing to say on the radio.
  const char *role = facility_name(fallback);
  if (role[0] != '\0' && raw.find(role) == std::string::npos)
    raw += std::string(" ") + role;
  return raw;
}

std::string airport_display_name(const xplane_context::XPlaneContext &ctx) {
  if (!ctx.nearest_airport_name.empty())
    return ctx.nearest_airport_name;
  return ctx.nearest_airport_id;
}

} // namespace

const char *facility_name(Facility f) {
  switch (f) {
  case Facility::Delivery:
    return "Delivery";
  case Facility::Ground:
    return "Ground";
  case Facility::Tower:
    return "Tower";
  case Facility::Approach:
    return "Approach";
  case Facility::Departure:
    return "Departure";
  case Facility::Center:
    return "Center";
  case Facility::Unicom:
    return "Traffic";
  case Facility::Atis:
    return "Information";
  case Facility::Unknown:
    break;
  }
  return "";
}

State &state() { return state_; }

ControllerId resolve_controller(const xplane_context::XPlaneContext &ctx) {
  ControllerId id;
  const float mhz =
      (ctx.active_com == 2) ? ctx.com2_freq_mhz : ctx.com1_freq_mhz;
  if (mhz <= 0.0f)
    return id;
  id.freq_khz = static_cast<uint32_t>(mhz * 1000.0f + 0.5f);

  // First choice: the frequency belongs to the airport we are at.
  const FT ft = ctx.airport_freqs.lookup(mhz);
  if (ft != FT::UNKNOWN) {
    id.facility = facility_from_freq_type(ft);
    const std::string raw = ctx.airport_freqs.first_name(ft);
    if (!raw.empty())
      id.name = humanize_facility_name(raw, id.facility);
    if (id.name.empty())
      id.name = airport_display_name(ctx) + " " + facility_name(id.facility);
    id.key = ctx.nearest_airport_id + "/" + facility_name(id.facility);
    return id;
  }

  // Second choice: an en-route sector out of atc.dat whose airspace we
  // are inside. This is what makes Approach and Center real names rather
  // than invented ones.
  if (const airspace_db::Controller *c = airspace_db::lookup_by_freq(
          id.freq_khz, ctx.latitude, ctx.longitude, ctx.altitude_ft_msl)) {
    switch (c->role) {
    case airspace_db::ControllerRole::TWR:
      id.facility = Facility::Tower;
      break;
    case airspace_db::ControllerRole::TRACON:
      id.facility = Facility::Approach;
      break;
    case airspace_db::ControllerRole::CTR:
      id.facility = Facility::Center;
      break;
    default:
      id.facility = Facility::Center;
      break;
    }
    id.name = humanize_facility_name(c->name, id.facility);
    id.key = c->name + "/" + facility_name(id.facility);
    return id;
  }

  // 122.800 and the other common air-to-air frequencies: no controller,
  // but self-announcing there is a real thing to do.
  if (id.freq_khz == 122800 || id.freq_khz == 122900 || id.freq_khz == 123450) {
    id.facility = Facility::Unicom;
    id.name = airport_display_name(ctx) + " Traffic";
    id.key = ctx.nearest_airport_id + "/UNICOM";
    return id;
  }

  return id;
}

bool callsign_known(const ControllerId &id) {
  if (!id.valid())
    return false;
  return state_.callsign_by_controller.count(id.key) > 0;
}

std::string known_callsign(const ControllerId &id) {
  const auto it = state_.callsign_by_controller.find(id.key);
  return it == state_.callsign_by_controller.end() ? std::string{} : it->second;
}

std::string known_callsign_spoken(const ControllerId &id) {
  const auto it = state_.callsign_spoken.find(id.key);
  return it == state_.callsign_spoken.end() ? known_callsign(id) : it->second;
}

void remember_callsign(const ControllerId &id, const std::string &written,
                       const std::string &spoken) {
  if (!id.valid() || written.empty())
    return;
  const bool is_new = state_.callsign_by_controller.count(id.key) == 0;
  state_.callsign_by_controller[id.key] = written;
  state_.callsign_spoken[id.key] = spoken.empty() ? written : spoken;
  if (is_new)
    logging::info("session: %s now knows %s", id.key.c_str(), written.c_str());
}

void add_turn(bool from_pilot, const std::string &text,
              const std::string &controller, double time_secs) {
  if (text.empty())
    return;
  state_.history.push_back(Turn{from_pilot, text, controller, time_secs});
  // Enough context for the model to follow a conversation without paying
  // for the whole flight on every request.
  constexpr size_t kMaxTurns = 40;
  if (state_.history.size() > kMaxTurns)
    state_.history.erase(state_.history.begin(),
                         state_.history.begin() +
                             static_cast<long>(state_.history.size() - kMaxTurns));
}

void reset() {
  const std::string airport = state_.airport_icao;
  state_ = State{};
  state_.airport_icao = airport;
  logging::info("session: reset");
}

void observe(const xplane_context::XPlaneContext &ctx) {
  if (ctx.nearest_airport_id.empty())
    return;
  if (state_.airport_icao.empty()) {
    state_.airport_icao = ctx.nearest_airport_id;
    return;
  }
  if (state_.airport_icao == ctx.nearest_airport_id)
    return;
  // Moved to a different airport. In the air that is a normal en-route
  // progression and the standing clearances still apply; on the ground it
  // means a new flight, so start clean.
  state_.airport_icao = ctx.nearest_airport_id;
  if (ctx.on_ground && ctx.groundspeed_kts < 5.0f) {
    reset();
    state_.airport_icao = ctx.nearest_airport_id;
  }
}

int allocate_squawk() {
  // Ordinary discrete codes, avoiding the reserved ones (7500/7600/7700,
  // 1200/7000 VFR conspicuity, 2000 and 0000).
  for (int attempt = 0; attempt < 64; ++attempt) {
    const int code = 1000 + (std::rand() % 6000);
    const int d3 = code % 10;
    const int d2 = (code / 10) % 10;
    const int d1 = (code / 100) % 10;
    const int d0 = (code / 1000) % 10;
    if (d0 > 7 || d1 > 7 || d2 > 7 || d3 > 7)
      continue; // transponder digits are octal
    if (code == 1200 || code == 7000 || code == 2000 || code == 7500 ||
        code == 7600 || code == 7700)
      continue;
    if (std::find(state_.issued_squawks.begin(), state_.issued_squawks.end(),
                  code) != state_.issued_squawks.end())
      continue;
    state_.issued_squawks.push_back(code);
    return code;
  }
  return 4321;
}

} // namespace atc

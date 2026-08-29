/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/brief.hpp"

#include "atc/spoken.hpp"
#include "core/logging.hpp"
#include "core/paths.hpp"
#include "net/simbrief_ofp.hpp"
#include "persist/settings.hpp"
#include "sim/cifp_reader.hpp"
#include "sim/traffic_geometry.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <sstream>

namespace atc {
namespace {

using FT = xplane_context::FrequencyType;

void line(std::string &out, const std::string &s) {
  out += s;
  out += '\n';
}

std::string fmt(const char *f, ...) XP_PRINTF_FORMAT(1, 2);
std::string fmt(const char *f, ...) {
  char buf[1024];
  va_list args;
  va_start(args, f);
  std::vsnprintf(buf, sizeof(buf), f, args);
  va_end(args);
  return buf;
}

// US and a handful of other regions set altimeters in inches; everybody
// else uses hectopascals. The ICAO prefix is a reliable enough proxy and
// it is what the pilot expects to hear.
bool uses_inhg(const std::string &icao) {
  if (icao.empty())
    return false;
  const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(icao[0])));
  return c == 'K' || c == 'P' || c == 'T' || c == 'M';
}

std::string cloud_description(int cloud_type, float base_ft) {
  const char *cover = "clear";
  switch (cloud_type) {
  case 1:
    cover = "few";
    break;
  case 2:
    cover = "scattered";
    break;
  case 3:
    cover = "broken";
    break;
  case 4:
    cover = "overcast";
    break;
  default:
    return "sky clear";
  }
  return fmt("%s at %d feet", cover, static_cast<int>(base_ft / 100.0f) * 100);
}

std::string phase_description(const xplane_context::XPlaneContext &ctx) {
  if (ctx.on_ground) {
    if (ctx.groundspeed_kts < 1.0f)
      return "stationary on the ground";
    if (ctx.groundspeed_kts < 40.0f)
      return "taxiing";
    return "on the takeoff roll or landing roll";
  }
  if (ctx.height_agl_ft < 1500.0f) {
    if (ctx.vertical_speed_fpm > 300.0f)
      return "just airborne, climbing out";
    if (ctx.vertical_speed_fpm < -300.0f)
      return "low and descending, on approach";
    return "low, in the circuit";
  }
  if (ctx.vertical_speed_fpm > 500.0f)
    return "climbing";
  if (ctx.vertical_speed_fpm < -500.0f)
    return "descending";
  return "in level flight";
}

// "five miles north-west of the field" - a controller's own way of
// describing where an aircraft is.
std::string position_phrase(const xplane_context::XPlaneContext &ctx) {
  if (ctx.airport_lat == 0.0 && ctx.airport_lon == 0.0)
    return {};
  const double dist = traffic_geometry::distance_nm(
      ctx.airport_lat, ctx.airport_lon, ctx.latitude, ctx.longitude);
  const double brg = traffic_geometry::bearing_deg(
      ctx.airport_lat, ctx.airport_lon, ctx.latitude, ctx.longitude);
  if (dist < 1.0)
    return "over the field";
  return spoken::miles(static_cast<int>(std::lround(dist))) + " " +
         spoken::compass_point(brg) + " of the field";
}

// The runway end whose designator matches, so we can read off its true
// heading and threshold position.
const xplane_context::RunwayEnd *
find_runway_end(const xplane_context::XPlaneContext &ctx,
                const std::string &designator) {
  if (designator.empty())
    return nullptr;
  for (const auto &rw : ctx.runways) {
    if (rw.end1.number == designator)
      return &rw.end1;
    if (rw.end2.number == designator)
      return &rw.end2;
  }
  return nullptr;
}

void add_frequency(Ledger &ledger, const xplane_context::AirportFrequencies &f,
                   FT type, const char *token, const char *meaning) {
  const float mhz = f.first_mhz(type);
  if (mhz <= 0.0f)
    return;
  ledger.add(token, spoken::frequency_mhz(mhz), fmt("%.3f", mhz), meaning);
}

// The controller the pilot would go to next, given where they are in the
// flight. This is a fact - it comes out of the airport frequency table -
// so it belongs in the ledger rather than in the model's imagination.
void pick_handoff(const xplane_context::XPlaneContext &ctx,
                  const ControllerId &controller, Proposal &p) {
  const auto &f = ctx.airport_freqs;
  auto take = [&](FT type) {
    const float mhz = f.first_mhz(type);
    if (mhz <= 0.0f)
      return false;
    p.handoff_khz = static_cast<uint32_t>(mhz * 1000.0f + 0.5f);
    return true;
  };

  switch (controller.facility) {
  case Facility::Delivery:
    if (take(FT::GROUND))
      p.handoff_name = "Ground";
    else if (take(FT::TOWER))
      p.handoff_name = "Tower";
    break;
  case Facility::Ground:
    if (take(FT::TOWER))
      p.handoff_name = "Tower";
    break;
  case Facility::Tower:
    if (!ctx.on_ground || ctx.groundspeed_kts > 30.0f) {
      if (take(FT::DEPARTURE))
        p.handoff_name = "Departure";
      else if (take(FT::APPROACH))
        p.handoff_name = "Approach";
    } else if (take(FT::GROUND)) {
      p.handoff_name = "Ground";
    }
    break;
  case Facility::Approach:
  case Facility::Departure:
  case Facility::Center:
    if (take(FT::TOWER))
      p.handoff_name = "Tower";
    break;
  default:
    break;
  }
}

// Deterministic readback check. Only the values the controller is
// actually waiting on are examined, and the answer is a plain statement
// of fact handed to the model - it does the arguing, we do the checking.
void check_readback(const Assignment &a, const std::string &transcript,
                    Brief &brief) {
  if (a.expect_summary.empty() || transcript.empty())
    return;
  std::vector<std::string> wrong;

  if (a.expect_alt_ft > 0 && !spoken::contains_number(transcript, a.expect_alt_ft))
    wrong.push_back("altitude");
  if (a.expect_squawk > 0 && !spoken::contains_number(transcript, a.expect_squawk))
    wrong.push_back("squawk");
  if (a.expect_heading >= 0 &&
      !spoken::contains_number(transcript, a.expect_heading))
    wrong.push_back("heading");
  if (!a.expect_runway.empty()) {
    // A runway readback is "two seven left" or "27L" - compare the digits.
    int rw = 0;
    for (char c : a.expect_runway)
      if (std::isdigit(static_cast<unsigned char>(c)))
        rw = rw * 10 + (c - '0');
    if (rw > 0 && !spoken::contains_number(transcript, rw))
      wrong.push_back("runway");
  }

  if (wrong.empty()) {
    brief.readback_correct = true;
    brief.readback_note = "The pilot read back " + a.expect_summary +
                          " correctly - every value matches what you issued.";
    return;
  }
  brief.readback_correct = false;
  std::string list;
  for (size_t i = 0; i < wrong.size(); ++i) {
    if (i)
      list += i + 1 == wrong.size() ? " and " : ", ";
    list += wrong[i];
  }
  brief.readback_note =
      "READBACK ERROR: you were waiting for " + a.expect_summary +
      ", and the " + list +
      " did not match what you issued. Challenge it and reissue the correct "
      "value from the slots.";
}

// Whoever just transmitted either identified themselves or did not.
// Deciding that is a matching problem against the transcript, not a
// judgement call, so it happens here rather than in the model.
void resolve_identity(const ControllerId &controller,
                      const std::string &transcript, Brief &brief,
                      Ledger &ledger) {
  const std::string configured = settings::callsign();

  if (callsign_known(controller)) {
    brief.callsign_known = true;
    ledger.add("CALLSIGN", known_callsign_spoken(controller),
               known_callsign(controller),
               "the aircraft you are talking to - address them by this");
    return;
  }

  if (!transcript.empty() && !configured.empty() &&
      spoken::callsign_matches(transcript, configured)) {
    // They said who they are. From now on this controller knows them.
    remember_callsign(controller, spoken::callsign_key(configured), configured);
    brief.callsign_known = true;
    ledger.add("CALLSIGN", configured, spoken::callsign_key(configured),
               "the aircraft you are talking to - address them by this");
    return;
  }

  brief.callsign_known = false;
  ledger.add("STATION", "Station calling", "station calling",
             "use this when you do not yet know who is transmitting");
}

void add_traffic(const xplane_context::XPlaneContext &ctx,
                 const traffic_context::TrafficContext &traffic,
                 Ledger &ledger, std::string &situation) {
  if (traffic.targets.empty())
    return;

  // Nearest few, closest first. The reader already sorted by distance,
  // but do not depend on it.
  std::vector<const traffic_context::TrafficTarget *> near;
  for (const auto &t : traffic.targets)
    if (t.distance_to_user_nm < 20.0)
      near.push_back(&t);
  std::sort(near.begin(), near.end(),
            [](const auto *a, const auto *b) {
              return a->distance_to_user_nm < b->distance_to_user_nm;
            });
  if (near.empty())
    return;

  line(situation, "OTHER AIRCRAFT NEARBY (read-only - you observe them, you "
                  "do not control them):");
  size_t shown = 0;
  for (const auto *t : near) {
    if (shown >= 4)
      break;
    const std::string what =
        t->icao_type.empty() ? std::string("aircraft") : t->icao_type;
    const char *phase = "";
    switch (t->phase) {
    case traffic_context::TrafficPhase::Final:
      phase = ", on final";
      break;
    case traffic_context::TrafficPhase::Pattern:
      phase = ", in the circuit";
      break;
    case traffic_context::TrafficPhase::OnGround:
    case traffic_context::TrafficPhase::Taxi:
      phase = ", on the ground";
      break;
    case traffic_context::TrafficPhase::Takeoff:
      phase = ", departing";
      break;
    default:
      break;
    }
    line(situation, fmt("  - %s %s, %.0f miles, %d feet%s",
                        t->callsign.empty() ? "unknown" : t->callsign.c_str(),
                        what.c_str(), t->distance_to_user_nm,
                        static_cast<int>(t->alt_msl_ft / 100.0) * 100, phase));
    ++shown;
  }

  // The single most relevant one gets a slot so it can be called out.
  const auto *t = near.front();
  const double clock =
      traffic_geometry::clock_position(ctx.heading_true, t->bearing_from_user_deg);
  const int clock_int = static_cast<int>(std::lround(clock));
  std::string desc = spoken::cardinal(clock_int) + " o'clock, " +
                     spoken::miles(static_cast<int>(
                         std::lround(t->distance_to_user_nm)));
  const double diff = t->alt_msl_ft - ctx.altitude_ft_msl;
  if (std::fabs(diff) < 300.0)
    desc += ", same altitude";
  else
    desc += ", " + spoken::cardinal(static_cast<int>(std::lround(
                       std::fabs(diff) / 100.0)) * 100) +
            (diff > 0 ? " feet above" : " feet below");
  ledger.add("TRAFFIC", desc,
             fmt("%d o'clock %.0fnm", clock_int, t->distance_to_user_nm),
             "the nearest aircraft, described the way you would call it out");
}

} // namespace

Brief build(const xplane_context::XPlaneContext &ctx,
            const traffic_context::TrafficContext &traffic,
            const std::string &transcript) {
  Brief b;
  b.controller = resolve_controller(ctx);
  b.towered = ctx.is_towered_airport;
  Ledger &L = b.ledger;
  Proposal &P = b.proposal;
  const Assignment &A = state().assign;
  b.assign = A;
  b.sim.on_ground = ctx.on_ground;
  b.sim.groundspeed_kts = ctx.groundspeed_kts;
  b.sim.height_agl_ft = ctx.height_agl_ft;
  const simbrief_ofp::OfpData ofp = simbrief_ofp::get();

  // ── Identity ──────────────────────────────────────────────────
  resolve_identity(b.controller, transcript, b, L);
  if (b.controller.valid())
    L.add("ATC", b.controller.name, b.controller.name,
          "your own position - use it when you identify yourself");

  // ── Airport ───────────────────────────────────────────────────
  if (!ctx.nearest_airport_id.empty()) {
    const std::string name = ctx.nearest_airport_name.empty()
                                 ? ctx.nearest_airport_id
                                 : ctx.nearest_airport_name;
    L.add("AIRPORT", name, name, "the airport you serve");
  }

  // ── Runway ────────────────────────────────────────────────────
  // An assignment already in force wins over the wind-derived choice,
  // so a controller never contradicts a clearance it already gave.
  const std::string runway =
      A.runway.empty() ? ctx.active_runway : A.runway;
  P.runway = runway;
  if (!runway.empty()) {
    L.add("RUNWAY", spoken::runway(runway), runway,
          "the runway in use for this aircraft");
    if (const auto *end = find_runway_end(ctx, runway)) {
      P.runway_heading = static_cast<int>(std::lround(end->heading_deg));
      L.add("RUNWAY_HEADING", spoken::heading(P.runway_heading),
            fmt("%03d", P.runway_heading), "the runway's own heading");
    }
    // The reciprocal, for a circuit or an opposite-direction departure.
    for (const auto &rw : ctx.runways) {
      if (rw.end1.number == runway && !rw.end2.number.empty())
        L.add("RUNWAY_OPPOSITE", spoken::runway(rw.end2.number),
              rw.end2.number, "the other end of the same runway");
      else if (rw.end2.number == runway && !rw.end1.number.empty())
        L.add("RUNWAY_OPPOSITE", spoken::runway(rw.end1.number),
              rw.end1.number, "the other end of the same runway");
    }
  }
  {
    const auto it = ctx.runway_holding_points.find(runway);
    if (it != ctx.runway_holding_points.end() && !it->second.empty())
      L.add("HOLDING_POINT", spoken::alphanumeric(it->second), it->second,
            "the holding point for that runway");
  }

  // ── Weather ───────────────────────────────────────────────────
  L.add("WIND",
        spoken::wind(static_cast<int>(std::lround(ctx.wind_direction_deg)),
                     static_cast<int>(std::lround(ctx.wind_speed_kt))),
        fmt("%03d/%02d", static_cast<int>(std::lround(ctx.wind_direction_deg)),
            static_cast<int>(std::lround(ctx.wind_speed_kt))),
        "surface wind");
  if (uses_inhg(ctx.nearest_airport_id))
    L.add("ALTIMETER", spoken::altimeter_inhg(ctx.qnh_inhg),
          fmt("%.2f inHg", ctx.qnh_inhg), "altimeter setting");
  else
    L.add("ALTIMETER", spoken::qnh_hpa(ctx.qnh_hpa),
          fmt("%d hPa", ctx.qnh_hpa), "QNH");
  L.add("TEMPERATURE", spoken::cardinal(static_cast<int>(std::lround(ctx.temperature_c))),
        fmt("%d C", static_cast<int>(std::lround(ctx.temperature_c))),
        "temperature in Celsius");
  L.add("DEWPOINT", spoken::cardinal(static_cast<int>(std::lround(ctx.dewpoint_c))),
        fmt("%d C", static_cast<int>(std::lround(ctx.dewpoint_c))),
        "dewpoint in Celsius");
  if (ctx.visibility_m > 0.0f) {
    const int km = static_cast<int>(ctx.visibility_m / 1000.0f);
    L.add("VISIBILITY",
          ctx.visibility_m >= 9999.0f ? "one zero kilometres or more"
                                      : spoken::cardinal(km) + " kilometres",
          fmt("%.0f m", ctx.visibility_m), "visibility");
  }

  // ── Frequencies ───────────────────────────────────────────────
  const auto &F = ctx.airport_freqs;
  add_frequency(L, F, FT::TOWER, "FREQ_TOWER", "Tower frequency");
  add_frequency(L, F, FT::GROUND, "FREQ_GROUND", "Ground frequency");
  add_frequency(L, F, FT::DELIVERY, "FREQ_DELIVERY", "Clearance Delivery");
  add_frequency(L, F, FT::APPROACH, "FREQ_APPROACH", "Approach frequency");
  add_frequency(L, F, FT::DEPARTURE, "FREQ_DEPARTURE", "Departure frequency");
  add_frequency(L, F, FT::ATIS, "FREQ_ATIS", "ATIS frequency");
  add_frequency(L, F, FT::UNICOM, "FREQ_UNICOM", "common traffic frequency");

  pick_handoff(ctx, b.controller, P);
  if (P.handoff_khz != 0) {
    L.add("HANDOFF", P.handoff_name, P.handoff_name,
          "the next controller for this aircraft");
    L.add("HANDOFF_FREQ", spoken::frequency_khz(P.handoff_khz),
          fmt("%.3f", P.handoff_khz / 1000.0), "their frequency");
  }

  // ── Transponder ───────────────────────────────────────────────
  P.squawk = A.squawk != 0 ? A.squawk : allocate_squawk();
  L.add("SQUAWK", spoken::squawk(P.squawk), fmt("%04d", P.squawk),
        A.squawk != 0 ? "the code this aircraft is already squawking"
                      : "an unused code you may assign");

  // ── Aircraft and current state ────────────────────────────────
  {
    const std::string type = settings::aircraft_type().empty()
                                 ? ctx.aircraft_icao
                                 : settings::aircraft_type();
    if (!type.empty())
      L.add("AIRCRAFT_TYPE", spoken::identifier(type), type,
            "the aircraft type");
  }
  {
    const int alt = static_cast<int>(std::lround(ctx.altitude_ft_msl / 100.0)) * 100;
    if (alt > 0)
      L.add("ALTITUDE_NOW", spoken::altitude(alt, false), fmt("%d ft", alt),
            "the aircraft's current altitude");
  }
  L.add("HEADING_NOW", spoken::heading(static_cast<int>(std::lround(ctx.heading_true))),
        fmt("%03d", static_cast<int>(std::lround(ctx.heading_true))),
        "the aircraft's current heading");
  {
    const std::string pos = position_phrase(ctx);
    if (!pos.empty())
      L.add("POSITION", pos, pos, "where the aircraft is relative to the field");
  }
  if (ctx.transition_alt_ft > 0)
    L.add("TRANSITION_ALTITUDE", spoken::altitude(ctx.transition_alt_ft, false),
          fmt("%d ft", ctx.transition_alt_ft), "the transition altitude here");

  // ── Time ──────────────────────────────────────────────────────
  {
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    L.add("TIME", spoken::zulu_time(utc.tm_hour, utc.tm_min),
          fmt("%02d%02dZ", utc.tm_hour, utc.tm_min), "the time, Zulu");
  }

  // ── Flight plan and procedures ────────────────────────────────
  const std::string cifp = paths::cifp_dir();
  if (ofp.valid) {
    if (!ofp.destination_icao.empty()) {
      P.destination = ofp.destination_icao;
      const std::string dest_name = ofp.destination_name.empty()
                                        ? ofp.destination_icao
                                        : ofp.destination_name;
      L.add("DESTINATION", dest_name, ofp.destination_icao,
            "the filed destination");
    }
    if (ofp.cruise_alt_ft > 0) {
      P.cruise_alt_ft = ofp.cruise_alt_ft;
      P.cruise_is_fl = ofp.cruise_alt_ft >= 18000;
      L.add("ALT_CRUISE", spoken::altitude(P.cruise_alt_ft, P.cruise_is_fl),
            fmt("%d ft", P.cruise_alt_ft), "the filed cruise level");
    }
    if (!ofp.fpl_first_fix.empty())
      L.add("FIRST_FIX", spoken::identifier(ofp.fpl_first_fix),
            ofp.fpl_first_fix, "first fix on the filed route");
  }

  // SID for the departure runway, resolved against the real CIFP so the
  // procedure name and its initial altitude are the published ones.
  if (!cifp.empty() && !ctx.nearest_airport_id.empty() && !runway.empty()) {
    std::string sid = ctx.ifr_cifp_sid;
    if (sid.empty() && !ofp.fpl_first_fix.empty())
      sid = cifp_reader::sid_name_for_last_fix(cifp, ctx.nearest_airport_id,
                                               runway, ofp.fpl_first_fix);
    if (sid.empty())
      sid = cifp_reader::sid_name_for_runway(cifp, ctx.nearest_airport_id,
                                             runway);
    if (!sid.empty()) {
      P.sid = sid;
      L.add("SID", spoken::procedure(sid), sid,
            "the published departure procedure for that runway");
      const std::string last =
          cifp_reader::sid_last_fix(cifp, ctx.nearest_airport_id, sid);
      if (!last.empty())
        L.add("SID_LAST_FIX", spoken::identifier(last), last,
              "the fix the departure ends at");
    }
    const cifp_reader::CifpAlt init =
        cifp_reader::initial_altitude(cifp, ctx.nearest_airport_id, runway);
    if (init.feet > 0) {
      P.initial_alt_ft = init.feet;
      P.initial_is_fl = init.is_fl;
      L.add("ALT_INITIAL", spoken::altitude(init.feet, init.is_fl),
            fmt("%d ft", init.feet),
            "the published initial climb altitude for that departure");
    }
  }

  // Arrival side: the approach that actually exists at the destination.
  if (!cifp.empty() && ofp.valid && !ofp.destination_icao.empty()) {
    const std::string dest_rwy =
        A.approach_runway.empty()
            ? cifp_reader::best_runway_for_approach(
                  cifp, ofp.destination_icao, ctx.wind_direction_deg,
                  ctx.visibility_m)
            : A.approach_runway;
    if (!dest_rwy.empty()) {
      const cifp_reader::ApproachInfo app = cifp_reader::best_approach(
          cifp, ofp.destination_icao, dest_rwy, ctx.visibility_m);
      if (!app.type_str.empty()) {
        P.approach = app.designator;
        P.approach_type = app.type_str;
        P.approach_runway = app.runway;
        L.add("APPROACH", app.type_str, app.type_str,
              "the approach type available at the destination");
        L.add("APPROACH_RUNWAY", spoken::runway(app.runway), app.runway,
              "the landing runway that approach serves");
      }
      const std::string star = A.star.empty()
                                   ? cifp_reader::first_star_for_runway(
                                         cifp, ofp.destination_icao, dest_rwy)
                                   : A.star;
      if (!star.empty()) {
        P.star = star;
        L.add("STAR", spoken::procedure(star), star,
              "the published arrival for that runway");
      }
    }
  }

  // ── Standing clearances as slots ──────────────────────────────
  if (A.cleared_alt_ft > 0)
    L.add("ALT_CLEARED", spoken::altitude(A.cleared_alt_ft, A.cleared_is_fl),
          fmt("%d ft", A.cleared_alt_ft),
          "the altitude this aircraft is currently cleared to");
  {
    // A sensible next descent step, so a descent instruction has a real
    // number behind it rather than an invented one.
    int floor_ft = 3000;
    if (!ctx.nearest_airport_id.empty())
      floor_ft = static_cast<int>(
                     xplane_context::airport_elevation_ft(ctx.nearest_airport_id)) +
                 3000;
    const int now = static_cast<int>(ctx.altitude_ft_msl);
    int target = std::max(floor_ft, ((now - 4000) / 1000) * 1000);
    if (target > 0 && target < now) {
      P.descend_alt_ft = target;
      P.descend_is_fl = target >= 18000;
      L.add("ALT_DESCENT", spoken::altitude(target, P.descend_is_fl),
            fmt("%d ft", target), "a suitable next descent altitude");
    }
  }
  if (A.assigned_heading >= 0)
    L.add("HEADING", spoken::heading(A.assigned_heading),
          fmt("%03d", A.assigned_heading), "the heading already assigned");
  else if (P.runway_heading >= 0)
    L.add("HEADING", spoken::heading(P.runway_heading),
          fmt("%03d", P.runway_heading),
          "runway heading, if you need to assign one");
  if (!A.direct_fix.empty())
    L.add("DIRECT_FIX", spoken::identifier(A.direct_fix), A.direct_fix,
          "the fix this aircraft is proceeding direct to");
  else if (!ofp.fpl_first_fix.empty()) {
    P.direct_fix = ofp.fpl_first_fix;
    L.add("DIRECT_FIX", spoken::identifier(ofp.fpl_first_fix),
          ofp.fpl_first_fix, "a fix on their route you could send them direct to");
  }

  // ── Traffic ───────────────────────────────────────────────────
  add_traffic(ctx, traffic, L, b.situation);

  // ── Readback ──────────────────────────────────────────────────
  check_readback(A, transcript, b);

  // ── The prose brief ───────────────────────────────────────────
  std::string &S = b.situation;
  std::string head;
  line(head, "YOU ARE: " + (b.controller.valid()
                                ? b.controller.name
                                : std::string("nobody - this frequency has "
                                              "no controller")));
  if (!ctx.nearest_airport_id.empty())
    line(head, fmt("AIRPORT: %s (%s), %s, field elevation %d feet",
                   ctx.nearest_airport_name.c_str(),
                   ctx.nearest_airport_id.c_str(),
                   ctx.is_towered_airport ? "towered" : "uncontrolled",
                   static_cast<int>(xplane_context::airport_elevation_ft(
                       ctx.nearest_airport_id))));
  line(head, fmt("AIRCRAFT: %s, %s, %d feet, %d knots, heading %03d%s",
                 ctx.aircraft_icao.empty() ? "unknown type"
                                           : ctx.aircraft_icao.c_str(),
                 phase_description(ctx).c_str(),
                 static_cast<int>(ctx.altitude_ft_msl),
                 static_cast<int>(ctx.groundspeed_kts),
                 static_cast<int>(std::lround(ctx.heading_true)),
                 position_phrase(ctx).empty()
                     ? ""
                     : (", " + position_phrase(ctx)).c_str()));
  line(head, fmt("WEATHER: wind %03d at %d, %s, QNH %d hPa / %.2f inHg, %s",
                 static_cast<int>(std::lround(ctx.wind_direction_deg)),
                 static_cast<int>(std::lround(ctx.wind_speed_kt)),
                 ctx.visibility_m >= 9999.0f
                     ? "visibility 10 km or more"
                     : fmt("visibility %.0f m", ctx.visibility_m).c_str(),
                 ctx.qnh_hpa, ctx.qnh_inhg,
                 cloud_description(ctx.cloud_type, ctx.cloud_base_ft_msl).c_str()));

  if (ofp.valid)
    line(head, fmt("FLIGHT PLAN: IFR %s to %s, cruise %d feet%s%s",
                   ofp.origin_icao.c_str(), ofp.destination_icao.c_str(),
                   ofp.cruise_alt_ft,
                   ofp.sid_name.empty() ? ""
                                        : (", filed " + ofp.sid_name).c_str(),
                   ofp.raw_route.empty()
                       ? ""
                       : (", route " + ofp.raw_route).c_str()));
  else
    line(head, "FLIGHT PLAN: none filed - treat this as a VFR flight unless "
               "the pilot says otherwise.");

  // What has already been said and done.
  std::string cleared;
  if (A.ifr_clearance_issued)
    cleared += "  - IFR clearance issued\n";
  if (A.taxi_cleared)
    cleared += "  - cleared to taxi\n";
  if (A.lineup_cleared)
    cleared += "  - lined up and waiting\n";
  if (A.takeoff_cleared)
    cleared += "  - cleared for takeoff\n";
  if (A.approach_cleared)
    cleared += "  - cleared for the approach\n";
  if (A.landing_cleared)
    cleared += "  - cleared to land\n";
  if (!cleared.empty())
    line(head, "ALREADY ISSUED TO THIS AIRCRAFT:\n" + cleared);
  else
    line(head, "ALREADY ISSUED TO THIS AIRCRAFT: nothing yet.");

  if (!b.callsign_known)
    line(head, "IDENTITY: you do not know who is transmitting. You have not "
               "been given a callsign on this frequency. Do not guess one, "
               "and do not use {CALLSIGN} - it does not exist. If the "
               "transmission is a normal request, ask who is calling.");
  else
    line(head, "IDENTITY: you know this aircraft - address them as "
               "{CALLSIGN}.");

  if (!b.readback_note.empty())
    line(head, b.readback_note);

  b.situation = head + S;
  return b;
}

} // namespace atc

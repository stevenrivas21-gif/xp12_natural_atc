/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// M0 groundwork tests for the LLM-phrasing redesign (see CLAUDE.md's
// Response Phrasing section). ClearanceFacts is pure additive plumbing at
// this stage -- nothing reads it yet -- so these tests only establish two
// invariants a future phrasing stage (M1+) will depend on:
//
//   1. A successful template-driven response (main pipeline, or the
//      pattern_flow sequencing overlay rewriting it) populates
//      ClearanceFacts with the exact intent/state/vars/text that went
//      into it -- the future phrasing validator's ground truth.
//   2. A precondition-guard rejection / correction (never a phrasing
//      candidate) leaves ClearanceFacts empty -- that emptiness IS the
//      "do not phrase this" signal a future gate will check.
//
// No existing test's assertions on resp.text change -- M0 adds a field,
// it does not alter response text or behavior.

#include "atc/atc_state_machine.hpp"
#include "atc/atc_templates.hpp"
#include "atc/flows/pattern_flow.hpp"
#include "atc/intent_parser.hpp"
#include "core/xplane_context.hpp"
#include "data/traffic_context.hpp"

#include <catch2/catch_amalgamated.hpp>

#include <cmath>

using atc_state_machine::ATCState;

namespace {

void prime() { atc_templates::reload(); }

xplane_context::XPlaneContext towered_ground_ctx() {
  xplane_context::XPlaneContext ctx{};
  ctx.on_ground = true;
  ctx.is_towered_airport = true;
  ctx.nearest_airport_id = "LSZG";
  ctx.frequency_type = xplane_context::FrequencyType::GROUND;
  return ctx;
}

// ── Minimal geometry fixture for the pattern_flow overlay test ─────────────
// Mirrors test_landing_sequence.cpp's helpers (LSZH RWY 14) so the
// "runway occupied" trigger is known-good rather than freshly derived.

constexpr double kThrLat = 47.4794;
constexpr double kThrLon = 8.5253;
constexpr double kRwyHeadingDeg = 137.0;
constexpr double kRwyLengthM = 3700.0;

void offset_meters(double base_lat, double base_lon, double track_deg,
                   double dist_m, double &out_lat, double &out_lon) {
  constexpr double kDeg2Rad = M_PI / 180.0;
  constexpr double kEarthRadiusM = 6371000.0;
  const double dlat_m = dist_m * std::cos(track_deg * kDeg2Rad);
  const double dlon_m = dist_m * std::sin(track_deg * kDeg2Rad);
  out_lat = base_lat + (dlat_m / kEarthRadiusM) * (180.0 / M_PI);
  out_lon = base_lon + (dlon_m / (kEarthRadiusM *
                                  std::cos(base_lat * kDeg2Rad))) *
                          (180.0 / M_PI);
}

// A ground-phase target sitting on the runway centerline -- triggers
// SequenceResult::runway_occupied in compute_landing_sequence().
traffic_context::TrafficTarget runway_occupant(double along_m) {
  traffic_context::TrafficTarget t;
  t.modeS_id = 0xC1;
  t.callsign = "OCC";
  t.icao_type = "C172";
  offset_meters(kThrLat, kThrLon, kRwyHeadingDeg, along_m, t.lat, t.lon);
  t.alt_agl_ft = 0.0;
  t.alt_msl_ft = 0.0;
  t.groundspeed_kts = 20.0;
  t.vertical_speed_fpm = 0.0;
  t.track_deg = kRwyHeadingDeg;
  t.phase = traffic_context::TrafficPhase::Landed;
  return t;
}

xplane_context::XPlaneContext lszh_rwy14_ctx() {
  xplane_context::XPlaneContext ctx{};
  ctx.nearest_airport_id = "LSZH";
  ctx.active_runway = "14";

  xplane_context::RunwayInfo rwy;
  rwy.end1.number = "14";
  rwy.end1.lat = kThrLat;
  rwy.end1.lon = kThrLon;
  rwy.end1.heading_deg = static_cast<float>(kRwyHeadingDeg);
  rwy.end2.number = "32";
  const double reciprocal = std::fmod(kRwyHeadingDeg + 180.0, 360.0);
  offset_meters(kThrLat, kThrLon, kRwyHeadingDeg, kRwyLengthM, rwy.end2.lat,
               rwy.end2.lon);
  rwy.end2.heading_deg = static_cast<float>(reciprocal);
  rwy.length_m = static_cast<float>(kRwyLengthM);
  ctx.runways.push_back(rwy);

  // User 1 NM short of the threshold, on the extended centerline.
  offset_meters(kThrLat, kThrLon, reciprocal, 1.0 * 1852.0, ctx.latitude,
               ctx.longitude);
  return ctx;
}

} // namespace

TEST_CASE("clearance_facts: successful check-in populates facts",
          "[clearance_facts]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg;
  msg.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg.callsign = "Hotel Bravo Alpha Kilo Alpha";
  msg.confidence = 0.9f;

  auto resp = atc_state_machine::process(msg, ctx, 100.0);

  REQUIRE_FALSE(resp.facts.empty());
  REQUIRE(resp.facts.intent_key == "INITIAL_CALL_GROUND");
  REQUIRE(resp.facts.state_key == "IDLE");
  REQUIRE(resp.facts.deterministic_text == resp.text);
  REQUIRE(resp.facts.requires_readback == resp.requires_readback);
  REQUIRE(resp.facts.vars.at("callsign") == msg.callsign);
}

TEST_CASE("clearance_facts: a precondition-guard rejection leaves facts empty",
          "[clearance_facts]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg;
  msg.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg.confidence = 0.9f;
  // msg.callsign deliberately left empty -- check_callsign_precondition()
  // rejects before the template lookup is ever reached.

  auto resp = atc_state_machine::process(msg, ctx, 100.0);

  REQUIRE_FALSE(resp.text.empty());
  REQUIRE(resp.text.find("callsign") != std::string::npos);
  REQUIRE(resp.facts.empty());
}

TEST_CASE("clearance_facts: pattern_flow's sequencing overlay updates facts "
          "to match its own rewritten text",
          "[clearance_facts][pattern_flow]") {
  atc_state_machine::init();
  prime();

  atc_state_machine::ATCResponse resp;
  resp.text = "Hotel Bravo Alpha Kilo Alpha, cleared to land runway 14.";
  resp.next_state = ATCState::LANDING_CLEARED;
  resp.requires_readback = true; // set by the (simulated) main pipeline

  std::map<std::string, std::string> vars{
      {"callsign", "Hotel Bravo Alpha Kilo Alpha"}, {"runway", "14"}};

  traffic_context::TrafficContext traffic;
  traffic.targets.push_back(runway_occupant(600.0));

  auto ctx = lszh_rwy14_ctx();
  intent_parser::PilotMessage msg; // unused by this overlay (params kept
                                   // symmetric with the production call site)

  pattern_flow::apply_landing_sequence(msg, ctx, traffic, vars, resp);

  INFO("resp.text = " << resp.text);
  REQUIRE(resp.text == "Hotel Bravo Alpha Kilo Alpha, continue approach, "
                       "traffic on the runway.");
  REQUIRE_FALSE(resp.facts.empty());
  REQUIRE(resp.facts.intent_key == "continue_approach_traffic_runway");
  REQUIRE(resp.facts.state_key == "Pattern/LANDING_CLEARED");
  REQUIRE(resp.facts.deterministic_text == resp.text);
  // The overlay only ever rewrites resp.text -- resp.requires_readback stays
  // whatever the main pipeline set (true here), and facts must mirror that
  // actually-enforced value, NOT the overlay template's own declared value
  // (continue_approach_traffic_runway declares requires_readback: false).
  REQUIRE(resp.facts.requires_readback == true);
  REQUIRE(resp.facts.requires_readback == resp.requires_readback);
}

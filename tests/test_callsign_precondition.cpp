/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// Unit tests for the callsign-context audit fix:
//   - A check-in intent (INITIAL_CALL_*) with no callsign anywhere --
//     neither this transmission nor a prior lock -- must be challenged
//     ("say your callsign") instead of silently answering via
//     settings::pilot_callsign(). State must not advance.
//   - A check-in intent WITH a callsign proceeds normally and locks it.
//   - A LATER check-in intent (simulating a new controller) with a
//     fresh, different callsign re-locks session_callsign() to the new
//     value, instead of being silently discarded by the old
//     "already locked" guard.
//   - A non-check-in intent can NEVER hijack the lock, even if its
//     (mis-parsed) msg.callsign differs from what's already locked --
//     this is the original mid-session-mishear protection and must
//     survive unchanged.

#include "atc/atc_state_machine.hpp"
#include "atc/atc_templates.hpp"
#include "atc/intent_parser.hpp"
#include "core/xplane_context.hpp"

#include <catch2/catch_amalgamated.hpp>

using atc_state_machine::ATCState;

namespace {
// Templates are lazily/globally loaded and this file's TEST_CASEs assert
// on real response text (not just "non-empty"), so -- unlike sibling
// files that only check for a non-empty reply -- this one cannot rely
// on some earlier test file's setup call having already loaded them.
// Mirrors test_traffic_dialog.cpp's prime() pattern.
void prime() { atc_templates::reload(); }

xplane_context::XPlaneContext towered_ground_ctx() {
  xplane_context::XPlaneContext ctx{};
  ctx.on_ground = true;
  ctx.is_towered_airport = true;
  ctx.nearest_airport_id = "LSZG";
  ctx.frequency_type = xplane_context::FrequencyType::GROUND;
  return ctx;
}
} // namespace

TEST_CASE("callsign_precondition: check-in with no callsign is challenged",
          "[callsign_precondition]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg;
  msg.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg.confidence = 0.9f;
  // msg.callsign deliberately left empty -- parser found no callsign
  // token in the transcript.

  auto resp = atc_state_machine::process(msg, ctx, 100.0);

  REQUIRE_FALSE(resp.text.empty());
  REQUIRE(resp.text.find("callsign") != std::string::npos);
  // Must NOT silently address the pilot -- settings::pilot_callsign()
  // must not have been reached for this response.
  REQUIRE(atc_state_machine::get_state() == ATCState::IDLE);
  REQUIRE(atc_state_machine::session_callsign().empty());
}

TEST_CASE("callsign_precondition: check-in WITH a callsign proceeds and locks",
          "[callsign_precondition]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg;
  msg.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg.callsign = "Hotel Bravo Alpha Kilo Alpha";
  msg.confidence = 0.9f;

  auto resp = atc_state_machine::process(msg, ctx, 100.0);
  INFO("resp.text = " << resp.text);
  INFO("resp.next_state = " << atc_state_machine::state_name(resp.next_state));

  REQUIRE_FALSE(resp.text.empty());
  REQUIRE(resp.text.find(msg.callsign) != std::string::npos);
  REQUIRE(atc_state_machine::get_state() != ATCState::IDLE);
  REQUIRE(atc_state_machine::session_callsign() == msg.callsign);
}

TEST_CASE("callsign_precondition: a later check-in re-locks to a fresh callsign",
          "[callsign_precondition]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg1;
  msg1.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg1.callsign = "Hotel Bravo Alpha Kilo Alpha";
  msg1.confidence = 0.9f;
  atc_state_machine::process(msg1, ctx, 100.0);
  REQUIRE(atc_state_machine::session_callsign() == msg1.callsign);

  // Simulate reaching Tower without ending the dialog (set_state does
  // not clear session_callsign_ for a non-IDLE target).
  atc_state_machine::set_state(ATCState::TOWER_CONTACT);
  REQUIRE(atc_state_machine::session_callsign() == msg1.callsign);

  // A fresh check-in to the new controller, this time correctly
  // extracted with a DIFFERENT string (simulating the first extraction
  // having been a partial/garbled parse) -- must overwrite the lock.
  intent_parser::PilotMessage msg2;
  msg2.intent = intent_parser::PilotIntent::INITIAL_CALL_TOWER;
  msg2.callsign = "Hotel Bravo Alpha Kilo Alpha Bravo";
  msg2.confidence = 0.9f;
  auto ctx2 = ctx;
  ctx2.frequency_type = xplane_context::FrequencyType::TOWER;

  atc_state_machine::process(msg2, ctx2, 110.0);
  REQUIRE(atc_state_machine::session_callsign() == msg2.callsign);
}

TEST_CASE("callsign_precondition: non-check-in intent cannot hijack the lock",
          "[callsign_precondition]") {
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg1;
  msg1.intent = intent_parser::PilotIntent::INITIAL_CALL_GROUND;
  msg1.callsign = "Hotel Bravo Alpha Kilo Alpha";
  msg1.confidence = 0.9f;
  atc_state_machine::process(msg1, ctx, 100.0);
  REQUIRE(atc_state_machine::session_callsign() == msg1.callsign);

  // A later, unrelated transmission whose parser output happens to
  // carry a different (mis-parsed) callsign fragment must NOT
  // overwrite the established lock -- this is the pre-existing
  // mid-session-mishear protection, unchanged by this fix.
  intent_parser::PilotMessage msg2;
  msg2.intent = intent_parser::PilotIntent::REQUEST_TAXI;
  msg2.callsign = "Delta";
  msg2.confidence = 0.7f;

  atc_state_machine::process(msg2, ctx, 110.0);
  REQUIRE(atc_state_machine::session_callsign() == msg1.callsign);
}

TEST_CASE("callsign_precondition: unintelligible transmission (UNKNOWN "
          "intent) does not address the pilot by their configured callsign",
          "[callsign_precondition]") {
  // Regression test for the gap the original fix missed: an unparseable
  // transmission ("meow", static, off-topic noise) classifies as
  // PilotIntent::UNKNOWN, not one of the INITIAL_CALL_* intents --
  // check_callsign_precondition() never runs for it, so it falls all
  // the way through to atc_templates.cpp's built-in "Say again,
  // {callsign}." fallback. That fallback's {callsign} still went
  // through settings::pilot_callsign() before this fix, so ATC greeted
  // the pilot by their real name in response to pure noise.
  atc_state_machine::init();
  prime();
  auto ctx = towered_ground_ctx();

  intent_parser::PilotMessage msg;
  msg.intent = intent_parser::PilotIntent::UNKNOWN;
  msg.raw_transcript = "meow";
  msg.confidence = 0.0f;
  // msg.callsign left empty -- nothing to extract from "meow".

  auto resp = atc_state_machine::process(msg, ctx, 100.0);
  INFO("resp.text = " << resp.text);

  REQUIRE_FALSE(resp.text.empty());
  // Must not fall back to settings::pilot_callsign() (the stub default).
  REQUIRE(resp.text.find("November One Two Three Alpha Bravo") ==
          std::string::npos);
  REQUIRE(resp.text.find("Station calling") != std::string::npos);
  REQUIRE(atc_state_machine::session_callsign().empty());
}

/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/actions.hpp"

#include <array>
#include <utility>

namespace atc {
namespace {

struct Entry {
  Action action;
  const char *name;
  const char *when;
};

// The order here is the order the model sees. Grouped by phase so the
// list reads like a controller's own mental index rather than an
// alphabetical dump.
const std::array<Entry, 30> kActions = {{
    {Action::None, "NONE", "nothing needs saying"},
    {Action::SayAgain, "SAY_AGAIN",
     "you could not make out the transmission at all"},
    {Action::AskCallsign, "ASK_CALLSIGN",
     "somebody transmitted but you do not know who - ask them to identify"},
    {Action::Acknowledge, "ACKNOWLEDGE",
     "a readback was correct, or the pilot reported something that needs "
     "only a brief acknowledgement"},
    {Action::CorrectReadback, "CORRECT_READBACK",
     "the readback was wrong - say negative and give the instruction again"},
    {Action::RadioCheck, "RADIO_CHECK", "the pilot asked for a radio check"},
    {Action::Info, "INFO",
     "answer a question: altimeter, a frequency, the weather, the runway in "
     "use, their position, anything they ask about"},
    {Action::Standby, "STANDBY", "you need a moment before you can answer"},
    {Action::Unable, "UNABLE", "the request is not something you can approve"},
    {Action::IfrClearance, "IFR_CLEARANCE",
     "issue the IFR clearance: cleared to destination, departure procedure, "
     "initial altitude, departure frequency, squawk"},
    {Action::VfrDeparture, "VFR_DEPARTURE",
     "VFR departure instruction out of the zone"},
    {Action::TaxiClearance, "TAXI_CLEARANCE", "clear the aircraft to taxi"},
    {Action::TaxiToParking, "TAXI_TO_PARKING",
     "after landing, taxi them in to the apron"},
    {Action::HoldShort, "HOLD_SHORT", "hold short of the runway"},
    {Action::LineUpAndWait, "LINE_UP_AND_WAIT",
     "line up on the runway and wait"},
    {Action::TakeoffClearance, "TAKEOFF_CLEARANCE", "cleared for takeoff"},
    {Action::DepartureInstruction, "DEPARTURE_INSTRUCTION",
     "after departure: turn, climb, or route instruction"},
    {Action::Climb, "CLIMB", "climb and maintain an altitude"},
    {Action::Descend, "DESCEND", "descend and maintain an altitude"},
    {Action::Heading, "HEADING", "assign a radar heading"},
    {Action::DirectTo, "DIRECT_TO", "cleared direct to a fix"},
    {Action::Speed, "SPEED", "a speed instruction"},
    {Action::Handoff, "HANDOFF",
     "hand the aircraft to the next controller on their frequency"},
    {Action::PatternEntry, "PATTERN_ENTRY",
     "join the circuit - which leg, which runway"},
    {Action::ApproachClearance, "APPROACH_CLEARANCE",
     "cleared for the approach"},
    {Action::LandingClearance, "LANDING_CLEARANCE", "cleared to land"},
    {Action::TouchAndGo, "TOUCH_AND_GO", "cleared for the touch and go"},
    {Action::GoAround, "GO_AROUND", "send them around"},
    {Action::TrafficAdvisory, "TRAFFIC_ADVISORY",
     "point out traffic that matters to them"},
    {Action::Squawk, "SQUAWK", "assign a transponder code on its own"},
}};

bool is_ground_facility(Facility f) {
  return f == Facility::Ground || f == Facility::Delivery;
}

bool is_radar_facility(Facility f) {
  return f == Facility::Approach || f == Facility::Departure ||
         f == Facility::Center;
}

} // namespace

const char *action_name(Action a) {
  for (const Entry &e : kActions)
    if (e.action == a)
      return e.name;
  return "NONE";
}

Action action_from_name(const std::string &name) {
  for (const Entry &e : kActions)
    if (name == e.name)
      return e.action;
  return Action::None;
}

std::string action_catalog() {
  std::string out;
  for (const Entry &e : kActions) {
    if (e.action == Action::None)
      continue;
    out += "  ";
    out += e.name;
    out += " - ";
    out += e.when;
    out += '\n';
  }
  return out;
}

bool requires_callsign(Action a) {
  switch (a) {
  case Action::None:
  case Action::SayAgain:
  case Action::AskCallsign:
    return false;
  default:
    return true;
  }
}

Verdict authorise(Action a, const ControllerId &controller,
                  const AuthSnapshot &sim, const Assignment &assign) {
  Verdict v;
  v.allowed = true;

  const Facility f = controller.facility;
  const bool airborne = !sim.on_ground;

  // A controller with no authority at all: on UNICOM there is nobody to
  // clear anybody for anything, only other pilots listening.
  if (f == Facility::Unicom) {
    switch (a) {
    case Action::Acknowledge:
    case Action::Info:
    case Action::TrafficAdvisory:
    case Action::SayAgain:
    case Action::AskCallsign:
    case Action::None:
      return v;
    default:
      v.allowed = false;
      v.substitute = Action::Info;
      v.reason = "This is an uncontrolled field on a common traffic "
                 "frequency. You cannot clear anyone for anything - you can "
                 "only acknowledge, pass information, and mention traffic.";
      return v;
    }
  }

  switch (a) {
  case Action::TakeoffClearance:
  case Action::LineUpAndWait:
  case Action::LandingClearance:
  case Action::TouchAndGo:
  case Action::GoAround:
    // Runway authority belongs to Tower alone.
    if (f != Facility::Tower) {
      v.allowed = false;
      v.substitute = Action::Handoff;
      v.reason = "Only Tower controls the runway. You are " + controller.name +
                 ". Send them to Tower instead of clearing them.";
      return v;
    }
    if ((a == Action::TakeoffClearance || a == Action::LineUpAndWait) &&
        airborne) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is already airborne - a takeoff clearance "
                 "makes no sense.";
      return v;
    }
    if (a == Action::LandingClearance && !airborne &&
        sim.groundspeed_kts < 40.0f) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is on the ground and not moving - it cannot "
                 "be cleared to land.";
      return v;
    }
    return v;

  case Action::TaxiClearance:
  case Action::TaxiToParking:
  case Action::HoldShort:
    if (airborne) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is airborne - taxi instructions do not apply.";
      return v;
    }
    if (is_radar_facility(f)) {
      v.allowed = false;
      v.substitute = Action::Handoff;
      v.reason = "You are a radar controller and do not issue taxi "
                 "instructions. Hand them to Ground.";
      return v;
    }
    return v;

  case Action::IfrClearance:
    // Delivery, Ground and Tower all deliver clearances depending on the
    // field; a radar controller can too when the pilot is already up.
    if (!is_ground_facility(f) && f != Facility::Tower && !is_radar_facility(f)) {
      v.allowed = false;
      v.substitute = Action::Standby;
      v.reason = "You are not in a position to issue an IFR clearance.";
      return v;
    }
    return v;

  case Action::ApproachClearance:
    if (!is_radar_facility(f) && f != Facility::Tower) {
      v.allowed = false;
      v.substitute = Action::Handoff;
      v.reason = "Approach clearances come from a radar controller or Tower.";
      return v;
    }
    if (!airborne) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is on the ground.";
      return v;
    }
    return v;

  case Action::Climb:
  case Action::Descend:
  case Action::Heading:
  case Action::DirectTo:
  case Action::Speed:
    if (!airborne) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is still on the ground - an en-route "
                 "instruction does not apply yet.";
      return v;
    }
    if (is_ground_facility(f)) {
      v.allowed = false;
      v.substitute = Action::Handoff;
      v.reason = "You work the ground. Airborne instructions are not yours "
                 "to give.";
      return v;
    }
    return v;

  case Action::PatternEntry:
    if (!airborne) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "The aircraft is on the ground.";
      return v;
    }
    return v;

  case Action::Handoff:
    if (assign.handoff_khz == 0) {
      v.allowed = false;
      v.substitute = Action::Acknowledge;
      v.reason = "There is no next frequency available to hand them to, so "
                 "do not offer one.";
      return v;
    }
    return v;

  default:
    return v;
  }
}

void commit(Action a, const Proposal &p, Assignment &assign) {
  auto clear_readback = [&]() {
    assign.expect_alt_ft = 0;
    assign.expect_squawk = 0;
    assign.expect_heading = -1;
    assign.expect_runway.clear();
    assign.expect_summary.clear();
  };

  switch (a) {
  case Action::IfrClearance:
    assign.ifr_clearance_issued = true;
    assign.cleared_to = p.destination;
    assign.sid = p.sid;
    assign.runway = p.runway;
    assign.squawk = p.squawk;
    assign.initial_alt_ft = p.initial_alt_ft;
    assign.initial_is_fl = p.initial_is_fl;
    assign.cleared_alt_ft = p.initial_alt_ft;
    assign.cleared_is_fl = p.initial_is_fl;
    assign.handoff_khz = p.handoff_khz;
    assign.handoff_name = p.handoff_name;
    clear_readback();
    assign.expect_alt_ft = p.initial_alt_ft;
    assign.expect_squawk = p.squawk;
    assign.expect_summary = "the full clearance readback";
    break;

  case Action::VfrDeparture:
    assign.runway = p.runway;
    if (p.squawk != 0)
      assign.squawk = p.squawk;
    clear_readback();
    assign.expect_squawk = p.squawk;
    assign.expect_summary = "the departure instruction";
    break;

  case Action::TaxiClearance:
    assign.taxi_cleared = true;
    assign.runway = p.runway;
    clear_readback();
    assign.expect_runway = p.runway;
    assign.expect_summary = "the taxi clearance";
    break;

  case Action::TaxiToParking:
    assign.taxi_cleared = true;
    assign.landing_cleared = false;
    assign.takeoff_cleared = false;
    clear_readback();
    break;

  case Action::LineUpAndWait:
    assign.lineup_cleared = true;
    assign.runway = p.runway;
    clear_readback();
    assign.expect_runway = p.runway;
    assign.expect_summary = "line up and wait";
    break;

  case Action::TakeoffClearance:
    assign.takeoff_cleared = true;
    assign.lineup_cleared = false;
    assign.runway = p.runway;
    clear_readback();
    assign.expect_runway = p.runway;
    assign.expect_summary = "the takeoff clearance";
    break;

  case Action::Climb:
    assign.cleared_alt_ft = p.cruise_alt_ft;
    assign.cleared_is_fl = p.cruise_is_fl;
    clear_readback();
    assign.expect_alt_ft = p.cruise_alt_ft;
    assign.expect_summary = "the climb clearance";
    break;

  case Action::Descend:
    assign.cleared_alt_ft = p.descend_alt_ft;
    assign.cleared_is_fl = p.descend_is_fl;
    clear_readback();
    assign.expect_alt_ft = p.descend_alt_ft;
    assign.expect_summary = "the descent clearance";
    break;

  case Action::Heading:
    assign.assigned_heading = p.runway_heading;
    clear_readback();
    assign.expect_heading = p.runway_heading;
    assign.expect_summary = "the assigned heading";
    break;

  case Action::DirectTo:
    assign.direct_fix = p.direct_fix;
    assign.assigned_heading = -1;
    clear_readback();
    break;

  case Action::Squawk:
    assign.squawk = p.squawk;
    clear_readback();
    assign.expect_squawk = p.squawk;
    assign.expect_summary = "the squawk code";
    break;

  case Action::ApproachClearance:
    assign.approach_cleared = true;
    assign.approach = p.approach;
    assign.approach_type = p.approach_type;
    assign.approach_runway = p.approach_runway;
    assign.star = p.star;
    clear_readback();
    assign.expect_summary = "the approach clearance";
    break;

  case Action::LandingClearance:
    assign.landing_cleared = true;
    assign.runway = p.approach_runway.empty() ? p.runway : p.approach_runway;
    clear_readback();
    assign.expect_runway = assign.runway;
    assign.expect_summary = "the landing clearance";
    break;

  case Action::TouchAndGo:
    assign.landing_cleared = false;
    assign.runway = p.runway;
    clear_readback();
    assign.expect_runway = p.runway;
    break;

  case Action::GoAround:
    assign.landing_cleared = false;
    assign.approach_cleared = false;
    clear_readback();
    break;

  case Action::PatternEntry:
    assign.runway = p.runway;
    clear_readback();
    assign.expect_runway = p.runway;
    break;

  case Action::Handoff:
    assign.handoff_khz = p.handoff_khz;
    assign.handoff_name = p.handoff_name;
    clear_readback();
    break;

  case Action::Acknowledge:
  case Action::CorrectReadback:
    // A correct readback closes the loop; a wrong one leaves the
    // expectation standing so the next attempt is checked too.
    if (a == Action::Acknowledge)
      clear_readback();
    break;

  default:
    break;
  }
}

std::string fallback_speech(Action a, const Ledger &ledger) {
  const bool cs = ledger.has("CALLSIGN");
  const std::string who = cs ? "{CALLSIGN}, " : "";

  switch (a) {
  case Action::SayAgain:
    return cs ? "{CALLSIGN}, say again." : "Station calling, say again.";
  case Action::AskCallsign:
    return "Station calling, say your callsign.";
  case Action::RadioCheck:
    return who + "read you loud and clear.";
  case Action::Standby:
    return who + "standby.";
  case Action::Unable:
    return who + "unable.";
  case Action::CorrectReadback:
    return who + "negative. I say again.";
  case Action::IfrClearance:
    return who + "cleared to {DEST} via the {SID} departure, runway {RUNWAY}, "
                 "climb {ALT_INITIAL}, squawk {SQUAWK}.";
  case Action::VfrDeparture:
    return who + "runway {RUNWAY}, wind {WIND}, squawk {SQUAWK}.";
  case Action::TaxiClearance:
    return who + "taxi to holding point runway {RUNWAY}, QNH {ALTIMETER}.";
  case Action::TaxiToParking:
    return who + "taxi to the apron.";
  case Action::HoldShort:
    return who + "hold short runway {RUNWAY}.";
  case Action::LineUpAndWait:
    return who + "runway {RUNWAY}, line up and wait.";
  case Action::TakeoffClearance:
    return who + "wind {WIND}, runway {RUNWAY}, cleared for takeoff.";
  case Action::DepartureInstruction:
    return who + "after departure, climb {ALT_INITIAL}.";
  case Action::Climb:
    return who + "climb and maintain {ALT_CLEARED}.";
  case Action::Descend:
    return who + "descend and maintain {ALT_DESCENT}.";
  case Action::Heading:
    return who + "fly heading {HEADING}.";
  case Action::DirectTo:
    return who + "proceed direct {DIRECT_FIX}.";
  case Action::Handoff:
    return who + "contact {HANDOFF} on {HANDOFF_FREQ}.";
  case Action::PatternEntry:
    return who + "join left downwind runway {RUNWAY}, QNH {ALTIMETER}.";
  case Action::ApproachClearance:
    return who + "cleared {APPROACH} approach runway {APPROACH_RUNWAY}.";
  case Action::LandingClearance:
    return who + "wind {WIND}, runway {RUNWAY}, cleared to land.";
  case Action::TouchAndGo:
    return who + "runway {RUNWAY}, cleared touch and go.";
  case Action::GoAround:
    return who + "go around, I say again, go around.";
  case Action::TrafficAdvisory:
    return who + "traffic {TRAFFIC}.";
  case Action::Squawk:
    return who + "squawk {SQUAWK}.";
  case Action::Info:
    return who + "QNH {ALTIMETER}, runway in use {RUNWAY}.";
  case Action::Acknowledge:
  case Action::None:
    break;
  }
  return who + "roger.";
}

} // namespace atc

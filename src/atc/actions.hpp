/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_ACTIONS_HPP
#define ATC_ACTIONS_HPP

#include <string>
#include <vector>

#include "atc/facts.hpp"
#include "atc/session.hpp"

// The model decides what a controller would DO; the plugin decides
// whether that is something this controller CAN do, and what it means for
// the flight afterwards.
//
// Splitting it this way is what keeps the conversation open-ended without
// letting it go wrong: phrasing and intent are the model's, authority and
// consequence are the plugin's.
namespace atc {

enum class Action {
  None,
  SayAgain,
  AskCallsign,
  Acknowledge,       // roger, readback correct
  CorrectReadback,   // negative - here it is again
  RadioCheck,
  Info,              // answer a question: altimeter, frequency, weather, position
  Standby,
  Unable,
  IfrClearance,
  VfrDeparture,      // VFR departure instruction / clearance out of the zone
  TaxiClearance,
  TaxiToParking,
  HoldShort,
  LineUpAndWait,
  TakeoffClearance,
  DepartureInstruction,
  Climb,
  Descend,
  Heading,
  DirectTo,
  Speed,
  Handoff,
  PatternEntry,
  ApproachClearance,
  LandingClearance,
  TouchAndGo,
  GoAround,
  TrafficAdvisory,
  Squawk,
};

// Wire names, as the model writes them in its JSON reply.
const char *action_name(Action a);
Action action_from_name(const std::string &name);
// The full list, rendered for the prompt with a one-line description of
// when each one applies.
std::string action_catalog();

// Facts the plugin has computed for this turn but has not yet committed:
// the runway it would assign, the squawk it would hand out, the altitude
// it would clear to. Whichever action the model picks, only the parts of
// this that the action actually uses become binding.
struct Proposal {
  std::string runway;
  int squawk = 0;
  int initial_alt_ft = 0;
  bool initial_is_fl = false;
  int cruise_alt_ft = 0;
  bool cruise_is_fl = false;
  int descend_alt_ft = 0;
  bool descend_is_fl = false;
  std::string sid;
  std::string star;
  std::string approach;
  std::string approach_type;
  std::string approach_runway;
  std::string direct_fix;
  std::string destination;
  int runway_heading = -1;
  uint32_t handoff_khz = 0;
  std::string handoff_name;
};

// The handful of sim values the authority rules actually consult,
// captured with the rest of the brief so the check can run on a worker
// alongside the model call rather than having to reach back into the
// live datarefs from another thread.
struct AuthSnapshot {
  bool on_ground = true;
  float groundspeed_kts = 0.0f;
  float height_agl_ft = 0.0f;
};

struct Verdict {
  bool allowed = false;
  // When not allowed: the action to substitute instead, plus a sentence
  // for the model explaining what was wrong. An out-of-scope request gets
  // redirected rather than refused - that is what a real controller does.
  Action substitute = Action::Standby;
  std::string reason;
};

// Is `a` something this controller, at this point in the flight, is
// entitled to say? Deliberately narrow: it only rejects things that would
// be plainly wrong on the radio, and leaves the conversational judgement
// to the model.
Verdict authorise(Action a, const ControllerId &controller,
                  const AuthSnapshot &sim, const Assignment &assign);

// Apply the consequences of an action that was actually transmitted.
void commit(Action a, const Proposal &proposal, Assignment &assign);

// A correct, plain transmission for `a` in slot form, used when the model
// is unreachable, too slow, or could not produce a reply the guard would
// pass. It is flatter than what the model writes, but it is never wrong,
// so the radio keeps working with no network at all.
std::string fallback_speech(Action a, const Ledger &ledger);

// True when an action is an instruction the pilot must be able to act on,
// which is what makes addressing them by callsign mandatory.
bool requires_callsign(Action a);

} // namespace atc

#endif // ATC_ACTIONS_HPP

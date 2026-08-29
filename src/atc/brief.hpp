/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_BRIEF_HPP
#define ATC_BRIEF_HPP

#include <string>

#include "atc/actions.hpp"
#include "atc/facts.hpp"
#include "atc/session.hpp"
#include "sim/traffic_context.hpp"
#include "sim/xplane_context.hpp"

// Everything the controller knows at the moment the pilot lets go of the
// transmit button, assembled in one pass from the sim, the navigation
// database and the filed flight plan.
//
// This is the only place facts are established. The model that phrases
// the reply sees the brief and nothing else - it has no access to the
// datarefs, so it cannot form an opinion about a number.
namespace atc {

struct Brief {
  ControllerId controller;
  Ledger ledger;
  Proposal proposal;
  // Copied so the whole reply - model call, guard, authority - can run on
  // a worker without reaching back into main-thread state.
  AuthSnapshot sim;
  Assignment assign;

  // Prose description of the situation for the model to reason over:
  // phase of flight, position, weather, what has already been cleared,
  // who else is around. Facts that appear here also appear in the ledger,
  // so the model can see a value while still being required to use the
  // slot to say it.
  std::string situation;

  bool callsign_known = false;
  bool towered = false;
  // Result of checking the pilot's transmission against what the
  // controller was waiting to hear. Empty when nothing was outstanding.
  std::string readback_note;
  bool readback_correct = true;
};

// `transcript` is what the pilot just said; it is used for the readback
// check and to decide whether a callsign was stated. Pass an empty string
// when building a brief for an unprompted controller call.
Brief build(const xplane_context::XPlaneContext &ctx,
            const traffic_context::TrafficContext &traffic,
            const std::string &transcript);

} // namespace atc

#endif // ATC_BRIEF_HPP

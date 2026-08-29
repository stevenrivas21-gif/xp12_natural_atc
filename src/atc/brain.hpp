/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_BRAIN_HPP
#define ATC_BRAIN_HPP

#include <string>
#include <vector>

#include "atc/actions.hpp"
#include "atc/brief.hpp"
#include "atc/session.hpp"

// Turns a brief and a pilot transmission into a controller reply.
//
// Everything here runs on a dispatch worker and touches neither the
// X-Plane SDK nor any global sim state - it works from the copy of the
// brief it was handed. That is what makes the reply reproducible and the
// threading boring.
namespace atc::brain {

struct Reply {
  bool spoke = false;      // false means stay off the air
  Action action = Action::None;
  std::string speech;      // final text, facts substituted, ready for the voice
  std::string display;     // same transmission in compact notation, for the UI
  std::string controller;  // who transmitted it
  std::string understood;  // the model's one-line read of the request
  std::string heard_callsign; // callsign it believes the pilot stated
  bool used_fallback = false; // the model could not be used or could not comply
  std::string diagnostic;     // guard complaints and errors, for the panel
};

// The system prompt, exposed so the settings panel can show exactly what
// the controller was told.
std::string system_prompt(const Brief &brief);

// Blocking. Runs the model, validates the reply, retries once with the
// guard's complaint, and falls back to a plain deterministic transmission
// if that still does not pass or the network is unavailable.
Reply respond(const Brief &brief, const std::vector<Turn> &history,
              const std::string &transcript);

// A transmission the controller starts on its own - a handoff reminder, a
// traffic call, a go-around. `instruction` says what prompted it.
Reply initiate(const Brief &brief, const std::vector<Turn> &history,
               Action action, const std::string &instruction);

// Short free text sent to the transcriber as a recognition hint: the
// airport, the runway, the callsign, nearby fixes and the standard
// vocabulary. Improves the words that actually matter.
std::string transcription_bias(const Brief &brief);

} // namespace atc::brain

#endif // ATC_BRAIN_HPP

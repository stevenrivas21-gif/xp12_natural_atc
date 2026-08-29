/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_GUARD_HPP
#define ATC_GUARD_HPP

#include <string>

#include "atc/facts.hpp"

// The last thing between the language model and the pilot's headset.
//
// The model writes controller speech in slot form: plain English for the
// phrasing, {TOKEN} for every fact. The guard's job is to prove that a
// reply contains no fact the model made up. It does that structurally
// rather than by comparison: outside a slot, the model is not permitted
// to write a digit, a spelled number, a phonetic-alphabet word, or an
// upper-case identifier — the four ways a number, a runway, a callsign,
// a frequency or a fix name could possibly be expressed.
//
// So there is no need to check whether a number is *right*. The model
// cannot state one at all. Everything numeric the pilot hears was
// substituted in from the ledger, and every ledger entry was computed
// from sim state.
namespace atc::guard {

struct Result {
  bool ok = false;
  // Empty when ok. Otherwise a sentence written for the model, naming
  // exactly what it did wrong, which is fed back verbatim as the single
  // corrective retry.
  std::string complaint;
};

// Validates a candidate reply against the ledger it must draw facts from.
// `require_callsign` is set when the controller knows who it is talking
// to and the reply is an instruction — addressing the wrong aircraft, or
// nobody, is the one identity error that is not numeric.
Result check(const std::string &candidate, const Ledger &ledger,
             bool require_callsign);

// True when `word` is one the model may not write outside a slot. Split
// out so the prompt builder can describe the rule using the same list
// the guard enforces.
bool is_forbidden_word(const std::string &lowercased_word);

// Strips slots and punctuation and returns the leftover prose. Used by
// check() and exposed for the diagnostics panel.
std::string prose_outside_slots(const std::string &candidate);

} // namespace atc::guard

#endif // ATC_GUARD_HPP

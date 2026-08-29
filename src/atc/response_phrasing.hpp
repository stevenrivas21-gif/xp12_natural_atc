/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef ATC_RESPONSE_PHRASING_HPP
#define ATC_RESPONSE_PHRASING_HPP

// M1 prototype of the LLM-phrasing redesign (see CLAUDE.md's Response
// Phrasing section). Scope: INITIAL_CALL_GROUND / INITIAL_CALL_TOWER /
// INITIAL_CALL_INBOUND only -- see is_phrasing_candidate().
//
// Hard invariant this whole module exists to enforce: the LLM never
// invents, drops, or alters a fact. atc_state_machine::process() (and
// pattern_flow's overlay) already computed the correct, deterministic
// response text from real sim state -- ClearanceFacts::deterministic_text.
// This module's only job is to ask a bigger cloud model to say the same
// facts in more natural language, then verify -- never just trust the
// prompt -- that it actually did. Any doubt at all falls back to
// deterministic_text, spoken exactly as it is today.

#include "atc/atc_templates.hpp"

#include <functional>
#include <string>

namespace response_phrasing {

// True iff `intent_key` (ClearanceFacts::intent_key) is currently
// allowlisted for natural-language phrasing. Deliberately an allowlist,
// not a denylist -- a new intent is deterministic-only by default until
// someone extends this list in a later milestone. Emergency/urgent
// intents (e.g. GO_AROUND) must never be added here.
bool is_phrasing_candidate(const std::string &intent_key);

struct ValidationResult {
  bool ok = false;
  // Populated when ok == false: names exactly what went wrong, fed back
  // into the one-shot corrective retry's prompt. Empty when ok == true.
  std::string feedback;
};

// Checks a candidate phrased response against the facts it was supposed
// to wrap in language. This is the actual guardrail -- never trust the
// prompt alone. Two independent checks, either of which fails the
// response:
//   1. Every numeric fact token found in deterministic_text (runway,
//      altitude, frequency, squawk -- digits with an optional single
//      trailing L/R/C or decimal point) must appear, as an identical
//      multiset, in candidate_text. Catches BOTH a dropped fact and an
//      invented one in a single comparison.
//   2. If facts.vars contains a non-empty "callsign", it must appear
//      verbatim (exact substring) in candidate_text -- the one
//      identity-critical field that is never numeric and so isn't
//      covered by check 1.
// Also rejects an empty candidate_text or one wildly longer than the
// reference (rambling guard).
ValidationResult validate(const atc_templates::ClearanceFacts &facts,
                          const std::string &candidate_text);

// Builds the system prompt for the phrasing LM. `feedback`, when
// non-empty, is validate()'s ValidationResult::feedback from a rejected
// first attempt -- turns this into a corrective retry prompt naming
// exactly what to fix.
std::string build_prompt(const atc_templates::ClearanceFacts &facts,
                         const std::string &feedback = {});

// Orchestrates the full phrase-or-fall-back decision for one response.
// `fallback_text` is what `done` is called with on every "don't/can't
// phrase this" path -- the caller's own already-correct response text
// (engine::Output::response_text). It is passed explicitly rather than
// read from facts.deterministic_text because facts is legitimately
// empty (see ClearanceFacts::empty()) on the most common "don't phrase
// this" path of all -- a precondition-guard rejection -- where
// response_text is still a real, non-empty message that must reach the
// pilot unchanged.
//
// `done` fires exactly once, always, eventually (never synchronously
// re-entrant with the caller's own stack frame when a network call is
// attempted -- see backends::phrasing::generate_async):
//   - phrasing disabled, facts.empty(), or intent_key not on the
//     allowlist -> done(fallback_text) immediately, no network call.
//   - otherwise: one attempt, validated; on failure, one corrective
//     retry; on any remaining failure or backend error, falls back to
//     fallback_text. The pilot never hears a phrasing failure -- at
//     worst, that one line sounds like today's ATC instead of
//     today's-plus-natural-language.
void maybe_phrase_async(const atc_templates::ClearanceFacts &facts,
                        std::string fallback_text,
                        std::function<void(std::string final_text)> done);

} // namespace response_phrasing

#endif // ATC_RESPONSE_PHRASING_HPP

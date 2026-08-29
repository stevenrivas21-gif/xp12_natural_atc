/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef ATC_TEMPLATES_HPP
#define ATC_TEMPLATES_HPP

#include <map>
#include <string>
#include <vector>

namespace atc_templates {

struct TemplateEntry {
  std::string response_template;
  std::string next_state;
  bool requires_readback = false;
};

// M0 groundwork for the LLM-phrasing redesign (see CLAUDE.md's Response
// Phrasing section). Captures the exact deterministic inputs and output of
// one template-driven response, alongside the text itself, so a future
// phrasing stage (M1+) can validate its own output against the facts that
// actually went into the response -- never against a re-derivation of them,
// and never against the phrased text alone.
//
// Populated ONLY at the successful template-lookup call sites (the main
// atc_state_machine::process() render, and pattern_flow's landing-sequence
// overlay) -- never by the precondition-guard / rejection / correction
// paths that return early with a hand-built resp.text. An empty
// ClearanceFacts (see empty()) is therefore itself a meaningful signal:
// "this response is a correction/rejection, not a candidate for phrasing."
// Nothing reads this struct yet as of M0 -- it is inert groundwork.
struct ClearanceFacts {
  // The exact intent key looked up (e.g. "INITIAL_CALL_GROUND").
  std::string intent_key;
  // The exact state key atc_templates::lookup() was called with (e.g.
  // "TOWER_CONTACT", "Pattern/LANDING_CLEARED", "IFR/TOWER_CONTACT").
  std::string state_key;
  // The exact vars map passed to fill() -- canonical, digit-form values
  // (e.g. vars["runway"] == "22L", vars["altitude_ft"] == "3500"). This is
  // the ground truth a future phrasing validator checks its own output
  // against; it must never be re-derived from rendered prose.
  std::map<std::string, std::string> vars;
  // fill(tmpl.response_template, vars) at the moment of capture -- the
  // guaranteed-correct fallback text when phrasing is disabled,
  // unavailable, or fails validation.
  std::string deterministic_text;
  // Mirrors TemplateEntry::requires_readback at the moment of lookup.
  bool requires_readback = false;

  bool empty() const {
    return intent_key.empty() && deterministic_text.empty();
  }
};

void init();
void stop();
void reload();

// Lookup template for state+intent, falls back to _INVALID for that state.
// When tower_only is true, tries `<intent>_TOWER_ONLY` first so airports
// without a Ground controller can opt into bundled Tower phraseology.
TemplateEntry lookup(bool is_towered, const std::string &state,
                     const std::string &intent_key, bool tower_only = false);

// Return valid intent keys for a given state (excluding _INVALID)
std::vector<std::string> valid_intents(bool is_towered,
                                       const std::string &state);

// Replace {key} placeholders in template string with values from vars
std::string fill(const std::string &tmpl,
                 const std::map<std::string, std::string> &vars);

// Get a prompt template by key (e.g. "whisper_prompt", "gpt_classify_prompt")
std::string get_prompt(const std::string &key);

// Resolve a controller-level fallback line keyed by name (e.g. "say_again",
// "garbled_say_again", "say_again_use_standard_phraseology") from the
// per-profile "fallbacks" block. Returns default_value when the profile
// does not define the key, so a profile JSON without a "fallbacks" block
// stays on the legacy English wording.
std::string lookup_fallback(const std::string &key,
                            const std::string &default_value);

} // namespace atc_templates

#endif // ATC_TEMPLATES_HPP

/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "atc/response_phrasing.hpp"

#include "backends/manager.hpp"
#include "core/logging.hpp"
#include "persistence/settings.hpp"

#include <algorithm>
#include <cctype>
#include <memory>
#include <regex>
#include <set>

namespace response_phrasing {

namespace {

// M1 scope. Extend as later milestones bring more intents onto the
// phrasing path -- see CLAUDE.md's Response Phrasing section for the
// milestone plan. Never add an emergency/urgent intent here.
const std::set<std::string> &allowlist() {
  static const std::set<std::string> kAllowlist = {
      "INITIAL_CALL_GROUND",
      "INITIAL_CALL_TOWER",
      "INITIAL_CALL_INBOUND",
  };
  return kAllowlist;
}

std::string trim_copy(const std::string &in) {
  size_t b = 0, e = in.size();
  while (b < e && std::isspace(static_cast<unsigned char>(in[b])))
    ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(in[e - 1])))
    --e;
  std::string out = in.substr(b, e - b);
  // Strip one surrounding pair of quotes -- the model sometimes adds
  // them despite being told not to.
  if (out.size() >= 2 && out.front() == '"' && out.back() == '"')
    out = out.substr(1, out.size() - 2);
  return out;
}

// Extracts every numeric fact token (runway, altitude, frequency,
// squawk -- digits with an optional single trailing letter suffix or
// internal decimal point) as a sorted vector, so two texts can be
// compared as sets regardless of the order facts are mentioned in.
std::vector<std::string> extract_numeric_tokens(const std::string &text) {
  static const std::regex kRe(R"(\d+(?:\.\d+)?[A-Za-z]?)");
  std::vector<std::string> out;
  for (auto it = std::sregex_iterator(text.begin(), text.end(), kRe);
       it != std::sregex_iterator(); ++it) {
    std::string tok = it->str();
    if (!tok.empty() && std::isalpha(static_cast<unsigned char>(tok.back())))
      tok.back() = static_cast<char>(
          std::toupper(static_cast<unsigned char>(tok.back())));
    out.push_back(std::move(tok));
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string join_tokens(const std::vector<std::string> &tokens) {
  if (tokens.empty())
    return "(none)";
  std::string out;
  for (const auto &t : tokens) {
    if (!out.empty())
      out += ", ";
    out += t;
  }
  return out;
}

} // namespace

bool is_phrasing_candidate(const std::string &intent_key) {
  return allowlist().count(intent_key) > 0;
}

ValidationResult validate(const atc_templates::ClearanceFacts &facts,
                          const std::string &candidate_text) {
  ValidationResult r;

  if (candidate_text.empty()) {
    r.feedback = "your reply was empty. Provide the full rephrased radio "
                "transmission.";
    return r;
  }

  std::vector<std::string> problems;

  // Rambling guard.
  const size_t max_len = std::max(facts.deterministic_text.size() * 3,
                                  facts.deterministic_text.size() + 60);
  if (candidate_text.size() > max_len) {
    problems.push_back(
        "your reply was far longer than a real radio transmission should "
        "be -- keep it to one or two short sentences.");
  }

  // Callsign: the one identity-critical field that isn't numeric, so it
  // isn't covered by the token-set check below. Verbatim substring only.
  auto cs_it = facts.vars.find("callsign");
  if (cs_it != facts.vars.end() && !cs_it->second.empty() &&
      candidate_text.find(cs_it->second) == std::string::npos) {
    problems.push_back(
        "you must address the pilot by their exact callsign, word for "
        "word: \"" +
        cs_it->second + "\".");
  }

  // Numeric fact tokens: runway, altitude, frequency, squawk. Comparing
  // as an exact multiset catches a dropped fact and an invented one in
  // one check -- neither missing a required number nor adding one that
  // wasn't in the reference is acceptable.
  auto expected = extract_numeric_tokens(facts.deterministic_text);
  auto got = extract_numeric_tokens(candidate_text);
  if (expected != got) {
    problems.push_back(
        "the numbers, runway, frequency, or squawk code in your reply did "
        "not exactly match the reference -- expected [" +
        join_tokens(expected) + "] but your reply contained [" +
        join_tokens(got) +
        "]. Repeat every number, letter designator, frequency, and squawk "
        "code exactly as given, no more and no fewer.");
  }

  if (!problems.empty()) {
    std::string fb;
    for (const auto &p : problems) {
      if (!fb.empty())
        fb += " ";
      fb += p;
    }
    r.feedback = fb;
    return r;
  }

  r.ok = true;
  return r;
}

std::string build_prompt(const atc_templates::ClearanceFacts &facts,
                         const std::string &feedback) {
  std::string p =
      "You are voicing a real air traffic controller on VHF radio, "
      "replying to a pilot's initial radio call. Real controllers vary "
      "their phrasing naturally from call to call and are professional "
      "but can sound warm, brief, or clipped depending on workload -- "
      "never like a robot reading a script, and never a comedian "
      "either.\n\n"
      "You are given the CORRECT response below. It already contains "
      "every fact this pilot needs -- callsign, runway, frequency, "
      "altimeter, ATIS information, and so on. Your only job is to "
      "rephrase it in natural spoken radio language while keeping every "
      "fact byte-for-byte identical:\n"
      "- Address the pilot using their exact callsign, unchanged, in the "
      "same words.\n"
      "- Keep every number, letter designator (e.g. runway 22L), "
      "frequency, and squawk code EXACTLY as written -- do not reformat, "
      "translate, round, or restate them differently.\n"
      "- Do not invent, add, or guess any fact that is not already in "
      "the reference text below.\n"
      "- Keep it to one or two short sentences -- roughly the same "
      "length as the reference, not a monologue.\n"
      "- Standard ICAO/FAA phraseology and professionalism always come "
      "before personality.\n\n"
      "Reference response (contains all correct facts): \"" +
      facts.deterministic_text +
      "\"\n\n"
      "Reply with ONLY the rephrased radio transmission text. No quotes, "
      "no explanation, no markdown.";
  if (!feedback.empty()) {
    p += "\n\nYour previous attempt was rejected: " + feedback +
        " Try again, correcting only that issue.";
  }
  return p;
}

namespace {

struct Attempt {
  atc_templates::ClearanceFacts facts;
  std::string fallback_text;
  std::function<void(std::string)> done;
  int retries_left = 1;
};

void run_attempt(std::shared_ptr<Attempt> state, std::string feedback) {
  std::string prompt = build_prompt(state->facts, feedback);
  backends::phrasing::generate_async(
      prompt, "Generate the natural-language version now.",
      [state](std::string text, bool success) {
        if (success) {
          std::string trimmed = trim_copy(text);
          ValidationResult v = validate(state->facts, trimmed);
          if (v.ok) {
            state->done(std::move(trimmed));
            return;
          }
          if (state->retries_left > 0) {
            --state->retries_left;
            logging::info("[phrasing] validation failed, retrying once: %s",
                          v.feedback.c_str());
            run_attempt(state, v.feedback);
            return;
          }
          logging::info(
              "[phrasing] validation failed twice (%s); falling back to "
              "deterministic text",
              v.feedback.c_str());
        } else {
          logging::info("[phrasing] backend call failed; falling back to "
                        "deterministic text");
        }
        state->done(state->fallback_text);
      });
}

} // namespace

void maybe_phrase_async(const atc_templates::ClearanceFacts &facts,
                        std::string fallback_text,
                        std::function<void(std::string)> done) {
  if (!done)
    return;
  if (facts.empty() || !settings::phrasing_enabled() ||
      !is_phrasing_candidate(facts.intent_key)) {
    done(std::move(fallback_text));
    return;
  }
  auto state = std::make_shared<Attempt>(Attempt{facts, std::move(fallback_text),
                                                 std::move(done),
                                                 /*retries_left=*/1});
  run_attempt(state, "");
}

} // namespace response_phrasing

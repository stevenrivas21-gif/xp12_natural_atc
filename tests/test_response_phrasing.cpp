/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

// M1 unit tests for response_phrasing's pure, deterministic logic --
// is_phrasing_candidate(), validate(), and build_prompt(). These are the
// actual guardrail against a hallucinated or dropped fact, so they are
// tested here against hand-constructed candidate strings, never against
// live Mistral output (that would make CI flaky and cost money -- see
// CLAUDE.md's Response Phrasing section).
//
// NOT covered here: maybe_phrase_async()'s retry/fallback orchestration
// against a real registered backend. That would need a mock
// ILanguageModel driven through backends::manager's real worker-thread +
// drain_callback_queue() plumbing -- a test infrastructure pattern this
// suite doesn't have a precedent for yet. The orchestration itself is a
// thin, mechanical composition of validate()/build_prompt() (tested here)
// and backends::phrasing::generate_async() (which mirrors the existing,
// already-exercised lm::respond_async() dispatch pattern in manager.cpp
// almost line for line) -- real end-to-end confidence comes from the M1
// flight test this milestone exists for.

#include "atc/response_phrasing.hpp"

#include <catch2/catch_amalgamated.hpp>

using atc_templates::ClearanceFacts;
using response_phrasing::is_phrasing_candidate;
using response_phrasing::validate;

namespace {

ClearanceFacts initial_call_ground_facts() {
  ClearanceFacts f;
  f.intent_key = "INITIAL_CALL_GROUND";
  f.state_key = "IDLE";
  f.vars = {
      {"callsign", "Hotel Bravo Alpha Kilo Alpha"},
      {"airport", "Grenchen"},
      {"atis_letter", "Alpha"},
      {"runway", "22L"},
      {"altimeter", "29.92"},
  };
  f.deterministic_text =
      "Hotel Bravo Alpha Kilo Alpha, Grenchen Ground, information Alpha "
      "current, runway 22L, altimeter 29.92.";
  f.requires_readback = false;
  return f;
}

} // namespace

// ── is_phrasing_candidate ───────────────────────────────────────────────

TEST_CASE("response_phrasing: M1 allowlist covers exactly the three "
          "check-in intents",
          "[response_phrasing]") {
  REQUIRE(is_phrasing_candidate("INITIAL_CALL_GROUND"));
  REQUIRE(is_phrasing_candidate("INITIAL_CALL_TOWER"));
  REQUIRE(is_phrasing_candidate("INITIAL_CALL_INBOUND"));

  REQUIRE_FALSE(is_phrasing_candidate("GO_AROUND"));
  REQUIRE_FALSE(is_phrasing_candidate("READBACK"));
  REQUIRE_FALSE(is_phrasing_candidate("INITIAL_CALL_APPROACH"));
  REQUIRE_FALSE(is_phrasing_candidate(""));
}

// ── validate() ───────────────────────────────────────────────────────────

TEST_CASE("response_phrasing::validate: identical text always passes",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, f.deterministic_text);
  REQUIRE(v.ok);
  REQUIRE(v.feedback.empty());
}

TEST_CASE("response_phrasing::validate: a natural rephrase preserving every "
          "fact passes",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "Morning, Hotel Bravo Alpha Kilo Alpha -- this is "
                       "Grenchen Ground. Information Alpha is current, "
                       "you'll have runway 22L, altimeter 29.92.");
  INFO("feedback = " << v.feedback);
  REQUIRE(v.ok);
}

TEST_CASE("response_phrasing::validate: reordering the facts still passes",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "Hotel Bravo Alpha Kilo Alpha, Grenchen Ground, "
                       "altimeter 29.92, runway 22L, information Alpha "
                       "current.");
  REQUIRE(v.ok);
}

TEST_CASE("response_phrasing::validate: dropping the callsign is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "Grenchen Ground, information Alpha current, runway "
                       "22L, altimeter 29.92.");
  REQUIRE_FALSE(v.ok);
  REQUIRE(v.feedback.find("callsign") != std::string::npos);
}

TEST_CASE("response_phrasing::validate: paraphrasing the callsign instead "
          "of quoting it verbatim is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  // A real safety-relevant failure mode: the model "helpfully" shortens
  // or reformats the callsign instead of repeating it exactly.
  auto v = validate(f, "HBAKA, Grenchen Ground, information Alpha current, "
                       "runway 22L, altimeter 29.92.");
  REQUIRE_FALSE(v.ok);
  REQUIRE(v.feedback.find("callsign") != std::string::npos);
}

TEST_CASE("response_phrasing::validate: dropping the runway is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "Hotel Bravo Alpha Kilo Alpha, Grenchen Ground, "
                       "information Alpha current, altimeter 29.92.");
  REQUIRE_FALSE(v.ok);
  REQUIRE(v.feedback.find("22L") != std::string::npos);
}

TEST_CASE("response_phrasing::validate: altering a fact (wrong runway) is "
          "rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "Hotel Bravo Alpha Kilo Alpha, Grenchen Ground, "
                       "information Alpha current, runway 22R, altimeter "
                       "29.92.");
  REQUIRE_FALSE(v.ok);
}

TEST_CASE("response_phrasing::validate: inventing an extra fact not in the "
          "reference is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  // The model confabulates a squawk code that was never provided.
  auto v = validate(f, "Hotel Bravo Alpha Kilo Alpha, Grenchen Ground, "
                       "information Alpha current, runway 22L, altimeter "
                       "29.92, squawk 4321.");
  REQUIRE_FALSE(v.ok);
  REQUIRE(v.feedback.find("4321") != std::string::npos);
}

TEST_CASE("response_phrasing::validate: an empty reply is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto v = validate(f, "");
  REQUIRE_FALSE(v.ok);
}

TEST_CASE("response_phrasing::validate: a rambling reply far longer than "
          "the reference is rejected",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  std::string rambling = f.deterministic_text;
  for (int i = 0; i < 10; ++i)
    rambling += " Have a wonderful day and a safe flight, we hope you enjoy "
               "the scenery on your way out, the weather looks lovely!";
  auto v = validate(f, rambling);
  REQUIRE_FALSE(v.ok);
}

// ── build_prompt() ───────────────────────────────────────────────────────

TEST_CASE("response_phrasing::build_prompt: embeds the reference text "
          "verbatim and carries no feedback by default",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto prompt = response_phrasing::build_prompt(f);
  REQUIRE(prompt.find(f.deterministic_text) != std::string::npos);
  REQUIRE(prompt.find("previous attempt") == std::string::npos);
}

TEST_CASE("response_phrasing::build_prompt: a non-empty feedback becomes a "
          "corrective retry instruction",
          "[response_phrasing]") {
  auto f = initial_call_ground_facts();
  auto prompt = response_phrasing::build_prompt(f, "you dropped the runway.");
  REQUIRE(prompt.find(f.deterministic_text) != std::string::npos);
  REQUIRE(prompt.find("previous attempt") != std::string::npos);
  REQUIRE(prompt.find("you dropped the runway.") != std::string::npos);
}

/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/guard.hpp"

#include "atc/spoken.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace atc::guard {
namespace {

// A controller transmission is short. Anything past this is the model
// narrating rather than talking on a radio, and it is also where the
// risk of it inventing detail concentrates.
constexpr size_t kMaxWords = 60;

const std::unordered_set<std::string> &forbidden_words() {
  static const std::unordered_set<std::string> s = {
      // Digits and the aviation variants of them.
      "zero", "oh", "one", "two", "three", "tree", "four", "fower", "five",
      "fife", "six", "seven", "eight", "nine", "niner",
      // Grouped numbers.
      "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
      "seventeen", "eighteen", "nineteen", "twenty", "thirty", "forty",
      "fourty", "fifty", "sixty", "seventy", "eighty", "ninety", "hundred",
      "thousand", "million",
      // Ordinals a sequencing call could smuggle a number through.
      "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
      "eighth", "ninth", "tenth",
      // Decimal points, which is how a frequency would be spoken.
      "decimal", "point",
      // The phonetic alphabet. Every legitimate use of these words is a
      // callsign, a runway side, a taxiway, an ATIS letter or a fix, and
      // all of those come out of the ledger.
      "alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf",
      "hotel", "india", "juliett", "juliet", "kilo", "lima", "mike",
      "november", "oscar", "papa", "quebec", "romeo", "sierra", "tango",
      "uniform", "victor", "whiskey", "xray", "yankee", "zulu"};
  return s;
}

// Short phrases where a number word is idiom rather than information.
// Removed before the scan so the model can still sound human.
const std::vector<std::string> &allowed_idioms() {
  static const std::vector<std::string> v = {
      "one moment", "just one moment", "stand by one", "wait one",
      "no one", "one at a time", "one of", "second to none"};
  return v;
}

std::string strip_slots(const std::string &text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '{') {
      const size_t close = text.find('}', i + 1);
      if (close != std::string::npos) {
        out += ' ';
        i = close;
        continue;
      }
    }
    out += text[i];
  }
  return out;
}

bool looks_like_identifier(const std::string &word) {
  // "SUKID", "ODIK2A", "KJFK" — an upper-case run is how a fix, a
  // procedure or an ICAO code would be written. Names of places and
  // facilities reach the pilot through slots, so nothing legitimate in
  // the prose is upper case beyond a single leading capital.
  if (word.size() < 3)
    return false;
  int uppers = 0;
  for (char c : word) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (std::isupper(u))
      ++uppers;
    else if (std::islower(u))
      return false;
  }
  return uppers >= 3;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

std::string strip_edges(std::string w) {
  while (!w.empty() && !std::isalnum(static_cast<unsigned char>(w.front())))
    w.erase(w.begin());
  while (!w.empty() && !std::isalnum(static_cast<unsigned char>(w.back())))
    w.pop_back();
  return w;
}

} // namespace

bool is_forbidden_word(const std::string &lowercased_word) {
  return forbidden_words().count(lowercased_word) > 0;
}

std::string prose_outside_slots(const std::string &candidate) {
  std::string prose = strip_slots(candidate);
  // Remove idioms case-insensitively before the word scan.
  std::string haystack = lower(prose);
  for (const std::string &idiom : allowed_idioms()) {
    size_t pos;
    while ((pos = haystack.find(idiom)) != std::string::npos) {
      prose.replace(pos, idiom.size(), std::string(idiom.size(), ' '));
      haystack.replace(pos, idiom.size(), std::string(idiom.size(), ' '));
    }
  }
  return prose;
}

Result check(const std::string &candidate, const Ledger &ledger,
             bool require_callsign) {
  Result r;

  if (candidate.empty()) {
    r.complaint = "Your reply was empty. Write the controller's transmission.";
    return r;
  }

  // 1. Length. A controller is terse.
  {
    std::istringstream ss(candidate);
    std::string tok;
    size_t words = 0;
    while (ss >> tok)
      ++words;
    if (words > kMaxWords) {
      r.complaint = "That was far too long for a radio transmission. Say it "
                    "in one or two short sentences.";
      return r;
    }
  }

  // 2. Every slot used must exist. A slot we do not have means the model
  //    wants to state a fact the plugin has not established.
  for (const std::string &token : tokens_in(candidate)) {
    if (!ledger.has(token)) {
      r.complaint = "You used {" + token +
                    "}, which is not one of the available facts. Use only "
                    "the exact slot names listed under AVAILABLE FACTS, and "
                    "say nothing that needs a fact you were not given.";
      return r;
    }
  }

  // 3. Nothing numeric or identifying outside a slot.
  const std::string prose = prose_outside_slots(candidate);
  for (char c : prose) {
    if (std::isdigit(static_cast<unsigned char>(c))) {
      r.complaint = "You wrote a digit. Never write numbers yourself - every "
                    "number, runway, frequency, altitude, squawk and callsign "
                    "must come from a {SLOT}.";
      return r;
    }
  }
  {
    std::istringstream ss(prose);
    std::string raw;
    while (ss >> raw) {
      const std::string word = strip_edges(raw);
      if (word.empty())
        continue;
      if (looks_like_identifier(word)) {
        r.complaint = "You wrote '" + word +
                      "' yourself. Waypoints, procedures and airport codes "
                      "must come from a {SLOT}, never spelled out by you.";
        return r;
      }
      const std::string lw = lower(word);
      if (is_forbidden_word(lw)) {
        r.complaint = "You wrote the word '" + word +
                      "'. Numbers and phonetic-alphabet words are only ever "
                      "allowed inside a {SLOT}. Rewrite using the slots.";
        return r;
      }
    }
  }

  // 4. Identity. When we know who we are talking to, an instruction has
  //    to be addressed.
  if (require_callsign && ledger.has("CALLSIGN") &&
      candidate.find("{CALLSIGN}") == std::string::npos) {
    r.complaint = "You did not address the aircraft. Include {CALLSIGN} in "
                  "the transmission.";
    return r;
  }

  r.ok = true;
  return r;
}

} // namespace atc::guard

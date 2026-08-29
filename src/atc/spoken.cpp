/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/spoken.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>
#include <unordered_map>

namespace spoken {
namespace {

const char *const kDigitWords[10] = {"zero", "one", "two",   "three", "four",
                                     "five", "six", "seven", "eight", "niner"};

const std::array<const char *, 26> kPhonetic = {
    "alpha",   "bravo",    "charlie", "delta", "echo",     "foxtrot", "golf",
    "hotel",   "india",    "juliett", "kilo",  "lima",     "mike",    "november",
    "oscar",   "papa",     "quebec",  "romeo", "sierra",   "tango",   "uniform",
    "victor",  "whiskey",  "xray",    "yankee", "zulu"};

void append(std::string &out, const std::string &word) {
  if (!out.empty())
    out += ' ';
  out += word;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// Word forms we accept on the way in. Deliberately generous: the
// transcriber and the pilot both produce variants.
const std::unordered_map<std::string, int> &inbound_units() {
  static const std::unordered_map<std::string, int> m = {
      {"zero", 0},   {"oh", 0},     {"o", 0},     {"one", 1},   {"won", 1},
      {"two", 2},    {"to", 2},     {"too", 2},   {"three", 3}, {"tree", 3},
      {"four", 4},   {"for", 4},    {"fower", 4}, {"five", 5},  {"fife", 5},
      {"six", 6},    {"seven", 7},  {"eight", 8}, {"ate", 8},   {"nine", 9},
      {"niner", 9},  {"ten", 10},   {"eleven", 11}, {"twelve", 12},
      {"thirteen", 13}, {"fourteen", 14}, {"fifteen", 15}, {"sixteen", 16},
      {"seventeen", 17}, {"eighteen", 18}, {"nineteen", 19}};
  return m;
}

const std::unordered_map<std::string, int> &inbound_tens() {
  static const std::unordered_map<std::string, int> m = {
      {"twenty", 20}, {"thirty", 30},  {"forty", 40},  {"fourty", 40},
      {"fifty", 50},  {"sixty", 60},   {"seventy", 70}, {"eighty", 80},
      {"ninety", 90}};
  return m;
}

bool is_pronounceable(const std::string &s) {
  // ICAO five-letter fixes are constructed to be pronounceable, which in
  // practice means they contain a vowel and are at least four letters.
  // Anything shorter, or vowel-free, gets spelled out instead.
  if (s.size() < 4)
    return false;
  for (char c : s) {
    const char l = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (l == 'a' || l == 'e' || l == 'i' || l == 'o' || l == 'u' || l == 'y')
      return true;
  }
  return false;
}

} // namespace

std::string digits(int value, int min_digits) {
  const bool negative = value < 0;
  long long v = negative ? -static_cast<long long>(value) : value;
  std::string raw = std::to_string(v);
  while (static_cast<int>(raw.size()) < min_digits)
    raw.insert(raw.begin(), '0');
  std::string out;
  if (negative)
    out = "minus";
  for (char c : raw)
    append(out, kDigitWords[c - '0']);
  return out;
}

std::string alphanumeric(const std::string &s) {
  std::string out;
  for (char c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (std::isdigit(u)) {
      append(out, kDigitWords[c - '0']);
    } else if (std::isalpha(u)) {
      const int idx = std::tolower(u) - 'a';
      append(out, kPhonetic[static_cast<size_t>(idx)]);
    }
  }
  return out;
}

std::string cardinal(int value) {
  if (value < 0)
    return "minus " + cardinal(-value);
  if (value >= 100000)
    return digits(value);
  if (value == 0)
    return "zero";

  std::string out;
  const int thousands = value / 1000;
  int rest = value % 1000;
  if (thousands > 0) {
    // Controllers say the thousands digit-by-digit above nine:
    // "one two thousand", not "twelve thousand".
    if (thousands < 10)
      append(out, kDigitWords[thousands]);
    else
      append(out, digits(thousands));
    append(out, "thousand");
  }
  const int hundreds = rest / 100;
  rest %= 100;
  if (hundreds > 0) {
    append(out, kDigitWords[hundreds]);
    append(out, "hundred");
  }
  if (rest > 0) {
    static const char *const kTeens[10] = {
        "ten",     "eleven",   "twelve",    "thirteen", "fourteen",
        "fifteen", "sixteen",  "seventeen", "eighteen", "nineteen"};
    static const char *const kTens[10] = {
        "",      "",      "twenty",  "thirty", "forty",
        "fifty", "sixty", "seventy", "eighty", "ninety"};
    if (rest < 10) {
      append(out, kDigitWords[rest]);
    } else if (rest < 20) {
      append(out, kTeens[rest - 10]);
    } else {
      std::string t = kTens[rest / 10];
      if (rest % 10 != 0)
        t += std::string("-") + kDigitWords[rest % 10];
      append(out, t);
    }
  }
  return out;
}

std::string runway(const std::string &designator) {
  std::string out;
  for (char c : designator) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (std::isdigit(u)) {
      append(out, kDigitWords[c - '0']);
      continue;
    }
    switch (std::toupper(u)) {
    case 'L':
      append(out, "left");
      break;
    case 'R':
      append(out, "right");
      break;
    case 'C':
      append(out, "center");
      break;
    default:
      break;
    }
  }
  return out;
}

std::string frequency_khz(uint32_t khz) {
  if (khz == 0)
    return {};
  const uint32_t whole = khz / 1000;
  uint32_t frac = khz % 1000;
  std::string out = digits(static_cast<int>(whole));
  append(out, "decimal");
  // 118.100 is said "one one eight decimal one"; 118.025 keeps all three
  // digits because dropping them would change the frequency.
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%03u", frac);
  std::string f(buf);
  while (f.size() > 1 && f.back() == '0')
    f.pop_back();
  for (char c : f)
    append(out, kDigitWords[c - '0']);
  return out;
}

std::string frequency_mhz(float mhz) {
  if (mhz <= 0.0f)
    return {};
  return frequency_khz(static_cast<uint32_t>(std::lround(mhz * 1000.0f)));
}

std::string altitude(int feet, bool as_flight_level) {
  if (as_flight_level) {
    const int fl = feet >= 1000 ? feet / 100 : feet;
    return "flight level " + digits(fl);
  }
  return cardinal(feet) + " feet";
}

std::string heading(int degrees) {
  int d = degrees % 360;
  if (d < 0)
    d += 360;
  return digits(d, 3);
}

std::string squawk(int code) { return digits(code, 4); }

std::string wind(int direction_deg, int speed_kt, int gust_kt) {
  if (speed_kt <= 2)
    return "calm";
  std::string out = digits(direction_deg, 3) + " degrees, " + digits(speed_kt);
  if (gust_kt > speed_kt)
    out += ", gusting " + digits(gust_kt);
  out += " knots";
  return out;
}

std::string qnh_hpa(int hpa) { return digits(hpa) + " hectopascals"; }

std::string altimeter_inhg(float inhg) {
  const int hundredths = static_cast<int>(std::lround(inhg * 100.0f));
  return digits(hundredths, 4);
}

std::string identifier(const std::string &ident) {
  if (ident.empty())
    return {};
  if (!is_pronounceable(ident))
    return alphanumeric(ident);
  // Title-case so the TTS reads it as a word instead of an acronym.
  std::string out = lower(ident);
  out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

std::string procedure(const std::string &designator) {
  // "ODIK2A" splits into a name, a revision digit and a runway letter.
  std::string name;
  std::string tail;
  size_t i = 0;
  while (i < designator.size() &&
         !std::isdigit(static_cast<unsigned char>(designator[i]))) {
    name += designator[i];
    ++i;
  }
  tail = designator.substr(i);
  std::string out = identifier(name);
  const std::string spoken_tail = alphanumeric(tail);
  if (!spoken_tail.empty())
    append(out, spoken_tail);
  return out;
}

std::string zulu_time(int hour, int minute) {
  return digits(hour, 2) + " " + digits(minute, 2);
}

std::string miles(int nm) {
  return cardinal(nm) + (nm == 1 ? " mile" : " miles");
}

std::string compass_point(double bearing_deg) {
  static const char *const kNames[8] = {"north",     "north-east", "east",
                                        "south-east", "south",     "south-west",
                                        "west",       "north-west"};
  double b = std::fmod(bearing_deg, 360.0);
  if (b < 0)
    b += 360.0;
  const int idx = static_cast<int>(std::lround(b / 45.0)) % 8;
  return kNames[idx];
}

// ── Words to number ─────────────────────────────────────────────

namespace {

// A run of number words collapses into one value. The tricky part is
// that pilots mix two encodings freely — "three thousand" (grouped) and
// "three zero zero zero" (digit string) mean the same altitude — so we
// build both interpretations from the same run and prefer whichever one
// the run actually looks like.
struct Run {
  std::vector<int> units;     // digit-by-digit reading
  long long grouped = 0;      // grouped reading accumulator
  long long group_part = 0;   // pending part of the grouped reading
  bool saw_multiplier = false;
  bool saw_flight_level = false;
  bool empty() const { return units.empty() && grouped == 0 && group_part == 0; }
};

int finish_run(Run &run) {
  long long value;
  if (run.saw_multiplier) {
    value = run.grouped + run.group_part;
  } else {
    // No "hundred"/"thousand" was spoken: read the digits as written,
    // which is what "one zero one three" and bare "3000" both need.
    std::string s;
    for (int d : run.units)
      s += std::to_string(d);
    if (s.empty())
      return -1;
    if (s.size() > 9)
      s.resize(9);
    value = std::stoll(s);
  }
  if (run.saw_flight_level && value < 1000)
    value *= 100; // "flight level two four zero" -> 24000 ft
  run = Run{};
  return static_cast<int>(value);
}

} // namespace

std::vector<int> extract_numbers(const std::string &text) {
  std::vector<int> out;
  std::istringstream ss(normalize(text));
  std::string tok;
  Run run;
  bool pending_flight_level = false;

  auto flush = [&]() {
    if (!run.empty()) {
      const int v = finish_run(run);
      if (v >= 0)
        out.push_back(v);
    }
    run = Run{};
  };

  while (ss >> tok) {
    if (tok == "flight") {
      flush();
      pending_flight_level = true;
      continue;
    }
    if (tok == "level" && pending_flight_level) {
      run.saw_flight_level = true;
      continue;
    }

    // A bare numeral from the transcriber: "3000", "27L", "121.9".
    if (std::isdigit(static_cast<unsigned char>(tok[0]))) {
      std::string num;
      for (char c : tok) {
        if (std::isdigit(static_cast<unsigned char>(c)))
          num += c;
        else if (c == '.')
          break; // "121.9" -> keep the whole part; decimals are frequencies
      }
      if (!num.empty()) {
        flush();
        if (num.size() > 9)
          num.resize(9);
        long long v = std::stoll(num);
        if (pending_flight_level && v < 1000)
          v *= 100;
        out.push_back(static_cast<int>(v));
      }
      pending_flight_level = false;
      continue;
    }

    const auto &units = inbound_units();
    const auto &tens = inbound_tens();
    if (auto it = units.find(tok); it != units.end()) {
      run.units.push_back(it->second);
      run.group_part += it->second;
      continue;
    }
    if (auto it = tens.find(tok); it != tens.end()) {
      // "thirty thousand" is grouped; "thirty" alone is still a number.
      run.units.push_back(it->second / 10);
      run.units.push_back(0);
      run.group_part += it->second;
      continue;
    }
    if (tok == "hundred") {
      run.saw_multiplier = true;
      run.group_part = (run.group_part == 0 ? 1 : run.group_part) * 100;
      continue;
    }
    if (tok == "thousand") {
      run.saw_multiplier = true;
      run.grouped += (run.group_part == 0 ? 1 : run.group_part) * 1000;
      run.group_part = 0;
      continue;
    }
    // Filler that does not break a number ("one zero one three, uh, set").
    if (tok == "and" || tok == "point" || tok == "decimal")
      continue;

    flush();
    pending_flight_level = false;
  }
  flush();
  return out;
}

bool contains_number(const std::string &text, int expected) {
  if (expected <= 0)
    return false;
  const std::vector<int> found = extract_numbers(text);
  for (int v : found) {
    if (v == expected)
      return true;
    // An altitude may legitimately come back as a flight level and vice
    // versa: 12000 ft <-> FL120 <-> the bare "120".
    if (expected >= 1000 && expected % 100 == 0 && v == expected / 100)
      return true;
    if (v >= 1000 && v % 100 == 0 && expected == v / 100)
      return true;
  }
  return false;
}

// ── Matching ────────────────────────────────────────────────────

std::string normalize(const std::string &s) {
  std::string out;
  bool last_space = true;
  for (char c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (std::isalnum(u) || c == '.') {
      out += static_cast<char>(std::tolower(u));
      last_space = false;
    } else if (!last_space) {
      out += ' ';
      last_space = true;
    }
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

std::string callsign_key(const std::string &s) {
  std::string out;
  std::istringstream ss(normalize(s));
  std::string tok;
  while (ss >> tok) {
    // A spelled digit or phonetic word folds to the character it stands
    // for; anything already alphanumeric is taken as written.
    if (auto it = inbound_units().find(tok);
        it != inbound_units().end() && it->second < 10) {
      out += static_cast<char>('0' + it->second);
      continue;
    }
    bool phonetic = false;
    for (size_t i = 0; i < kPhonetic.size(); ++i) {
      if (tok == kPhonetic[i]) {
        out += static_cast<char>('a' + i);
        phonetic = true;
        break;
      }
    }
    if (phonetic)
      continue;
    // Common transcriber spellings that are not the ICAO word.
    if (tok == "juliet") {
      out += 'j';
      continue;
    }
    if (tok == "xray" || tok == "x-ray") {
      out += 'x';
      continue;
    }
    for (char c : tok)
      if (std::isalnum(static_cast<unsigned char>(c)))
        out += c;
  }
  return out;
}

bool callsign_matches(const std::string &heard, const std::string &expected) {
  const std::string want = callsign_key(expected);
  if (want.size() < 2)
    return false;
  const std::string got = callsign_key(heard);
  if (got.find(want) != std::string::npos)
    return true;
  // Abbreviated form: once contact is established both sides drop to the
  // last three characters of the registration.
  if (want.size() > 3) {
    const std::string tail = want.substr(want.size() - 3);
    if (got.find(tail) != std::string::npos)
      return true;
  }
  return false;
}

} // namespace spoken

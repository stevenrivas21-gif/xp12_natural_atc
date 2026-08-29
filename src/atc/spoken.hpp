/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_SPOKEN_HPP
#define ATC_SPOKEN_HPP

#include <cstdint>
#include <string>
#include <vector>

// Deterministic conversion between numbers and the way a controller says
// them, in both directions.
//
// Outbound (number -> words) is how every fact reaches the pilot's ears:
// the language model is never allowed to write a number itself, so these
// functions are the only source of spoken digits in the whole plugin.
//
// Inbound (words -> number) is how readbacks are checked. It has to cope
// with everything a real pilot says: "three thousand", "three zero zero
// zero", "thirty thousand", "one zero one three", "flight level two four
// zero", "niner", and bare digits from the transcriber.
namespace spoken {

// ── Number to words ─────────────────────────────────────────────

// Digit by digit: 123 -> "one two three". Zero-pads to `min_digits`
// (heading(90) -> "zero niner zero" uses min_digits = 3).
std::string digits(int value, int min_digits = 0);

// Digit by digit over an arbitrary string; letters pass through as their
// phonetic word. "27L" -> "two seven left", "A3" -> "alpha three".
std::string alphanumeric(const std::string &s);

// Grouped the way controllers say altitudes and distances:
// 3000 -> "three thousand", 12500 -> "one two thousand five hundred",
// 8 -> "eight". Values above 99999 fall back to digit-by-digit.
std::string cardinal(int value);

// "two seven left" / "zero niner". Handles the L/R/C suffix.
std::string runway(const std::string &designator);

// 118100 kHz -> "one one eight decimal one".
// Trailing zeros are dropped the way they are on the radio: 121500 ->
// "one two one decimal five", 118025 -> "one one eight decimal zero two
// five".
std::string frequency_khz(uint32_t khz);
std::string frequency_mhz(float mhz);

// Below the transition altitude: "three thousand five hundred".
// At or above: "flight level two four zero".
std::string altitude(int feet, bool as_flight_level);

// "zero niner zero", always three digits.
std::string heading(int degrees);

// "four six two one", always four digits.
std::string squawk(int code);

// "two seven zero degrees, one two knots", "calm",
// "two seven zero degrees, one two gusting one eight knots".
std::string wind(int direction_deg, int speed_kt, int gust_kt = 0);

// "one zero one three hectopascals" / "two niner niner two".
std::string qnh_hpa(int hpa);
std::string altimeter_inhg(float inhg);

// A fix or procedure identifier the way TTS should read it. Five-letter
// ICAO fixes are pronounceable words, so "SUKID" becomes "Sukid" rather
// than five spelled letters; short idents that are not pronounceable
// ("MUS", "LP") are spelled phonetically instead.
std::string identifier(const std::string &ident);

// A SID/STAR designator: "ODIK2A" -> "Odik two alpha".
std::string procedure(const std::string &designator);

// "one four three five" — Zulu time from hours and minutes.
std::string zulu_time(int hour, int minute);

// Nautical miles, spoken: 5 -> "five miles", 1 -> "one mile".
std::string miles(int nm);

// A compass direction word for a bearing: "north", "north-east", ...
std::string compass_point(double bearing_deg);

// ── Words to number ─────────────────────────────────────────────

// Every number mentioned in a transmission, in order, normalised to a
// single integer each. "climbing three thousand for flight level two
// four zero" -> {3000, 240}. Used only to verify readbacks; a value we
// cannot interpret is skipped rather than guessed.
std::vector<int> extract_numbers(const std::string &text);

// True when `expected` appears among the numbers in `text`. Altitudes
// are matched leniently in both directions, so a pilot who reads back
// "flight level one two zero" satisfies an expected 12000 and vice
// versa.
bool contains_number(const std::string &text, int expected);

// ── Matching ────────────────────────────────────────────────────

// Reduce a callsign to a comparable core: lowercase, phonetic words
// folded to their letter, spelled digits folded to digits, everything
// else dropped. "November One Two Three Alpha Bravo" and "N123AB" and
// "november 123 alpha bravo" all collapse to "n123ab".
std::string callsign_key(const std::string &s);

// True when `heard` plausibly contains `expected` as a callsign. Matches
// the full key, and also the last-three-characters abbreviation
// controllers and pilots use once contact is established ("Three Alpha
// Bravo" for N123AB).
bool callsign_matches(const std::string &heard, const std::string &expected);

// Lowercase, collapse whitespace, strip punctuation. Used before any
// keyword scan of a transcript.
std::string normalize(const std::string &s);

} // namespace spoken

#endif // ATC_SPOKEN_HPP

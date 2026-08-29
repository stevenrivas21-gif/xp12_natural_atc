/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_FACTS_HPP
#define ATC_FACTS_HPP

#include <string>
#include <vector>

// The fact ledger is the mechanism that makes a wrong number structurally
// impossible rather than merely unlikely.
//
// Before every controller reply the plugin computes each fact that could
// legitimately be spoken — the active runway, the QNH, the squawk it is
// about to assign, the frequency it would hand off to — from sim state,
// CIFP and the filed flight plan. Each one is stored here twice: as a
// display string for the UI and as the exact words a controller would
// say, produced by spoken::.
//
// The language model receives the ledger as a list of named slots and is
// required to write {RUNWAY} rather than "two seven left". The guard
// rejects any reply containing a digit or a spelled number outside a
// slot, so the model has no way to express a number of its own. What the
// pilot hears is this table, substituted in.
namespace atc {

struct Fact {
  std::string token;   // slot name as it appears in the reply, without braces
  std::string spoken;  // exactly what is sent to the voice
  std::string display; // compact form for the UI and the log
  std::string meaning; // one line telling the model what this slot is for
};

class Ledger {
public:
  // Adds a slot. Ignored when `spoken` is empty, so callers can add
  // conditionally without checking first: a fact we do not know is simply
  // a slot the model cannot use.
  void add(std::string token, std::string spoken, std::string display,
           std::string meaning);

  bool has(const std::string &token) const;
  const Fact *find(const std::string &token) const;
  const std::vector<Fact> &all() const { return facts_; }
  bool empty() const { return facts_.empty(); }

  // The slot list as it appears in the system prompt, one per line:
  //   {RUNWAY} = 27L  (the runway in use)
  // The display value is included because the model needs to know what
  // the fact IS to phrase sensibly around it ("winds favour" only makes
  // sense if it can see the wind), even though it may not repeat it.
  std::string prompt_block() const;

  // Replaces every {TOKEN} with its spoken form. Tokens with no slot are
  // left in place and reported through `unknown`; the guard runs first,
  // so in practice that only happens for a reply the guard already
  // rejected.
  std::string substitute(const std::string &text,
                         std::vector<std::string> &unknown) const;

  // Same, but produces the compact display form for the transcript.
  std::string substitute_display(const std::string &text) const;

private:
  std::vector<Fact> facts_;
};

// Extracts the {TOKEN} names used in `text`, in order of appearance.
std::vector<std::string> tokens_in(const std::string &text);

} // namespace atc

#endif // ATC_FACTS_HPP

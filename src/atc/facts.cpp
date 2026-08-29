/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/facts.hpp"

#include <algorithm>
#include <utility>

namespace atc {

void Ledger::add(std::string token, std::string spoken, std::string display,
                 std::string meaning) {
  if (spoken.empty() || token.empty())
    return;
  if (has(token))
    return;
  if (display.empty())
    display = spoken;
  facts_.push_back(
      Fact{std::move(token), std::move(spoken), std::move(display),
           std::move(meaning)});
}

const Fact *Ledger::find(const std::string &token) const {
  const auto it = std::find_if(facts_.begin(), facts_.end(),
                               [&](const Fact &f) { return f.token == token; });
  return it == facts_.end() ? nullptr : &*it;
}

bool Ledger::has(const std::string &token) const {
  return find(token) != nullptr;
}

std::string Ledger::prompt_block() const {
  std::string out;
  for (const Fact &f : facts_) {
    out += "  {" + f.token + "} = " + f.display;
    if (!f.meaning.empty())
      out += "   -- " + f.meaning;
    out += '\n';
  }
  return out;
}

std::vector<std::string> tokens_in(const std::string &text) {
  std::vector<std::string> out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '{')
      continue;
    const size_t close = text.find('}', i + 1);
    if (close == std::string::npos)
      break;
    out.push_back(text.substr(i + 1, close - i - 1));
    i = close;
  }
  return out;
}

namespace {

std::string substitute_with(const Ledger &ledger, const std::string &text,
                            bool spoken_form,
                            std::vector<std::string> *unknown) {
  std::string out;
  out.reserve(text.size() + 64);
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '{') {
      out += text[i];
      continue;
    }
    const size_t close = text.find('}', i + 1);
    if (close == std::string::npos) {
      out += text.substr(i);
      break;
    }
    const std::string token = text.substr(i + 1, close - i - 1);
    if (const Fact *f = ledger.find(token)) {
      out += spoken_form ? f->spoken : f->display;
    } else {
      out += '{' + token + '}';
      if (unknown)
        unknown->push_back(token);
    }
    i = close;
  }
  return out;
}

} // namespace

std::string Ledger::substitute(const std::string &text,
                               std::vector<std::string> &unknown) const {
  return substitute_with(*this, text, true, &unknown);
}

std::string Ledger::substitute_display(const std::string &text) const {
  return substitute_with(*this, text, false, nullptr);
}

} // namespace atc

/*
 * xp_wellys_atc - AI-powered ATC voice communication for X-Plane 12
 * Copyright (C) 2026 thWelly & Claude (Anthropic)
 *
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef BACKENDS_MISTRAL_LM_HPP
#define BACKENDS_MISTRAL_LM_HPP

#include "backends/i_language_model.hpp"

#include <string>

namespace backends {

// ILanguageModel backed by Mistral's /v1/chat/completions endpoint.
// Request shape is identical to OpenAI's (model + messages array +
// JSON-mode response_format), so the response parsing matches one-to-
// one. respond_constrained() drops the llama.cpp GBNF grammar and
// enables Mistral's JSON mode instead — same contract as OpenAiLm.
// Every call emits a [LM-MISTRAL] audit log line.
//
// Audio helpers (last4) are reused from openai_common since they are
// provider-agnostic and carry no api.openai.com literal — the
// source-level audit grep is unaffected.
class MistralLm final : public ILanguageModel {
public:
  static constexpr const char *kDefaultBaseUrl = "https://api.mistral.ai";

  // `timeout_secs` overrides the default 30s total-request timeout (see
  // openai_common::apply_default_timeouts). The response-phrasing
  // instance (backends::loader::load_phrasing_backend()) passes a
  // tighter value -- phrasing is an enhancement with an instant,
  // always-correct fallback (the deterministic template text), so it
  // should fail fast on a bad network rather than leave the pilot
  // waiting on the default LM timeout. The intent-classification
  // instance keeps the default.
  MistralLm(std::string api_key, std::string model,
            std::string base_url = kDefaultBaseUrl, long timeout_secs = 30);

  std::string respond(const std::string &system_prompt,
                      const std::string &user_text) override;

  std::string respond_constrained(const std::string &system_prompt,
                                  const std::string &user_text,
                                  const std::string &grammar_gbnf) override;

  std::string last_error_message() const override { return last_error_; }

private:
  std::string call(const std::string &system_prompt,
                   const std::string &user_text, bool json_mode);

  std::string api_key_;
  std::string model_;
  std::string base_url_;
  long timeout_secs_;
  mutable std::string last_error_;
};

} // namespace backends

#endif // BACKENDS_MISTRAL_LM_HPP

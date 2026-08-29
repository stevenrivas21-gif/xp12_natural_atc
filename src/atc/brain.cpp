/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "atc/brain.hpp"

#include "atc/guard.hpp"
#include "atc/spoken.hpp"
#include "core/logging.hpp"
#include "net/mistral.hpp"
#include "persist/settings.hpp"

#include <json.hpp>

#include <algorithm>

namespace atc::brain {
namespace {

// How the controller behaves. This is the part that decides whether the
// plugin sounds like a person or like a menu, so it is written as
// guidance to a colleague rather than as a specification.
constexpr const char *kPersona = R"(You are a real air traffic controller, working live traffic right now.

HOW YOU TALK
- You are a person doing a job you know well. Brief, unhurried, professional. The rhythm of someone who has said this ten thousand times and is still paying attention.
- Standard phraseology is your default and you use it properly. But you are allowed to be human: a dry aside, a word of encouragement to somebody who is clearly a student, "no rush", "when you're ready", "welcome back". Keep it rare, keep it to a few words, and never do it during anything time-critical - a go-around, a runway incursion, traffic in conflict.
- One transmission. Two short sentences at the very most. If you find yourself explaining, stop.
- Say the aircraft's callsign once, not twice. Do not say "please" the way a customer service agent would. Do not read a checklist at anybody.
- Never repeat a phrase you used in an earlier transmission in this conversation word for word. Vary it the way a person naturally does.

HOW YOU LISTEN
- What you receive has been through speech recognition on a noisy radio. It may be clipped, garbled, mis-heard, or just plain loose English from a pilot who is busy flying.
- Work out what they meant from the situation - where they are, what phase of flight, what would obviously come next - not from whether they used the right words. "thirty thousand", "three zero thousand" and "3000" are the same number. "ready to go", "ready for departure" and "we're all set" are the same request.
- If a request makes sense for where they are, act on it. Do not send anybody away for using non-standard phrasing. Only ask them to say again when you genuinely cannot work out what they wanted - not when you merely disapprove of how they said it.
- If they ask you a question - the altimeter, a frequency, the active runway, where they are, what the weather is doing - answer it. That is part of the job.

THE RULE ABOUT NUMBERS - this one is absolute
- You do not know any numbers. You cannot see the runway, the altimeter, the frequencies, the squawk or the altitudes. What you have instead is a list of FACTS, each with a slot name.
- To say a fact, write its slot: {RUNWAY}, {ALTIMETER}, {SQUAWK}. The real value is substituted in before the pilot hears it.
- Outside a slot you may not write: a digit; a spelled-out number (three, thirty, thousand, hundred, decimal, point, first, second); a phonetic-alphabet word (alpha, bravo, niner, zulu); or an identifier in capital letters (SUKID, ODIK2A, KJFK).
- There are no exceptions to this, including for numbers you are certain you know. A number you write yourself is a number that could be wrong, and a wrong number on the radio is the one mistake that actually matters.
- If you need a fact and there is no slot for it, you do not have it. Say something that does not need it, or ask the pilot for it. Never approximate.)";

std::string history_block(const std::vector<Turn> &history) {
  if (history.empty())
    return "(nothing yet - this is the first transmission on this frequency)";
  std::string out;
  // Enough to hold a conversation; the situation block carries the state
  // that actually matters, so old turns do not need to be exhaustive.
  const size_t start = history.size() > 14 ? history.size() - 14 : 0;
  for (size_t i = start; i < history.size(); ++i) {
    out += history[i].from_pilot ? "  PILOT: " : "  YOU: ";
    out += history[i].text;
    out += '\n';
  }
  return out;
}

std::string json_escape_preview(const std::string &s) {
  std::string out = s;
  if (out.size() > 300)
    out.resize(300);
  return out;
}

// The model is asked for JSON, but a stray prose wrapper is a normal
// failure mode. Pull the first balanced object out rather than giving up.
std::string extract_json_object(const std::string &raw) {
  const size_t open = raw.find('{');
  if (open == std::string::npos)
    return {};
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (size_t i = open; i < raw.size(); ++i) {
    const char c = raw[i];
    if (in_string) {
      if (escaped)
        escaped = false;
      else if (c == '\\')
        escaped = true;
      else if (c == '"')
        in_string = false;
      continue;
    }
    if (c == '"')
      in_string = true;
    else if (c == '{')
      ++depth;
    else if (c == '}' && --depth == 0)
      return raw.substr(open, i - open + 1);
  }
  return {};
}

struct Parsed {
  bool ok = false;
  Action action = Action::None;
  std::string speech;
  std::string understood;
  std::string heard_callsign;
};

Parsed parse(const std::string &raw) {
  Parsed p;
  const std::string body = extract_json_object(raw);
  if (body.empty())
    return p;
  try {
    const auto j = nlohmann::json::parse(body);
    p.speech = j.value("speech", std::string{});
    p.understood = j.value("understood", std::string{});
    p.heard_callsign = j.value("heard_callsign", std::string{});
    p.action = action_from_name(j.value("action", std::string{}));
    p.ok = !p.speech.empty();
  } catch (const std::exception &) {
    p.ok = false;
  }
  return p;
}

// The reply the controller falls back on. It is flat but it is correct,
// and it uses the same slots, so the facts in it are the same facts.
Reply make_fallback(const Brief &brief, Action action,
                    const std::string &why) {
  Reply r;
  r.action = action;
  r.used_fallback = true;
  r.controller = brief.controller.name;
  r.diagnostic = why;
  const std::string slotted = fallback_speech(action, brief.ledger);
  std::vector<std::string> unknown;
  r.speech = brief.ledger.substitute(slotted, unknown);
  r.display = brief.ledger.substitute_display(slotted);
  // A fallback line whose slots do not all exist would speak literal
  // braces at the pilot. Drop to the one transmission that needs nothing.
  if (!unknown.empty()) {
    const std::string safe =
        brief.ledger.has("CALLSIGN") ? "{CALLSIGN}, standby." : "Standby.";
    unknown.clear();
    r.speech = brief.ledger.substitute(safe, unknown);
    r.display = brief.ledger.substitute_display(safe);
    r.action = Action::Standby;
  }
  r.spoke = !r.speech.empty();
  return r;
}

Reply finalise(const Brief &brief, Action action, const std::string &slotted,
               const Parsed &parsed) {
  Reply r;
  r.action = action;
  r.controller = brief.controller.name;
  r.understood = parsed.understood;
  r.heard_callsign = parsed.heard_callsign;
  std::vector<std::string> unknown;
  r.speech = brief.ledger.substitute(slotted, unknown);
  r.display = brief.ledger.substitute_display(slotted);
  r.spoke = !r.speech.empty();
  return r;
}

} // namespace

std::string system_prompt(const Brief &brief) {
  std::string p = kPersona;
  p += "\n\nWHO YOU ARE AND WHAT IS HAPPENING\n";
  p += brief.situation;

  p += "\nAVAILABLE FACTS - the only numbers, names and identifiers you may "
       "state, each shown with its real value so you know what it is:\n";
  p += brief.ledger.prompt_block();
  if (!brief.ledger.has("CALLSIGN"))
    p += "  (there is deliberately no CALLSIGN slot - you have not been told "
         "who is transmitting)\n";

  p += "\nWHAT YOU CAN DO - pick exactly one:\n";
  p += action_catalog();

  p += R"(
ANSWER WITH A SINGLE JSON OBJECT, NOTHING ELSE:
{
  "understood": "one short line: what the pilot wanted, in your own words",
  "heard_callsign": "the callsign they stated, exactly as you heard it, or \"\" if they did not state one",
  "action": "ONE_OF_THE_ACTIONS_ABOVE",
  "speech": "what you transmit, with every fact written as a {SLOT}"
}
)";
  return p;
}

std::string transcription_bias(const Brief &brief) {
  std::string bias =
      "Air traffic control radio. Aviation phraseology: cleared, taxi, hold "
      "short, line up and wait, cleared for takeoff, cleared to land, "
      "runway, squawk, QNH, altimeter, flight level, heading, descend, "
      "climb, maintain, direct, approach, wilco, roger, affirm, negative, "
      "say again, standby, with you, request.";
  const auto append = [&](const char *token, const char *label) {
    if (const Fact *f = brief.ledger.find(token)) {
      bias += ' ';
      bias += label;
      bias += ' ';
      bias += f->display;
      bias += '.';
    }
  };
  append("AIRPORT", "Airport");
  append("RUNWAY", "Runway");
  append("CALLSIGN", "Callsign");
  append("DESTINATION", "Destination");
  append("SID", "Departure");
  append("FIRST_FIX", "Waypoint");
  append("APPROACH_RUNWAY", "Landing runway");
  if (!brief.ledger.has("CALLSIGN") && !settings::callsign().empty())
    bias += " Callsign " + settings::callsign() + ".";
  return bias;
}

namespace {

// One model round trip plus validation. Returns an empty optional-ish
// Parsed when the reply could not be used; `complaint` then holds what to
// tell the model on the retry.
bool attempt(const Brief &brief, std::vector<net::mistral::Message> &messages,
             Parsed &out, std::string &complaint, std::string &diagnostic) {
  net::mistral::Error err;
  // Phrasing has an instant correct fallback, so it should give up quickly
  // rather than leave the pilot holding the transmit button.
  const std::string raw = net::mistral::chat(messages, true, 12, err);
  if (err.failed || raw.empty()) {
    diagnostic = err.message.empty() ? "no reply from the model" : err.message;
    return false;
  }

  out = parse(raw);
  if (!out.ok) {
    complaint = "Your reply was not a single JSON object with the fields "
                "understood, heard_callsign, action and speech. Send only "
                "that object.";
    diagnostic = "unparseable reply: " + json_escape_preview(raw);
    messages.push_back({"assistant", raw});
    return false;
  }

  const bool needs_callsign = requires_callsign(out.action);
  const guard::Result g =
      guard::check(out.speech, brief.ledger, needs_callsign);
  if (!g.ok) {
    complaint = g.complaint;
    diagnostic = "guard: " + g.complaint + " | said: " + out.speech;
    messages.push_back({"assistant", raw});
    return false;
  }
  return true;
}

Reply run(const Brief &brief, const std::vector<Turn> &history,
          const std::string &user_message, Action forced_action) {
  std::vector<net::mistral::Message> messages;
  messages.push_back({"system", system_prompt(brief)});
  messages.push_back(
      {"user", "RADIO SO FAR:\n" + history_block(history) + "\n" + user_message});

  Parsed parsed;
  std::string complaint;
  std::string diagnostic;
  // Where an authority refusal redirects us if the model cannot produce
  // an acceptable alternative on the retry.
  Action redirect = Action::None;

  // One initial attempt plus one corrective retry. Beyond that the pilot
  // has been waiting too long for a transmission that has a perfectly
  // good deterministic form.
  for (int attempt_no = 0; attempt_no < 2; ++attempt_no) {
    if (attempt_no > 0) {
      if (complaint.empty())
        break; // the failure was the network, not the content
      messages.push_back(
          {"user", "That reply was rejected before it went out. " + complaint +
                       " Send the corrected JSON object, nothing else."});
      complaint.clear();
    }

    if (!attempt(brief, messages, parsed, complaint, diagnostic))
      continue;

    const Action action =
        forced_action != Action::None ? forced_action : parsed.action;

    // The model decides what a controller would do; the plugin decides
    // whether this controller, here, is entitled to do it.
    const Verdict verdict =
        authorise(action, brief.controller, brief.sim, brief.assign);
    if (!verdict.allowed) {
      redirect = verdict.substitute;
      complaint = verdict.reason;
      diagnostic = "authority: " + verdict.reason;
      continue;
    }

    Reply r = finalise(brief, action, parsed.speech, parsed);
    r.diagnostic = diagnostic;
    return r;
  }

  // Nothing usable came back. Say the plain thing, correctly.
  Action fb = redirect;
  if (fb == Action::None)
    fb = forced_action != Action::None ? forced_action
         : brief.callsign_known        ? Action::Standby
                                       : Action::AskCallsign;
  return make_fallback(brief, fb, diagnostic);
}

} // namespace

Reply respond(const Brief &brief, const std::vector<Turn> &history,
              const std::string &transcript) {
  std::string user = "THE PILOT JUST TRANSMITTED:\n  \"" + transcript + "\"\n";
  if (!brief.readback_note.empty())
    user += "\n" + brief.readback_note + "\n";
  user += "\nDecide what you say back.";
  return run(brief, history, user, Action::None);
}

Reply initiate(const Brief &brief, const std::vector<Turn> &history,
               Action action, const std::string &instruction) {
  const std::string user =
      "NOBODY CALLED YOU - you are starting this transmission yourself.\n" +
      instruction + "\nUse the action " + action_name(action) + ".";
  return run(brief, history, user, action);
}

} // namespace atc::brain

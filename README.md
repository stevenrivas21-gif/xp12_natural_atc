# Natural ATC for X-Plane 12

A conversational AI air traffic controller. Not a state machine reading
template strings — a controller that listens to what you actually said,
works out what you meant from where you are and what you are doing, and
answers in its own words.

> **Status: incomplete. This does not build yet.**
> See "Where this actually stands" at the bottom before doing anything
> with it.

## The idea

Two things usually pull against each other in a plugin like this. You
want the controller to sound like a person, which means letting a
language model write the words. You also want it to never say a wrong
runway, altitude or squawk, which is the one thing language models are
bad at.

This resolves that by taking numbers away from the model entirely.

Before every reply the plugin computes each fact that could legitimately
be spoken — the active runway, the QNH, the frequency it would hand off
to, the squawk it is about to assign — from datarefs, from the CIFP
navigation database and from the filed SimBrief plan. Each one is stored
twice: as a display value and as the exact words a controller would say
for it.

The model receives that list as named slots and is required to write
`{RUNWAY}`, not "two seven left". A guard then rejects any reply that
contains a digit, a spelled-out number, a phonetic-alphabet word or an
upper-case identifier anywhere outside a slot. There is no comparison
step and no "check whether the number was right", because the model has
no way to express a number at all. Everything numeric the pilot hears was
substituted in from that table afterwards.

So the model gets full freedom over phrasing, tone and judgement, and
zero authority over facts.

The same split runs through the rest of it. The model picks an action
from a catalogue — taxi clearance, handoff, approach clearance, answer a
question. The plugin decides whether that controller, at this point in
the flight, is entitled to do it: Ground does not clear anyone for
takeoff, and nobody gets a landing clearance while parked. A refusal
comes back to the model as a sentence explaining what was wrong, and it
tries again.

If the model is slow, unreachable, or cannot produce something the guard
will pass, the transmission falls back to a plain deterministic line
built from the same slots. Flatter, but never wrong, and it works with no
network at all.

## What it does

- **Understands messy speech.** "thirty thousand", "three zero thousand"
  and "3000" are the same number. "ready to go" and "ready for departure"
  are the same request. No phraseology gate.
- **Answers questions.** Altimeter, frequencies, the active runway, where
  you are, what the weather is doing.
- **IFR-capable.** Real clearances built from CIFP procedures and the
  SimBrief flight plan: SID, initial altitude, departure frequency,
  squawk, approach and STAR at the destination.
- **Checks your readback** deterministically — numbers are extracted from
  what you said and compared against what was issued, and the mismatch is
  handed to the model to challenge naturally.
- **Does not know your callsign until you say it**, per controller. Tune
  from Ground to Tower and Tower has not met you yet.
- **Sees traffic, read-only.** Reads the TCAS datarefs (so LiveTraffic
  and friends work) purely so it can mention aircraft that matter to you.
  It never controls, injects or speaks for another aircraft.

## Requirements

- X-Plane 12, macOS (Apple Silicon or Intel — universal binary)
- A Mistral API key. `mistral-small-latest` is the default and works on
  the free tier; `mistral-large-latest` returns 403 there.
- A SimBrief pilot ID, if you want IFR clearances built from a real plan.

## Build

```
make setup     # X-Plane SDK, Dear ImGui, nlohmann/json
make build     # -> build/NaturalATC.xpl
make install   # sign + copy into X-Plane, then restart the sim
```

`make install XPLANE_ROOT=/path/to/X-Plane\ 12` if the sim is not in your
home directory.

X-Plane loads plugin binaries at startup. Installing over a running sim
does nothing until you restart it.

## Layout

```
src/
  core/      logging, path resolution, the worker/main-thread bridge
  sim/       datarefs, apt.dat, CIFP, atc.dat airspace, TCAS traffic
  net/       libcurl helpers, the Mistral client, SimBrief
  atc/       spoken   number <-> speech, both directions
             facts    the slot ledger
             guard    the validator that makes a wrong fact impossible
             session  controller identity and per-frequency callsign memory
             actions  what a controller may do, and what it means afterwards
             brief    assembles everything the controller knows this turn
             brain    prompt, model call, validation, retry, fallback
             radio    the push-to-talk pipeline
  audio/     capture, playback, time-scale modification
  ui/        the window
  persist/   settings, credential store
```

`sim/`, `audio/` and `net/simbrief*` are carried over from the previous
plugin — that code was correct and flight-tested, and the point of the
rewrite was the architecture above it, not the dataref plumbing.

## Where this actually stands

Written, complete as a design, and **never compiled.** The build system
was the last thing being written when the session ended, so the
compile-and-fix pass never ran. Expect real work to get it building:
missing includes, signature drift between the ported modules and the new
callers, and at least the following known gaps.

- `net/simbrief_client.cpp` calls `paths::plugin_dir()` after a
  mechanical rename; that path is untested.
- `sim/xplane_context_runtime.cpp` was ported wholesale and still expects
  the old settings surface. `persist/settings` provides the five accessors
  it referenced, but nothing has verified that.
- ATIS is designed for but not implemented — there is no automatic
  broadcast when you tune the ATIS frequency yet.
- The unprompted-call path (go-around when the runway is occupied) is
  scoped in `atc/radio.hpp` but not written.
- No tests. The old suite was removed with the rest of the old plugin and
  nothing replaced it. `atc/spoken` and `atc/guard` are both pure
  functions and are the obvious first things to cover.

## License

GPL-3.0-or-later. See `LICENSE`.

/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef ATC_SESSION_HPP
#define ATC_SESSION_HPP

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "sim/xplane_context.hpp"

// Everything the controller side remembers between transmissions.
// Owned by the main thread; a worker only ever reads a copy.
namespace atc {

enum class Facility {
  Unknown,
  Delivery,
  Ground,
  Tower,
  Approach,
  Departure,
  Center,
  Unicom,
  Atis,
};

const char *facility_name(Facility f);

// Who the pilot is talking to right now, derived from the tuned COM.
// `key` is stable for a given position on a given frequency and is what
// callsign knowledge is filed under: tuning away and back is the same
// controller, but switching from Ground to Tower is not.
struct ControllerId {
  std::string key;      // "LSZG/TOWER"
  std::string name;     // "Grenchen Tower" - spoken as-is
  Facility facility = Facility::Unknown;
  uint32_t freq_khz = 0;
  bool valid() const { return facility != Facility::Unknown; }
};

// Resolve the controller for the currently tuned active COM. Returns an
// invalid id when the frequency matches nothing nearby - the pilot is
// transmitting into empty air and nobody answers.
ControllerId resolve_controller(const xplane_context::XPlaneContext &ctx);

// One line of radio traffic, for the prompt and the transcript panel.
struct Turn {
  bool from_pilot = false;
  std::string text;         // display form: facts in compact notation
  std::string controller;   // name of the controller involved
  double time_secs = 0.0;
};

// Clearances that are in force. Written only when an action the plugin
// authorised is actually delivered, so this never drifts from what the
// pilot was told.
struct Assignment {
  std::string runway;       // runway assigned for departure or landing
  int squawk = 0;
  int initial_alt_ft = 0;   // initial climb from the IFR clearance
  bool initial_is_fl = false;
  int cleared_alt_ft = 0;   // altitude currently cleared to
  bool cleared_is_fl = false;
  int assigned_heading = -1; // -1 when on own navigation
  std::string sid;
  std::string star;
  std::string approach;      // designator, e.g. "I04LZ"
  std::string approach_type; // "ILS", "RNAV", ...
  std::string approach_runway;
  std::string direct_fix;
  std::string cleared_to;    // destination ICAO on the IFR clearance
  uint32_t handoff_khz = 0;  // frequency the pilot was told to contact
  std::string handoff_name;

  bool ifr_clearance_issued = false;
  bool taxi_cleared = false;
  bool lineup_cleared = false;
  bool takeoff_cleared = false;
  bool landing_cleared = false;
  bool approach_cleared = false;

  // What the controller is waiting to hear back. Checked deterministically
  // against the pilot's next transmission; the result is handed to the
  // model as a fact so it can challenge a wrong readback naturally.
  int expect_alt_ft = 0;
  int expect_squawk = 0;
  int expect_heading = -1;
  std::string expect_runway;
  std::string expect_summary; // human-readable, for the prompt
};

struct State {
  // Controller key -> the callsign that aircraft used on that frequency.
  // Absent means this controller has not heard from anybody and must ask.
  std::map<std::string, std::string> callsign_by_controller;
  // The spoken form to use for each known callsign, so it is read back
  // the way the pilot said it.
  std::map<std::string, std::string> callsign_spoken;
  Assignment assign;
  std::vector<Turn> history;
  std::string current_controller_key;
  std::string airport_icao; // the airport the session is anchored to
  // Squawk codes already handed out this session, so a second clearance
  // does not collide with the first.
  std::vector<int> issued_squawks;
};

State &state();

// True when the controller identified by `id` knows who is transmitting.
bool callsign_known(const ControllerId &id);
// The callsign that controller knows, in written and spoken form.
std::string known_callsign(const ControllerId &id);
std::string known_callsign_spoken(const ControllerId &id);
// Record that `written` (spoken as `spoken`) checked in on this frequency.
void remember_callsign(const ControllerId &id, const std::string &written,
                       const std::string &spoken);

void add_turn(bool from_pilot, const std::string &text,
              const std::string &controller, double time_secs);

// Drop everything tied to a specific flight: a new aircraft, a new
// airport, or the user asking for a clean slate. Controller callsign
// memory goes with it, which is the point - a fresh session means
// nobody on frequency knows you yet.
void reset();

// Called each frame. Notices when the aircraft has moved to a different
// airport and resets the session so clearances do not leak across flights.
void observe(const xplane_context::XPlaneContext &ctx);

// Allocate an unused VFR/IFR transponder code for this session.
int allocate_squawk();

} // namespace atc

#endif // ATC_SESSION_HPP

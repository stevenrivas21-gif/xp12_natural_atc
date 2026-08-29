/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "atc/radio.hpp"
#include "atc/session.hpp"
#include "audio/audio_player.hpp"
#include "audio/audio_recorder.hpp"
#include "audio/ptt_input.hpp"
#include "core/dispatch.hpp"
#include "core/logging.hpp"
#include "core/paths.hpp"
#include "net/mistral.hpp"
#include "net/simbrief_client.hpp"
#include "persist/settings.hpp"
#include "sim/airspace_db.hpp"
#include "sim/traffic_context.hpp"
#include "sim/xplane_context.hpp"
#include "ui/window.hpp"

#include <XPLMDataAccess.h>
#include <XPLMDisplay.h>
#include <XPLMMenus.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>

namespace {

XPLMMenuID menu_ = nullptr;
XPLMCommandRef cmd_toggle_ = nullptr;
XPLMFlightLoopID loop_ = nullptr;

XPLMDataRef dr_atc_verbose_ = nullptr;
XPLMDataRef dr_atc_show_hist_ = nullptr;

int traffic_divider_ = 0;

void menu_handler(void *, void *item) {
  const intptr_t idx = reinterpret_cast<intptr_t>(item);
  if (idx == 0)
    ui::toggle();
  else if (idx == 1)
    ui::reset_position();
  else if (idx == 2)
    atc::reset();
}

int toggle_cmd(XPLMCommandRef, XPLMCommandPhase phase, void *) {
  if (phase == xplm_CommandBegin)
    ui::toggle();
  return 0;
}

float flight_loop(float, float, int, void *) {
  // X-Plane is C. An exception escaping this callback terminates the
  // process, so everything is caught here and the frame is skipped
  // instead.
  try {
    xplane_context::update();
    atc::observe(xplane_context::get());

    // The TCAS arrays are cheap to read but there is no reason to do it
    // every frame; twice a second is well ahead of anything that uses it.
    if (++traffic_divider_ % 30 == 0)
      traffic_context::update();

    dispatch::drain();
    atc::radio::update();

    if (settings::disable_default_atc()) {
      if (dr_atc_verbose_ && XPLMGetDatai(dr_atc_verbose_) != 0)
        XPLMSetDatai(dr_atc_verbose_, 0);
      if (dr_atc_show_hist_ && XPLMGetDatai(dr_atc_show_hist_) != 0)
        XPLMSetDatai(dr_atc_show_hist_, 0);
    }
  } catch (const std::exception &e) {
    logging::error("flight loop threw: %s", e.what());
  } catch (...) {
    logging::error("flight loop threw an unknown exception");
  }
  return -1.0f;
}

} // namespace

PLUGIN_API int XPluginStart(char *name, char *sig, char *desc) {
  // Required before any path is read from the SDK; without it an X-Plane
  // installed on an external volume hands back HFS paths that lose the
  // mount prefix and every file open fails.
  XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);

#ifdef NATURAL_ATC_VERSION
  std::snprintf(name, 256, "Natural ATC %s", NATURAL_ATC_VERSION);
#else
  std::snprintf(name, 256, "Natural ATC");
#endif
  std::snprintf(sig, 256, "com.stevenrivas.natural_atc");
  std::snprintf(desc, 256,
                "A conversational AI air traffic controller for X-Plane 12");

  logging::set_sink(&XPLMDebugString);
  logging::info("starting");

  std::srand(static_cast<unsigned>(std::time(nullptr)));

  paths::init();
  settings::init();
  dispatch::init();
  net::mistral::refresh_credentials();

  airspace_db::init(paths::atc_dat());
  xplane_context::init();
  traffic_context::init();
  audio_recorder::init();
  audio_player::init();
  ui::init();

  dr_atc_verbose_ = XPLMFindDataRef("sim/atc/atc_verbose");
  dr_atc_show_hist_ = XPLMFindDataRef("sim/atc/atc_show_hist");

  XPLMCreateFlightLoop_t loop{};
  loop.structSize = sizeof(loop);
  loop.phase = xplm_FlightLoop_Phase_AfterFlightModel;
  loop.callbackFunc = flight_loop;
  loop_ = XPLMCreateFlightLoop(&loop);
  XPLMScheduleFlightLoop(loop_, -1.0f, true);

  cmd_toggle_ = XPLMCreateCommand("natural_atc/toggle_window",
                                  "Natural ATC: Show or hide the window");
  XPLMRegisterCommandHandler(cmd_toggle_, toggle_cmd, 1, nullptr);

  const int container =
      XPLMAppendMenuItem(XPLMFindPluginsMenu(), "Natural ATC", nullptr, 0);
  menu_ = XPLMCreateMenu("Natural ATC", XPLMFindPluginsMenu(), container,
                         menu_handler, nullptr);
  // NOLINTBEGIN(performance-no-int-to-ptr)
  XPLMAppendMenuItem(menu_, "Open / Close", nullptr, 0);
  XPLMAppendMenuItem(menu_, "Reset Window Position",
                     reinterpret_cast<void *>(uintptr_t{1}), 0);
  XPLMAppendMenuItem(menu_, "New Flight (forget everything)",
                     reinterpret_cast<void *>(uintptr_t{2}), 0);
  // NOLINTEND(performance-no-int-to-ptr)

  logging::info("started");
  return 1;
}

PLUGIN_API void XPluginStop() {
  if (menu_) {
    XPLMDestroyMenu(menu_);
    menu_ = nullptr;
  }
  if (cmd_toggle_) {
    XPLMUnregisterCommandHandler(cmd_toggle_, toggle_cmd, 1, nullptr);
    cmd_toggle_ = nullptr;
  }
  if (loop_) {
    XPLMDestroyFlightLoop(loop_);
    loop_ = nullptr;
  }

  ui::stop();
  // Workers are joined before anything a queued callback could touch is
  // torn down.
  dispatch::stop();
  audio_player::stop();
  audio_recorder::stop();
  traffic_context::stop();
  xplane_context::stop();
  airspace_db::stop();
  settings::stop();

  logging::info("stopped");
}

PLUGIN_API int XPluginEnable() {
  try {
    ptt_input::init();
    atc::radio::init();
    // A flight plan the user already generated should be on the
    // controller's desk without them having to ask for it.
    if (settings::simbrief_pilot_id() != 0)
      simbrief_client::fetch_async(settings::simbrief_pilot_id());
    return 1;
  } catch (const std::exception &e) {
    logging::error("XPluginEnable threw: %s", e.what());
    return 0;
  } catch (...) {
    logging::error("XPluginEnable threw an unknown exception");
    return 0;
  }
}

PLUGIN_API void XPluginDisable() {
  ptt_input::stop();
  atc::radio::stop();
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID, int, void *) {}

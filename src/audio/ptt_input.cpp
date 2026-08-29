/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "audio/ptt_input.hpp"

#include "atc/radio.hpp"
#include "core/logging.hpp"

#include <XPLMUtilities.h>

namespace ptt_input {
namespace {

XPLMCommandRef ptt_cmd_ = nullptr;

// Bound by the user in X-Plane's own keyboard/joystick settings, which
// means a yoke transmit switch works with no extra configuration here.
int ptt_handler(XPLMCommandRef, XPLMCommandPhase phase, void *) {
  if (phase == xplm_CommandBegin)
    atc::radio::on_ptt_pressed();
  else if (phase == xplm_CommandEnd)
    atc::radio::on_ptt_released();
  return 0;
}

} // namespace

void init() {
  ptt_cmd_ = XPLMCreateCommand("natural_atc/ptt", "Natural ATC: Push-to-Talk");
  XPLMRegisterCommandHandler(ptt_cmd_, ptt_handler, 1, nullptr);
  logging::info("ptt: command natural_atc/ptt registered");
}

void stop() {
  if (ptt_cmd_) {
    XPLMUnregisterCommandHandler(ptt_cmd_, ptt_handler, 1, nullptr);
    ptt_cmd_ = nullptr;
  }
}

void update() {}

} // namespace ptt_input

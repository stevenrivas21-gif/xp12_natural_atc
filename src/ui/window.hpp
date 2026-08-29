/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef UI_WINDOW_HPP
#define UI_WINDOW_HPP

namespace ui {

void init();
void stop();

void toggle();
bool visible();
void reset_position();

} // namespace ui

#endif // UI_WINDOW_HPP

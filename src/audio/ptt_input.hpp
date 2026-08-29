/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef AUDIO_PTT_INPUT_HPP
#define AUDIO_PTT_INPUT_HPP

// Registers the push-to-talk command. Binding it to a key or a yoke
// switch is done in X-Plane's own controls settings, which is why there
// is nothing to configure here.
namespace ptt_input {

void init();
void stop();
void update();

} // namespace ptt_input

#endif // AUDIO_PTT_INPUT_HPP

/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef AUDIO_TIMESCALE_HPP
#define AUDIO_TIMESCALE_HPP

#include <cstdint>
#include <vector>

namespace audio {

// Speeds speech up (or slows it down) without moving its pitch.
//
// Text-to-speech reads at a narration pace. Controllers do not - they
// talk faster and flatter, and audio played at a reading pace is the
// single thing that most gives away that a voice is synthesised. Simply
// resampling would fix the pace and raise the pitch with it, turning the
// controller into a chipmunk, so this does the usual overlap-add
// treatment instead: cut the signal into short frames, slide each one to
// wherever it best matches what has already been written, and cross-fade.
//
// `rate` above 1.0 is faster. Values outside roughly 0.7 - 1.6 are
// clamped; past that, overlap-add starts to sound obviously processed.
// A rate of 1.0, an empty input, or a sample rate of zero returns the
// input untouched.
std::vector<int16_t> change_rate(const std::vector<int16_t> &pcm,
                                 uint32_t sample_rate_hz, float rate);

} // namespace audio

#endif // AUDIO_TIMESCALE_HPP

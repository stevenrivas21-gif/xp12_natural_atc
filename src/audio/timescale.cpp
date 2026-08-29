/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "audio/timescale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace audio {
namespace {

// Frame geometry, in milliseconds. 40 ms is long enough to hold a couple
// of pitch periods of a male voice and short enough that the search for
// a matching offset stays cheap.
constexpr double kFrameMs = 40.0;
constexpr double kOverlapMs = 20.0;
constexpr double kSearchMs = 8.0;

// Where in `pcm`, near `nominal`, does the next frame line up best with
// what we have already written? Cross-correlating the overlap region
// against the tail of the output is what keeps the waveform continuous
// and stops overlap-add from sounding like a stutter.
size_t best_offset(const std::vector<int16_t> &pcm, size_t nominal,
                   const std::vector<int16_t> &out, size_t overlap,
                   size_t search) {
  if (out.size() < overlap || overlap == 0)
    return nominal;
  const int16_t *tail = out.data() + (out.size() - overlap);

  const size_t lo = (nominal > search) ? nominal - search : 0;
  const size_t hi = std::min(nominal + search, pcm.size() - overlap);
  if (lo >= hi)
    return std::min(nominal, pcm.size() > overlap ? pcm.size() - overlap : 0);

  size_t best = nominal;
  double best_score = -1e18;
  // Step by 2 samples: at 24 kHz that is a 40 microsecond resolution,
  // finer than the ear resolves, and it halves the work.
  for (size_t cand = lo; cand < hi; cand += 2) {
    double score = 0.0;
    for (size_t i = 0; i < overlap; i += 4)
      score += static_cast<double>(tail[i]) * pcm[cand + i];
    if (score > best_score) {
      best_score = score;
      best = cand;
    }
  }
  return best;
}

} // namespace

std::vector<int16_t> change_rate(const std::vector<int16_t> &pcm,
                                 uint32_t sample_rate_hz, float rate) {
  if (pcm.empty() || sample_rate_hz == 0)
    return pcm;
  rate = std::max(0.7f, std::min(1.6f, rate));
  if (std::fabs(rate - 1.0f) < 0.02f)
    return pcm;

  const size_t frame = static_cast<size_t>(sample_rate_hz * kFrameMs / 1000.0);
  const size_t overlap =
      static_cast<size_t>(sample_rate_hz * kOverlapMs / 1000.0);
  const size_t search =
      static_cast<size_t>(sample_rate_hz * kSearchMs / 1000.0);
  if (pcm.size() < frame * 2)
    return pcm;

  // Every frame contributes `frame - overlap` new samples to the output.
  // Advancing further than that through the input compresses time.
  const size_t synth_hop = frame - overlap;
  const size_t analysis_hop =
      static_cast<size_t>(static_cast<double>(synth_hop) * rate);
  if (analysis_hop == 0)
    return pcm;

  std::vector<int16_t> out;
  out.reserve(static_cast<size_t>(pcm.size() / rate) + frame);

  // Seed with the first frame so there is a tail to correlate against.
  out.insert(out.end(), pcm.begin(), pcm.begin() + static_cast<long>(frame));

  size_t read = analysis_hop;
  while (read + frame < pcm.size()) {
    const size_t pos = best_offset(pcm, read, out, overlap, search);
    if (pos + frame >= pcm.size())
      break;

    // Cross-fade the overlap region, then append the rest of the frame.
    const size_t fade_start = out.size() - overlap;
    for (size_t i = 0; i < overlap; ++i) {
      const double w = 0.5 * (1.0 - std::cos(M_PI * static_cast<double>(i) /
                                             static_cast<double>(overlap)));
      const double mixed = out[fade_start + i] * (1.0 - w) + pcm[pos + i] * w;
      out[fade_start + i] = static_cast<int16_t>(
          std::max(-32768.0, std::min(32767.0, mixed)));
    }
    out.insert(out.end(), pcm.begin() + static_cast<long>(pos + overlap),
               pcm.begin() + static_cast<long>(pos + frame));
    read += analysis_hop;
  }

  return out;
}

} // namespace audio

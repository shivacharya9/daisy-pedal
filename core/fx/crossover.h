// crossover.h: Linkwitz-Riley band splitting, as used in loudspeaker
// crossovers and multiband compressors.
//
// A 4th-order Linkwitz-Riley ("LR4") split is two 2nd-order Butterworth
// low-passes in series for the low band, and two Butterworth high-passes in
// series for the high band. Each band is -6 dB at the crossover and falls
// at 24 dB/octave beyond it. The useful property: the two bands are always
// exactly in phase with each other, and low + high has a perfectly flat
// magnitude response. The sum is an "allpass": every frequency comes out
// at its original level, only delayed a little around the crossover.
// So a harmonic tremolo built on LR4 adds no tone colour of its own at zero
// depth, and when the bands move they never cancel each other.
//
// Coefficients use float sin/cos so they can be recomputed on the pedal
// when a knob moves (the Cookbook code in biquad.h uses double maths,
// which the Cortex-M7 has to emulate in software).
#pragma once
#include <cmath>

#include "fx/biquad.h"

namespace fx {

namespace xover_detail {
// Robert Bristow-Johnson's Audio EQ Cookbook, normalised by a0.
inline void Set(Biquad& q, int type, float hz, float Q, float sr) {
  const float w = kTwoPi * hz / sr;
  const float c = std::cos(w), al = std::sin(w) / (2.0f * Q);
  const float inv = 1.0f / (1.0f + al);
  if (type == 0) {  // low-pass
    q.b0 = q.b2 = 0.5f * (1.0f - c) * inv;
    q.b1 = (1.0f - c) * inv;
  } else if (type == 1) {  // high-pass
    q.b0 = q.b2 = 0.5f * (1.0f + c) * inv;
    q.b1 = -(1.0f + c) * inv;
  } else {  // all-pass: flat magnitude, phase falls through -180 at hz
    q.b0 = (1.0f - al) * inv;
    q.b1 = -2.0f * c * inv;
    q.b2 = 1.0f;
  }
  q.a1 = -2.0f * c * inv;
  q.a2 = (1.0f - al) * inv;
}
}  // namespace xover_detail

constexpr float kButterworthQ = 0.70710678f;

// One LR4 split point.
struct LR4 {
  Biquad lp1, lp2, hp1, hp2;
  void Set(float hz, float sr) {
    xover_detail::Set(lp1, 0, hz, kButterworthQ, sr);
    xover_detail::Set(lp2, 0, hz, kButterworthQ, sr);
    xover_detail::Set(hp1, 1, hz, kButterworthQ, sr);
    xover_detail::Set(hp2, 1, hz, kButterworthQ, sr);
  }
  void Process(float x, float& low, float& high) {
    low = lp2.Process(lp1.Process(x));
    high = hp2.Process(hp1.Process(x));
  }
};

// Peaking EQ (Cookbook "peakingEQ"): a bell of `db` at `hz`; lower Q is
// wider. Float maths, like the rest of this file.
inline void SetPeak(Biquad& q, float hz, float db, float Q, float sr) {
  const float a = std::pow(10.0f, db / 40.0f), w = kTwoPi * hz / sr;
  const float c = std::cos(w), al = std::sin(w) / (2.0f * Q);
  const float inv = 1.0f / (1.0f + al / a);
  q.b0 = (1.0f + al * a) * inv;
  q.b1 = -2.0f * c * inv;
  q.b2 = (1.0f - al * a) * inv;
  q.a1 = -2.0f * c * inv;
  q.a2 = (1.0f - al / a) * inv;
}

// The allpass that LR4's low + high adds up to. Putting it on a band that
// skips a split keeps that band in phase with the ones that went through
// it (needed for 3 bands: see harmtrem_modern).
inline void SetAllpass(Biquad& q, float hz, float Q, float sr) {
  xover_detail::Set(q, 2, hz, Q, sr);
}

}  // namespace fx

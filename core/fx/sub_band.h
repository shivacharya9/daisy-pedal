// sub_band.h: which input partials the octave-down voices are made from.
//
// Too much low end and not enough clarity in the sub (Shiv, 2026-12-17)
// is mostly a question of *which* input feeds it: the low E string's
// fundamental makes a 41 Hz sub that booms and smears, and the octave
// downs of upper partials can add fizz. So the sub path gets a band-pass
// on its input: a weight from the input frequency of each partial (FFT
// versions) or each band (Terrarium). Applied in the octave engine
// itself, it adds no delay and costs almost nothing.
//
// The shape is a 4th-order-like (24 dB/octave) high-pass at `hp_hz` times
// the same low-pass at `lp_hz`; 0 turns either side off. At the cutoff
// the weight is 0.71 (-3 dB).
#pragma once
#include <cmath>

namespace fx {

// Knob 6 of the octave effects: 0 = off, 1 = 250 Hz (noon = 125 Hz).
constexpr float kSubHighPassMaxHz = 250.0f;
// Toggle 2: up = off, middle = 1 kHz, down = 600 Hz.
constexpr float kSubLowPassHz[3] = {0.0f, 1000.0f, 600.0f};

inline float SubBandWeight(float hz, float hp_hz, float lp_hz) {
  float w = 1.0f;
  if (hp_hz >= 20.0f) {
    const float x = hz / hp_hz, x4 = x * x * x * x;
    w *= x4 / std::sqrt(1.0f + x4 * x4);
  }
  if (lp_hz > 0.0f) {
    const float x = lp_hz / std::fmax(hz, 1.0f), x4 = x * x * x * x;
    w *= x4 / std::sqrt(1.0f + x4 * x4);
  }
  return w;
}

}  // namespace fx

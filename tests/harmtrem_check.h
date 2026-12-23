// Shared measurements for the harmonic tremolo tests (harmtrem_*).
//
// The test signal is a low tone (100 Hz) plus a high tone (3 kHz). A
// harmonic tremolo should make their levels move in OPPOSITE directions.
// BandEnvelopes() measures each tone's amplitude in 5 ms windows by
// correlating with a sine and cosine at that frequency (a one-bin DFT).
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

#include "fx/dsp.h"
#include "signals.h"

namespace harmtrem_check {

constexpr float kLowHz = 100.0f, kHighHz = 3000.0f;

inline host::Audio TwoTones(float seconds, float amp = 0.25f) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i) {
    const float t = float(i) / a.sample_rate;
    a.left[i] = amp * (std::sin(fx::kTwoPi * kLowHz * t) + std::sin(fx::kTwoPi * kHighHz * t));
  }
  a.right = a.left;
  return a;
}

// Amplitude of a tone at `hz`, measured every 10 ms (so envelopes of
// different tones line up in time). Each window holds a whole number of
// the tone's periods, so a steady tone measures the same in every window.
inline std::vector<float> Envelope(const std::vector<float>& x, float hz,
                                   size_t from, float sr = 48000.0f) {
  const float periods = std::fmax(1.0f, std::round(0.010f * hz));
  const size_t w = size_t(std::lround(periods * sr / hz));
  std::vector<float> env;
  const size_t hop = size_t(0.010f * sr);
  for (size_t s = from; s + std::max(w, hop) <= x.size(); s += hop) {
    double re = 0, im = 0;
    for (size_t i = 0; i < w; ++i) {
      const double ph = 2.0 * 3.14159265358979 * hz * double(s + i) / sr;
      re += x[s + i] * std::cos(ph);
      im += x[s + i] * std::sin(ph);
    }
    env.push_back(float(2.0 * std::sqrt(re * re + im * im) / w));
  }
  return env;
}

inline float Correlation(const std::vector<float>& a, const std::vector<float>& b) {
  // Envelopes of different tones can differ by one window, because their
  // window lengths differ. Compare only the part both have: reading past the
  // shorter one picks up whatever was in memory, and the test then passes or
  // fails by luck.
  const size_t n = std::min(a.size(), b.size());
  if (n == 0) return 0.0f;
  double ma = 0, mb = 0;
  for (size_t i = 0; i < n; ++i) ma += a[i], mb += b[i];
  ma /= n, mb /= n;
  double sab = 0, saa = 0, sbb = 0;
  for (size_t i = 0; i < n; ++i) {
    sab += (a[i] - ma) * (b[i] - mb);
    saa += (a[i] - ma) * (a[i] - ma);
    sbb += (b[i] - mb) * (b[i] - mb);
  }
  return float(sab / std::sqrt(saa * sbb + 1e-30));
}

// Peak-to-trough ratio of an envelope, in dB.
inline float SwingDb(const std::vector<float>& e) {
  float lo = 1e9f, hi = 0.0f;
  for (float v : e) lo = std::fmin(lo, v), hi = std::fmax(hi, v);
  return 20.0f * std::log10(hi / std::fmax(lo, 1e-6f));
}

}  // namespace harmtrem_check

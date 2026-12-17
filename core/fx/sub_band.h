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

namespace fx {

// "Bass voicing" for the octave downs, applied after octaving (to the
// sub's output). Measured on the test recording, the sub's energy peaks
// at 50-63 Hz (the low E and A strings' subs, 41-55 Hz) and falls to
// -15..-22 dB at 400-800 Hz, while a bass guitar in a mix peaks around
// 80-150 Hz and keeps its 500 Hz-1 kHz "definition" only ~6-12 dB below
// that. This curve moves the sub towards the bass shape:
//   high-pass 45 Hz (12 dB/octave)   sub-bass rumble, no pitch, eats headroom
//   -4 dB at 58 Hz (Q 1)             the boom: low E/A subs pile up here
//   +2 dB at 110 Hz (Q 1)            body, where a bass "sits"
//   +6 dB at 500 Hz (Q 0.8)          definition: note edges, pitch clarity
// Net: -5 dB at 50 Hz, +1..+2 dB at 100-200 Hz, +5..+6 dB at 400-630 Hz.
// The same curve is used as biquads (time domain, Terrarium) and as a
// per-bin gain (FFT versions, via Magnitude()).
class SubVoicing {
 public:
  void Init(float fs) {
    fs_ = fs;
    HighPass(s_[0], 45.0f, 0.707f);
    Peak(s_[1], 58.0f, -4.0f, 1.0f);
    Peak(s_[2], 110.0f, 2.0f, 1.0f);
    Peak(s_[3], 500.0f, 6.0f, 0.8f);
    Reset();
  }
  void Reset() {
    for (auto& s : s_) s.z1 = s.z2 = 0.0f;
  }
  float Process(float x) {
    for (auto& s : s_) {
      const float y = s.b0 * x + s.z1;
      s.z1 = s.b1 * x - s.a1 * y + s.z2;
      s.z2 = s.b2 * x - s.a2 * y;
      x = y;
    }
    return x;
  }
  // |H(f)| of the whole curve (not real-time cheap: call when tabulating).
  float Magnitude(float hz) const {
    const double w = 2.0 * 3.14159265358979323846 * hz / fs_;
    const double c1 = std::cos(w), s1 = -std::sin(w), c2 = std::cos(2 * w), s2 = -std::sin(2 * w);
    double m = 1.0;
    for (const auto& s : s_) {
      const double nr = s.b0 + s.b1 * c1 + s.b2 * c2, ni = s.b1 * s1 + s.b2 * s2;
      const double dr = 1.0 + s.a1 * c1 + s.a2 * c2, di = s.a1 * s1 + s.a2 * s2;
      m *= std::sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
    }
    return float(m);
  }

 private:
  struct Sec {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  };
  void Set(Sec& s, double b0, double b1, double b2, double a0, double a1, double a2) {
    s.b0 = float(b0 / a0), s.b1 = float(b1 / a0), s.b2 = float(b2 / a0);
    s.a1 = float(a1 / a0), s.a2 = float(a2 / a0);
  }
  // Audio EQ Cookbook high-pass and peaking EQ.
  void HighPass(Sec& s, double f0, double q) {
    const double w = 2.0 * 3.14159265358979323846 * f0 / fs_, al = std::sin(w) / (2 * q),
                 c = std::cos(w);
    Set(s, (1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
  }
  void Peak(Sec& s, double f0, double db, double q) {
    const double a = std::pow(10.0, db / 40.0), w = 2.0 * 3.14159265358979323846 * f0 / fs_;
    const double al = std::sin(w) / (2 * q), c = std::cos(w);
    Set(s, 1 + al * a, -2 * c, 1 - al * a, 1 + al / a, -2 * c, 1 - al / a);
  }
  Sec s_[4];
  float fs_ = 8000.0f;
};

}  // namespace fx

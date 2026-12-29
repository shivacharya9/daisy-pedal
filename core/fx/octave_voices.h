// octave_voices.h: one, one-and-a-half and two octaves up, for the shimmer.
//
// This is the pedal's octave (effects/octave, from Steven Schulteis's
// Terrarium Poly Octave, github.com/schult/terrarium-poly-octave, MIT
// licence, (c) 2024 Steven Schulteis) reduced to what a shimmer needs: the
// 80-band filter bank and the "up" voices.
//
// Each band is so narrow that it holds about one partial, as an arrow
// y = |y| e^(i phi) turning at that partial's pitch. Multiplying an arrow
// by itself adds the angles, so with the length kept at |y|:
//     y^2 / |y|     turns 2x as fast: an octave up
//     y^3 / |y|^2   3x: an octave and a fifth up
//     y^4 / |y|^3   4x: two octaves up
// Whole multiples only: a plain fifth (1.5x) would need a square root,
// whose sign is ambiguous, and three times the pitch gives the same note
// name an octave higher anyway.
//
// WHY NOT AN ORDINARY PITCH SHIFTER? The classic shimmer (Eno and Lanois,
// 1980s) used one that replays short grains of sound faster and crossfades
// between them. Every crossfade is a small phase jump, so each note gets a
// halo of side tones, and inside a feedback loop the halo is shifted and
// spread again on each lap. That haze is part of the classic sound (see
// grain_shift.h for that version); this one keeps chords clear.
//
// Runs at 8 kHz inside, 48 kHz outside. Input used: 60 Hz to 1.7 kHz.
#pragma once
#include <cmath>

#include "fx/dsp.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/resample6.h"
#include "fx/smooth.h"
#include "fx/upsample6_wide.h"

namespace fx {

class OctaveVoices {
 public:
  static constexpr int kBands = 80;

  // Not real-time safe (uses cos/sin/pow).
  void Init(float sample_rate) {
    const float fs = sample_rate / Resample6::kFactor;
    rs_.Reset();
    wide_.Reset();
    phase_ = 0;
    for (int n = 0; n < kBands; ++n) {
      const float f = Hz(n), a = Hz(n + 1) - f, b = f - Hz(n - 1);
      band_[n].Design(f, fs, 2.0f * a * b / (a + b));
      // Outputs must stay below the 4 kHz limit of the 8 kHz rate, so the
      // higher voices use less of the input: to about 1.15 and 0.8 kHz.
      w3_[n] = RollOff(f, 1050.0f, 1250.0f);
      w4_[n] = RollOff(f, 750.0f, 920.0f);
    }
    for (auto& l : level_) l.Init(fs, 30.0f, 0.0f);
  }
  // Levels of the octave, octave + fifth, and two-octave voices.
  void SetLevels(float up2, float up3, float up4) {
    level_[0].SetTarget(up2);
    level_[1].SetTarget(up3);
    level_[2].SetTarget(up4);
  }
  // One 48 kHz sample in and out.
  float Process(float x) {
    const float out = wide_.Output(phase_);
    if (rs_.PushInput(x)) {
      wide_.Push(Step(rs_.Low()));
      phase_ = 0;
    } else if (phase_ < 5) {
      ++phase_;
    }
    return out;
  }

 private:
  static float Hz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float RollOff(float f, float from, float to) { return Clamp((to - f) / (to - from), 0.0f, 1.0f); }

  // A complex 2-pole band-pass; TerrariumUp explains the design.
  struct Band {
    float d0 = 0.0f;
    Complex d1, d2, c1, c2, s1, s2;
    void Design(float center, float fs, float bw) {
      const float w0 = kPi * bw / fs, cw = std::cos(w0), sw = std::sin(w0);
      const float a0 = 1.0f + 0.70710678f * sw;
      // 1 - cos(w0) written as 2 sin^2(w0/2): w0 is tiny for the lowest
      // bands, and the plain subtraction would lose most of its digits.
      const float half = std::sin(0.5f * w0), g = half * half / a0;
      const float w1 = kTwoPi * center / fs;
      const Complex e1 = {std::cos(w1), std::sin(w1)}, e2 = e1 * e1;
      d0 = g;
      d1 = (2.0f * g) * e1;
      d2 = g * e2;
      c1 = (-2.0f * cw / a0) * e1;
      c2 = ((1.0f - 0.70710678f * sw) / a0) * e2;
      s1 = s2 = {};
    }
    Complex Update(float x) {
      const Complex y = s2 + Complex{d0 * x, 0.0f};
      s2 = s1 + x * d1 - c1 * y;
      s1 = x * d2 - c2 * y;
      return y;
    }
  };

  float Step(float x) {
    const float l2 = level_[0].Next(), l3 = level_[1].Next(), l4 = level_[2].Next();
    float sum = 0.0f;
    for (int n = 0; n < kBands; ++n) {
      const Complex y = band_[n].Update(x);
      const float m2 = Norm2(y);
      if (m2 < 1e-20f) {
        // Quiet: let the filter's memory reach exact zero.
        if (Norm2(band_[n].s1) + Norm2(band_[n].s2) < 1e-20f) band_[n].s1 = band_[n].s2 = {};
        continue;
      }
      const Complex u = FastRsqrt(m2) * y;  // unit arrow
      const Complex y2 = y * u;
      sum += l2 * y2.re;
      const float w3 = l3 * w3_[n], w4 = l4 * w4_[n];
      if (w3 + w4 == 0.0f) continue;
      const Complex y3 = y2 * u;
      sum += w3 * y3.re + w4 * (y3.re * u.re - y3.im * u.im);
    }
    return FlushDenormal(sum);
  }

  Band band_[kBands];
  float w3_[kBands] = {}, w4_[kBands] = {};
  Smoothed level_[3];
  Resample6 rs_;
  Upsample6Wide wide_;
  int phase_ = 0;
};

}  // namespace fx

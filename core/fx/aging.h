// aging.h: make a signal sound like an old recording. Stereo in and out.
//
//   - Vintage EQ: a band-pass like an old record or a small radio: no deep
//     lows (120 Hz, 12 dB/octave), no air (3.5 kHz, 24 dB/octave, with a
//     small resonance), and a little push around 1.2 kHz where those
//     playback chains were most efficient.
//   - Hiss: tape-like noise. White noise (every frequency equally) shaped
//     by a gentle high-pass and low-pass, so it sits at 1-9 kHz where tape
//     hiss lives, at about -60 dB below full scale: audible in quiet
//     passages, buried under playing. Left and right get independent
//     noise, as two tape tracks would.
// Each part fades in and out over ~30 ms when switched.
#pragma once
#include <cmath>
#include <cstdint>

#include "fx/biquad.h"
#include "fx/smooth.h"

namespace fx {

class Aging {
 public:
  enum Mode { kVintageEq = 0, kNormal = 1, kHiss = 2 };

  void Init(float sample_rate) {
    sr_ = sample_rate;
    static constexpr EqStage kVintage[] = {
        {Biquad::kHighPass, 120.0f, 0.0f, 0.7071f},
        {Biquad::kPeak, 1200.0f, 3.0f, 0.7f},
        {Biquad::kLowPass, 3500.0f, 0.0f, 0.9f},
        {Biquad::kLowPass, 3500.0f, 0.0f, 0.6f},
    };
    for (auto& e : eq_) {
      e.Set(kVintage, 4, sr_, 0.5f);
      e.Reset();
    }
    eq_mix_.Init(sr_, 30.0f, 0.0f);
    hiss_.Init(sr_, 30.0f, 0.0f);
    hp_a_ = std::exp(-6.28318531f * 1000.0f / sr_);
    lp_a_ = 1.0f - std::exp(-6.28318531f * 9000.0f / sr_);
    for (auto& n : noise_) n = {};
    seed_[0] = 0x12345678u;
    seed_[1] = 0x9abcdef1u;
  }
  void SetMode(int mode) {
    eq_mix_.SetTarget(mode == kVintageEq ? 1.0f : 0.0f);
    hiss_.SetTarget(mode == kHiss ? kHissGain : 0.0f);
  }
  void Snap() {
    eq_mix_.Snap(eq_mix_.Target());
    hiss_.Snap(hiss_.Target());
  }

  void Process(float& l, float& r) {
    const float e = eq_mix_.Next(), h = hiss_.Next();
    if (e > 0.0f || eq_mix_.Target() > 0.0f) {
      l += e * (eq_[0].Process(l) - l);
      r += e * (eq_[1].Process(r) - r);
    }
    if (h > 0.0f) {
      l += h * Noise(0);
      r += h * Noise(1);
    }
  }

 private:
  struct NoiseState {
    float hp_in = 0.0f, hp = 0.0f, lp = 0.0f;
  };
  // Uniform white noise in [-1, 1) from a 32-bit LCG (Numerical Recipes),
  // then one-pole high-pass (1 kHz) and low-pass (9 kHz).
  float Noise(int ch) {
    seed_[ch] = seed_[ch] * 1664525u + 1013904223u;
    const float w = float(int32_t(seed_[ch])) * (1.0f / 2147483648.0f);
    NoiseState& n = noise_[ch];
    n.hp = hp_a_ * (n.hp + w - n.hp_in);
    n.hp_in = w;
    n.lp += lp_a_ * (n.hp - n.lp);
    return n.lp;
  }

  // The shaped noise has an RMS of about 0.35; this puts the hiss near
  // -60 dBFS RMS.
  static constexpr float kHissGain = 0.0026f;

  float sr_ = 48000.0f, hp_a_ = 0.9f, lp_a_ = 0.5f;
  EqChain eq_[2];
  Smoothed eq_mix_, hiss_;
  NoiseState noise_[2];
  uint32_t seed_[2] = {1u, 2u};
};

}  // namespace fx

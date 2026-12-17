// doubler.h: a doubling chorus, mono in, stereo out.
//
// "Doubling" imitates a part played twice and panned apart: two copies of
// the signal, each delayed by a slightly different 15-25 ms (long enough
// to read as a second player, short enough not to be an echo), with the
// delay drifting slowly so their timing and pitch never quite match a
// real second take. A classic chorus uses one short (~7 ms) copy and a
// regular LFO; here each copy drifts with two slow, unrelated sines,
// which sounds less like a wobble and more like a person.
// Left = original + copy 1, right = original + copy 2: the copies are
// different, so the image spreads into stereo while the original stays
// in the centre.
#pragma once
#include <cmath>

#include "fx/mod_delay.h"
#include "fx/smooth.h"

namespace fx {

class Doubler {
 public:
  void Init(float sample_rate) {
    sr_ = sample_rate;
    line_.Reset();
    for (int i = 0; i < 4; ++i) lfo_[i].Reset(1.3f * float(i));
    for (int i = 0; i < 4; ++i) lfo_[i].SetRate(kLfoHz[i], sr_);
    mix_.Init(sr_, 20.0f, 0.5f);
    ms_ = 0.001f * sr_;
  }
  // Empty the delay line (before fading in after being off).
  void Clear() { line_.Reset(); }
  // 0 = original only, 1 = both copies as loud as the original and
  // drifting the most.
  void SetIntensity(float k) { mix_.SetTarget(k); }
  void SnapIntensity() { mix_.Snap(mix_.Target()); }

  void Process(float x, float& out_l, float& out_r) {
    line_.Write(x);
    for (auto& l : lfo_) l.Step();
    const float k = mix_.Next();
    const float drift = 0.5f + 0.5f * k;  // drift deepens with intensity
    const float m1 = 0.7f * lfo_[0].Sin() + 0.3f * lfo_[1].Sin();
    const float m2 = 0.7f * lfo_[2].Sin() + 0.3f * lfo_[3].Sin();
    const float v1 = line_.Read(ms_ * (kDelay1Ms + drift * kDrift1Ms * m1));
    const float v2 = line_.Read(ms_ * (kDelay2Ms + drift * kDrift2Ms * m2));
    // Keep the loudness about constant as the copies come in: the copies
    // are uncorrelated with the original, so powers add.
    const float norm = 1.0f / std::sqrt(1.0f + k * k);
    out_l = norm * (x + k * v1);
    out_r = norm * (x + k * v2);
  }

 private:
  static constexpr float kDelay1Ms = 16.0f, kDelay2Ms = 23.0f;
  static constexpr float kDrift1Ms = 1.2f, kDrift2Ms = 1.6f;
  static constexpr float kLfoHz[4] = {0.31f, 0.83f, 0.27f, 0.61f};

  float sr_ = 48000.0f, ms_ = 48.0f;
  ModDelay<2048> line_;  // 42 ms at 48 kHz
  Rotor lfo_[4];
  Smoothed mix_;
};

}  // namespace fx

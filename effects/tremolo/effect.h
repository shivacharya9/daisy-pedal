// Tremolo: the volume goes up and down, driven by a low-frequency
// oscillator (LFO).
//
//   gain(t) = 1 - depth * lfo(t)     with lfo in [0, 1]
//   out     = in * gain(t)
//
// Gain never exceeds 1, so this effect can never clip.
// Toggle 2 "pan" mode drives the right channel with the opposite LFO phase,
// so the sound bounces between speakers when using stereo outputs.
#pragma once
#include <cmath>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"

namespace fx::tremolo {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "tremolo",
        "LFO volume modulation with three shapes and stereo pan mode.",
        {"Rate (0.5 to 15 Hz)", "Depth (0 to 100%)", nullptr, nullptr,
         nullptr, nullptr},
        {"Shape: up=sine mid=triangle down=square",
         "Stereo: up=mono down=pan", nullptr},
        nullptr,
        0.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    rate_hz_.Init(sr_, 50.0f, 4.0f);
    depth_.Init(sr_, 20.0f, 0.5f);
    phase_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    rate_hz_.SetTarget(MapExp(c.knob[0], 0.5f, 15.0f));
    depth_.SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    shape_ = c.toggle[0];
    pan_ = c.toggle[1] == Toggle::Down;
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float depth = depth_.Next();
      phase_ += rate_hz_.Next() / sr_;
      if (phase_ >= 1.0f) phase_ -= 1.0f;

      const float lfo_l = Lfo(phase_);
      float lfo_r = lfo_l;
      if (pan_) {
        float p = phase_ + 0.5f;
        if (p >= 1.0f) p -= 1.0f;
        lfo_r = Lfo(p);
      }
      out_l[i] = in_l[i] * (1.0f - depth * lfo_l);
      out_r[i] = in_r[i] * (1.0f - depth * lfo_r);
    }
  }

 private:
  // Returns a unipolar LFO value in [0, 1] for phase in [0, 1).
  float Lfo(float phase) const {
    switch (shape_) {
      case Toggle::Up:  // sine
        return 0.5f - 0.5f * std::cos(kTwoPi * phase);
      case Toggle::Middle:  // triangle
        return phase < 0.5f ? 2.0f * phase : 2.0f - 2.0f * phase;
      case Toggle::Down:  // "square" with rounded edges so it doesn't click
      default: {
        const float s = FastTanh(4.0f * std::sin(kTwoPi * phase));
        return 0.5f + 0.5f * s;
      }
    }
  }

  float sr_ = 48000.0f;
  Smoothed rate_hz_, depth_;
  float phase_ = 0.0f;
  Toggle shape_ = Toggle::Up;
  bool pan_ = false;
};

}  // namespace fx::tremolo

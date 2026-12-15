// __NAME__: <one line on what this effect does>
//
// Signal flow:
//   in -> ... -> out
#pragma once
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"

namespace fx::__NAME__ {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "__NAME__",
        "TODO: one-line summary",
        {"Level (silent to unity)", nullptr, nullptr, nullptr, nullptr, nullptr},
        {nullptr, nullptr, nullptr},
        nullptr,  // footswitch 1
        0.0f,     // tail_seconds
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    level_.Init(sr_, 20.0f, 1.0f);
  }

  void SetControls(const Controls& c) override {
    level_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float level = level_.Next();
      out_l[i] = in_l[i] * level;
      out_r[i] = in_r[i] * level;
    }
  }

 private:
  float sr_ = 48000.0f;
  Smoothed level_;
};

}  // namespace fx::__NAME__

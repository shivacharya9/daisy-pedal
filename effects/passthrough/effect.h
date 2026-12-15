// Passthrough: output = input. The "hello world" of the framework, and a
// handy first flash to confirm audio wiring and levels on new hardware.
#pragma once
#include "fx/effect.h"

namespace fx::passthrough {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "passthrough",
        "Copies input to output unchanged.",
        {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr},
        {nullptr, nullptr, nullptr},
        nullptr,
        0.0f,
    };
    return info;
  }

  void Init(float /*sample_rate*/) override {}
  void SetControls(const Controls& /*c*/) override {}

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      out_l[i] = in_l[i];
      out_r[i] = in_r[i];
    }
  }
};

}  // namespace fx::passthrough

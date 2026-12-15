// Click-free bypass: crossfades between the dry input and the effect output
// over ~10 ms whenever bypass is toggled. Used by firmware/main.cpp so that
// individual effects never have to think about bypass.
#pragma once
#include <cstddef>

#include "fx/smooth.h"

namespace fx {

class BypassFader {
 public:
  void Init(float sample_rate, bool bypassed) {
    mix_.Init(sample_rate, 3.0f, bypassed ? 0.0f : 1.0f);
    bypassed_ = bypassed;
  }
  void Set(bool bypassed) {
    bypassed_ = bypassed;
    mix_.SetTarget(bypassed ? 0.0f : 1.0f);
  }
  bool Bypassed() const { return bypassed_; }

  // out = dry * (1 - mix) + wet * mix. `wet` is updated in place.
  void Apply(const float* dry_l, const float* dry_r, float* wet_l,
             float* wet_r, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      const float m = mix_.Next();
      wet_l[i] = dry_l[i] + m * (wet_l[i] - dry_l[i]);
      wet_r[i] = dry_r[i] + m * (wet_r[i] - dry_r[i]);
    }
  }

 private:
  Smoothed mix_;
  bool bypassed_ = true;
};

}  // namespace fx

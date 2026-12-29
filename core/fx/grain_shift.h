// grain_shift.h: the classic pitch shifter of 1970s-80s harmonizers, for the
// shimmer's vintage voice.
//
// Record into a ring buffer and read it back faster. The faster read point
// catches up with "now", so it must keep jumping back; two read points take
// turns, one fading out as it runs out of road while the other fades in.
// Each jump lands at a random spot (Sean Costello's advice for shimmers:
// jumps at a fixed rate would be heard as a buzz at that rate, while random
// ones spread into a soft noise around each note).
#pragma once
#include <cmath>
#include <cstdint>

#include "fx/dsp.h"

namespace fx {

class GrainShift {
 public:
  static constexpr int kRing = 8192;  // floats of memory needed (at 24 kHz, 340 ms)

  // Reads `buf`, which the owner writes (see Read's `w`).
  void Init(const float* buf) {
    buf_ = buf;
    for (int h = 0; h < 2; ++h) head_[h] = {0.5f * float(h), 100.0f, 0.0f};
  }
  // ratio: 2 = an octave up. A new ratio takes effect grain by grain.
  void SetRatio(float ratio) { ratio_ = ratio; }

  // w = index of the newest sample in the ring.
  float Process(int w) {
    float y = 0.0f;
    for (Head& h : head_) {
      h.age += 1.0f / float(kGrain);
      if (h.age >= 1.0f) {
        h.age -= 1.0f;
        rng_ = rng_ * 1664525u + 1013904223u;
        const float random = float(rng_ >> 8) * (1.0f / 16777216.0f);
        h.speed = ratio_ - 1.0f;
        h.delay = 4.0f + h.speed * float(kGrain) + 1400.0f * random;
      }
      const int i = int(h.delay);
      const float f = h.delay - float(i);
      const float a = buf_[(w - i) & (kRing - 1)], b = buf_[(w - i - 1) & (kRing - 1)];
      // Fade shape 4t(1-t): a parabola close to a half sine, so the two
      // heads together keep about the same power throughout.
      y += 4.0f * h.age * (1.0f - h.age) * (a + f * (b - a));
      h.delay -= h.speed;
    }
    return y;
  }

 private:
  static constexpr int kGrain = 1500;  // 62 ms
  struct Head {
    float age, delay, speed;
  };
  const float* buf_ = nullptr;
  Head head_[2] = {};
  float ratio_ = 2.0f;
  uint32_t rng_ = 1;
};

}  // namespace fx

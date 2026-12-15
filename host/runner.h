// Runs an effect over a whole buffer exactly the way the pedal does:
// block by block, SetControls() then Process() for each block.
#pragma once
#include <algorithm>
#include <functional>

#include "fx/effect.h"
#include "wav.h"

namespace host {

// Called before every block with the block's start time in seconds; lets a
// caller automate controls (knob sweeps, footswitch taps) over time.
using ControlFn = std::function<void(double t, fx::Controls& c)>;

inline Audio RunEffect(fx::EffectBase& fx, const Audio& in, fx::Controls c,
                       size_t block = 48, ControlFn automate = nullptr) {
  Audio out;
  out.sample_rate = in.sample_rate;
  out.left.resize(in.frames());
  out.right.resize(in.frames());
  for (size_t pos = 0; pos < in.frames(); pos += block) {
    const size_t n = std::min(block, in.frames() - pos);
    fx::Controls cb = c;
    if (automate) automate(double(pos) / in.sample_rate, cb);
    fx.SetControls(cb);
    fx.Process(&in.left[pos], &in.right[pos], &out.left[pos], &out.right[pos], n);
  }
  return out;
}

}  // namespace host

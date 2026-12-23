// EffectBase: the one interface every effect implements.
//
// Lifecycle (identical on the pedal and on the desktop):
//   1. Init(sample_rate)          once, before audio starts
//   2. per audio block (e.g. 48 samples = 1 ms at 48 kHz):
//        SetControls(controls)    read knobs, set smoothing *targets*
//        Process(...)             produce audio, advance smoothers per sample
//
// Rules for Process() (it runs inside the audio interrupt):
//   - no heap allocation, no locks, no printf, no unbounded loops
//   - in and out buffers may alias (in == out is allowed)
#pragma once
#include <cstddef>

#include "fx/controls.h"

namespace fx {

// Human-readable description of the control layout. nullptr = unused.
// The host tools print this, the tests use it to decide which controls to
// exercise, and reviewers read it to check the code matches the panel.
struct EffectInfo {
  const char* name;
  const char* summary;
  const char* knobs[kNumKnobs];
  const char* toggles[kNumToggles];  // e.g. "Shape: up=sine mid=tri down=square"
  const char* footswitch1;
  // Longest time the effect keeps sounding after input stops, at default
  // knob settings. Used by tests to check that tails decay to silence.
  float tail_seconds;
};

class EffectBase {
 public:
  virtual ~EffectBase() = default;
  virtual const EffectInfo& Info() const = 0;
  virtual void Init(float sample_rate) = 0;
  virtual void SetControls(const Controls& c) = 0;
  virtual void Process(const float* in_l, const float* in_r, float* out_l,
                       float* out_r, size_t n) = 0;
  // Brightness of LED 1, 0..1. By default it lights while footswitch 1 is
  // down; effects with a tempo or a looper can show that instead.
  virtual float Led1(bool fs1_held) const { return fs1_held ? 1.0f : 0.0f; }
};

}  // namespace fx

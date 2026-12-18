// Parameter smoothing: avoid "zipper noise" and clicks.
//
// Knobs are read once per block (~1 kHz) and the ADC is a bit noisy. If an
// effect used those values directly, every jump would be audible as a click
// or a buzzy "zipper". Instead, SetControls() sets a smoother's target and
// Process() calls Next() every sample to glide there.
#pragma once
#include <cmath>

namespace fx {

// Exponential glide: reaches ~63% of a change after `time_ms`, ~99% after
// 5x that. 10-30 ms suits gains and filter cutoffs.
class Smoothed {
 public:
  void Init(float sample_rate, float time_ms, float initial = 0.0f) {
    coeff_ = 1.0f - std::exp(-1.0f / (0.001f * time_ms * sample_rate));
    value_ = target_ = initial;
  }
  void SetTarget(float t) { target_ = t; }
  void Snap(float v) { value_ = target_ = v; }
  float Next() {
    const float d = target_ - value_;
    // Gliding toward 0 would otherwise shrink forever into denormal
    // numbers, which are very slow on desktop CPUs. Land once we're there.
    if (std::fabs(d) < 1e-12f) return value_ = target_;
    return value_ += coeff_ * d;
  }
  float Value() const { return value_; }
  float Target() const { return target_; }

 private:
  float coeff_ = 1.0f;
  float value_ = 0.0f;
  float target_ = 0.0f;
};

// Constant-rate glide: moves at most `units_per_second`. Good for delay
// time, where the glide speed sets how far the pitch bends while it moves.
class Slewed {
 public:
  void Init(float sample_rate, float units_per_second, float initial = 0.0f) {
    step_ = units_per_second / sample_rate;
    value_ = target_ = initial;
  }
  void SetTarget(float t) { target_ = t; }
  void Snap(float v) { value_ = target_ = v; }
  float Next() {
    const float d = target_ - value_;
    if (d > step_) value_ += step_;
    else if (d < -step_) value_ -= step_;
    else value_ = target_;
    return value_;
  }
  float Value() const { return value_; }

 private:
  float step_ = 1.0f;
  float value_ = 0.0f;
  float target_ = 0.0f;
};

}  // namespace fx

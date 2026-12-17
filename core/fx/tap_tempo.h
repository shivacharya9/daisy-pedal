// TapTempo: turns footswitch-1 taps into an LFO rate.
//
// The time between two taps is one LFO cycle. A third tap that lands close
// to the same interval is averaged in, so a slightly uneven foot still gives
// a steady rate. Turning the rate knob again (by more than a small dead
// band, so ADC noise doesn't count) hands control back to the knob, the way
// most tap-tempo pedals behave.
//
// Usage:  SetControls(): tap_.Tap(c.fs1_pressed, c.knob[0]);
//         Process():     tap_.Tick(n);   // count samples since the last tap
//         rate = tap_.Active() ? tap_.RateHz() : knob_rate;
#pragma once
#include <cmath>
#include <cstddef>

namespace fx {

class TapTempo {
 public:
  void Init(float sample_rate) {
    sr_ = sample_rate;
    since_ = 1e9f;
    active_ = false;
  }

  void Tap(bool pressed, float rate_knob) {
    if (pressed) {
      const float dt = since_ / sr_;
      if (dt >= kMinSeconds && dt <= kMaxSeconds) {
        const bool steady = active_ && std::fabs(dt - period_) < 0.2f * period_;
        period_ = steady ? 0.5f * (period_ + dt) : dt;
        active_ = true;
        knob_at_tap_ = rate_knob;
      }
      since_ = 0.0f;
    }
    if (active_ && std::fabs(rate_knob - knob_at_tap_) > kKnobDeadBand) active_ = false;
  }

  void Tick(size_t n) {
    if (since_ < 1e9f) since_ += float(n);
  }

  bool Active() const { return active_; }
  float RateHz() const { return 1.0f / period_; }

 private:
  static constexpr float kMinSeconds = 0.06f;  // fastest: ~16 Hz
  static constexpr float kMaxSeconds = 3.0f;   // slowest: 0.33 Hz
  static constexpr float kKnobDeadBand = 0.05f;
  float sr_ = 48000.0f;
  float since_ = 1e9f;  // samples since the last tap
  float period_ = 0.25f;
  float knob_at_tap_ = 0.0f;
  bool active_ = false;
};

}  // namespace fx

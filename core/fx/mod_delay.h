// mod_delay.h: a short delay line read at a fractional, moving position.
//
// Chorus, flanger, vibrato and Leslie Doppler all work the same way: write
// the signal into a ring buffer, and read it back a little in the past,
// moving the read point smoothly. While the delay is getting longer the
// read point falls behind the write point and the pitch drops; while it is
// getting shorter, the pitch rises. That pitch wobble IS the effect.
//
// The read point lands between samples, so we interpolate. Linear
// interpolation is a low-pass whose depth changes with the fractional
// position: on a moving delay that becomes a faint high-frequency "swish".
// 4-point Hermite (cubic) interpolation stays flat to well above guitar
// range, for a few more multiplies.
#pragma once
#include <cmath>
#include <cstddef>

namespace fx {

// N must be a power of two. Max usable delay is N - 3 samples.
template <int N>
class ModDelay {
  static_assert((N & (N - 1)) == 0, "N must be a power of two");

 public:
  void Reset() {
    for (float& v : buf_) v = 0.0f;
    w_ = 0;
  }
  void Write(float x) {
    w_ = (w_ + 1) & (N - 1);
    buf_[w_] = x;
  }
  // The sample written `delay` samples ago (delay >= 1, fractional).
  float Read(float delay) const {
    const int i = int(delay);
    const float f = delay - float(i);
    const float xm1 = buf_[(w_ - i + 1) & (N - 1)];
    const float x0 = buf_[(w_ - i) & (N - 1)];
    const float x1 = buf_[(w_ - i - 1) & (N - 1)];
    const float x2 = buf_[(w_ - i - 2) & (N - 1)];
    // Hermite: passes through x0 and x1 with slopes from the neighbours.
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
  }

 private:
  float buf_[N] = {};
  int w_ = 0;
};

// A sine/cosine oscillator without trig per sample: a unit arrow turned by
// a fixed small rotation each sample (one complex multiply). Rounding would
// slowly change its length, so each step nudges it back to 1 (first-order
// Newton step on |z|^2 = 1).
class Rotor {
 public:
  void Reset(float phase = 0.0f) {
    c_ = std::cos(phase);
    s_ = std::sin(phase);
  }
  // Rotation per sample for `hz` at `sample_rate`. Call per block.
  void SetRate(float hz, float sample_rate) {
    const float w = 6.28318531f * hz / sample_rate;
    dc_ = std::cos(w);
    ds_ = std::sin(w);
  }
  void Step() {
    const float c = c_ * dc_ - s_ * ds_;
    const float s = c_ * ds_ + s_ * dc_;
    const float k = 1.5f - 0.5f * (c * c + s * s);
    c_ = k * c;
    s_ = k * s;
  }
  float Cos() const { return c_; }
  float Sin() const { return s_; }

 private:
  float c_ = 1.0f, s_ = 0.0f, dc_ = 1.0f, ds_ = 0.0f;
};

}  // namespace fx

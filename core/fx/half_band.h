// half_band.h: 48 kHz <-> 24 kHz conversion.
//
// A half-band FIR is a low-pass at a quarter of the sample rate. Every
// second coefficient is zero except the middle one (0.5), so 47 taps cost
// only 12 multiply pairs. Flat to 10.5 kHz, -58 dB at 14 kHz. Delay: 23
// samples at 48 kHz (0.5 ms) each way.
//
// (Same filter as effects/glitch/engine.h, which has its own copy. This one
// keeps two copies of each sample, so reads never wrap.)
#pragma once

namespace fx {

class HalfBand {
 public:
  void Reset() {
    for (float& v : x_) v = 0.0f;
    p_ = 0;
  }
  // Decimator: push every 48 kHz sample, call Down() after every second one.
  // Interpolator: push every 24 kHz sample, then read UpFirst(), UpSecond().
  void Push(float v) {
    p_ = p_ == 0 ? kLen - 1 : p_ - 1;
    x_[p_] = x_[p_ + kLen] = v;
  }
  float Down() const {
    const float* h = x_ + p_;  // h[0] newest
    float y = 0.5f * h[kMid];
    for (int i = 0; i < kPairs; ++i) y += kC[i] * (h[kMid - 2 * i - 1] + h[kMid + 2 * i + 1]);
    return y;
  }
  float UpFirst() const {
    const float* h = x_ + p_;
    float y = 0.0f;
    for (int i = 0; i < kPairs; ++i) y += kC[i] * (h[kPairs - 1 - i] + h[kPairs + i]);
    return 2.0f * y;
  }
  // Every second output is just the delayed input (the 0.5 tap).
  float UpSecond() const { return x_[p_ + kPairs - 1]; }

 private:
  static constexpr int kPairs = 12, kMid = 2 * kPairs - 1, kLen = 48;
  // Windowed sinc (Kaiser, beta 5.6), scaled so all taps sum to 1.
  static constexpr float kC[kPairs] = {0.31706926f,  -0.10201819f, 0.05699374f,  -0.03651234f,
                                       0.02447826f,  -0.01653325f, 0.01100418f,  -0.00709347f,
                                       0.00434977f,  -0.00247705f, 0.00125743f,  -0.00051834f};
  float x_[2 * kLen] = {};
  int p_ = 0;
};

}  // namespace fx

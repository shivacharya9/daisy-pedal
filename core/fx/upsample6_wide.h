// upsample6_wide.h: 8 kHz -> 48 kHz interpolation with a wide pass band
// (0 - 3.2 kHz flat, images above 4.8 kHz down >58 dB).
//
// The Terrarium resampler (resample6.h) passes only up to 1.8 kHz: fine for
// octaves of guitar fundamentals, but two octaves up of a 700 Hz note is
// 2.8 kHz. This one keeps nearly the whole 8 kHz band. Cost: 24 taps per
// 48 kHz sample (vs 11), 1.5 ms delay (72 samples at 48 kHz).
//
// How: insert 5 zeros after each 8 kHz sample (that makes 48 kHz with
// images of the spectrum around 8, 16, 24 kHz), then low-pass at 48 kHz.
// Since 5 of every 6 inputs are zero, each output only needs every 6th
// tap: 6 "polyphase" branches of 24 taps, one per output slot.
// Filter: 144-tap Kaiser (beta 7) windowed-sinc, cutoff 3.9 kHz, gain 6
// (to make up for the zeros). Designed with scipy.signal.firwin.
#pragma once

namespace fx {

class Upsample6Wide {
 public:
  void Reset() {
    for (float& v : hist_) v = 0.0f;
    pos_ = 0;
  }
  // Push one 8 kHz sample; then call Output(0..5) for the next 6 outputs.
  void Push(float x) {
    pos_ = (pos_ + kTaps - 1) % kTaps;
    hist_[pos_] = x;
    hist_[pos_ + kTaps] = x;  // mirrored copy: reads never wrap
  }
  float Output(int phase) const {
    const float* c = kCoef[phase];
    const float* h = hist_ + pos_;  // h[0] newest
    float acc = 0.0f;
    for (int k = 0; k < kTaps; ++k) acc += c[k] * h[k];
    return acc;
  }

 private:
  static constexpr int kTaps = 24;
  static constexpr float kCoef[6][kTaps] = {
    {-1.475361593e-04f, 6.504709712e-04f, -1.676521073e-03f, 3.447821011e-03f, -6.182202990e-03f, 1.007113415e-02f, -1.527848836e-02f, 2.199133362e-02f, -3.059815757e-02f, 4.225510247e-02f, -6.117288343e-02f, 1.116045462e-01f, 9.642830978e-01f, -5.028563666e-02f, 1.355454542e-02f, -1.626121396e-03f, -3.103466137e-03f, 4.632149799e-03f, -4.550908604e-03f, 3.713021505e-03f, -2.636345344e-03f, 1.629713632e-03f, -8.491900073e-04f, 3.385910249e-04f},
    {-2.181089227e-04f, 8.702156915e-04f, -2.235330939e-03f, 4.690480581e-03f, -8.684416936e-03f, 1.474158454e-02f, -2.351334276e-02f, 3.595990569e-02f, -5.390341440e-02f, 8.186149248e-02f, -1.351914590e-01f, 3.132004193e-01f, 8.811988962e-01f, -1.558745396e-01f, 7.199929334e-02f, -3.875531097e-02f, 2.137292401e-02f, -1.142659425e-02f, 5.684426855e-03f, -2.505305967e-03f, 8.941265386e-04f, -1.946239091e-04f, -2.831434205e-05f, 4.683998063e-05f},
    {-2.337716067e-04f, 8.759669731e-04f, -2.256774081e-03f, 4.827144421e-03f, -9.173612659e-03f, 1.605070608e-02f, -2.648219645e-02f, 4.206056531e-02f, -6.584425023e-02f, 1.054555422e-01f, -1.880272102e-01f, 5.288664009e-01f, 7.281500747e-01f, -1.998390187e-01f, 1.035942263e-01f, -6.126431306e-02f, 3.732713141e-02f, -2.245793749e-02f, 1.300080097e-02f, -7.083823849e-03f, 3.544084278e-03f, -1.571541197e-03f, 5.796439935e-04f, -1.517510869e-04f},
    {-1.517510869e-04f, 5.796439935e-04f, -1.571541197e-03f, 3.544084278e-03f, -7.083823849e-03f, 1.300080097e-02f, -2.245793749e-02f, 3.732713141e-02f, -6.126431306e-02f, 1.035942263e-01f, -1.998390187e-01f, 7.281500747e-01f, 5.288664009e-01f, -1.880272102e-01f, 1.054555422e-01f, -6.584425023e-02f, 4.206056531e-02f, -2.648219645e-02f, 1.605070608e-02f, -9.173612659e-03f, 4.827144421e-03f, -2.256774081e-03f, 8.759669731e-04f, -2.337716067e-04f},
    {4.683998063e-05f, -2.831434205e-05f, -1.946239091e-04f, 8.941265386e-04f, -2.505305967e-03f, 5.684426855e-03f, -1.142659425e-02f, 2.137292401e-02f, -3.875531097e-02f, 7.199929334e-02f, -1.558745396e-01f, 8.811988962e-01f, 3.132004193e-01f, -1.351914590e-01f, 8.186149248e-02f, -5.390341440e-02f, 3.595990569e-02f, -2.351334276e-02f, 1.474158454e-02f, -8.684416936e-03f, 4.690480581e-03f, -2.235330939e-03f, 8.702156915e-04f, -2.181089227e-04f},
    {3.385910249e-04f, -8.491900073e-04f, 1.629713632e-03f, -2.636345344e-03f, 3.713021505e-03f, -4.550908604e-03f, 4.632149799e-03f, -3.103466137e-03f, -1.626121396e-03f, 1.355454542e-02f, -5.028563666e-02f, 9.642830978e-01f, 1.116045462e-01f, -6.117288343e-02f, 4.225510247e-02f, -3.059815757e-02f, 2.199133362e-02f, -1.527848836e-02f, 1.007113415e-02f, -6.182202990e-03f, 3.447821011e-03f, -1.676521073e-03f, 6.504709712e-04f, -1.475361593e-04f},
  };
  float hist_[2 * kTaps] = {};
  int pos_ = 0;
};

}  // namespace fx

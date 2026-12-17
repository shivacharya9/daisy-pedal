// resample6.h: 48 kHz <-> 8 kHz resampling for effects that only need the
// guitar's fundamentals and low harmonics (pass band 0 - 1.8 kHz).
//
// The filters and their structure are from Steven Schulteis's Terrarium
// Poly Octave (github.com/schult/terrarium-poly-octave, MIT licence,
// (c) 2024 Steven Schulteis). Coefficients are copied verbatim.
//
// Down: 48k -> 16k (21-tap FIR) -> 8k (15-tap half-band).
// Up:   8k -> 16k (two 24/25-tap polyphase branches, gain 2)
//            -> 48k (three 11-tap polyphase branches, gain 3).
//
// Usage, one call per 48 kHz sample:
//   if (rs.PushInput(x)) { float y = Process8k(rs.Low()); rs.PushOutput(y); }
//   out = rs.Output();
// PushInput returns true on every 6th sample, when a new 8 kHz sample is
// ready. The 8 kHz result must be pushed in that same call; it comes out
// over the next 6 samples.
#pragma once
#include <cstddef>

namespace fx {

class Resample6 {
 public:
  static constexpr int kFactor = 6;

  void Reset() {
    dec1_.Reset();
    dec2_.Reset();
    int1_.Reset();
    int2_.Reset();
    for (float& v : out_) v = 0.0f;
    phase_ = 0;
    low_ = 0.0f;
  }

  // Feed one 48 kHz sample. True when Low() holds a new 8 kHz sample.
  bool PushInput(float x) {
    out_now_ = out_[phase_];  // the previous chunk's output for this slot
    dec1_.Push(x);
    const int p = phase_;
    if (++phase_ == kFactor) phase_ = 0;
    if (p == 2 || p == 5) dec2_.Push(Filter1Decim());
    if (p == 5) {
      low_ = Filter2Decim();
      return true;
    }
    return false;
  }
  float Low() const { return low_; }
  // The 8 kHz output for the sample just made available by PushInput.
  void PushOutput(float s) {
    int1_.Push(s);
    int2_.Push(Filter1aInterp());
    out_[0] = Filter2aInterp();
    out_[1] = Filter2bInterp();
    out_[2] = Filter2cInterp();
    int2_.Push(Filter1bInterp());
    out_[3] = Filter2aInterp();
    out_[4] = Filter2bInterp();
    out_[5] = Filter2cInterp();
  }
  // The 48 kHz output that goes with the last PushInput.
  float Output() const { return out_now_; }

 private:
  // Newest-first histories, as the original's ring buffers: View()[0] is
  // the latest sample, and the filters read View()[offset + i] exactly as
  // it does. Each sample is written twice, N apart ("mirrored" ring), so
  // the N samples from the newest back are always contiguous and a push
  // is two stores. (v14 shifted the whole array on every push; on the
  // Seed3 that became a byte-by-byte memmove in the small C library,
  // ~15% of octave_organ's instructions.)
  template <int N>
  struct History {
    float d[2 * N] = {};
    int p = 0;
    void Reset() {
      for (float& v : d) v = 0.0f;
      p = 0;
    }
    void Push(float x) {
      p = p == 0 ? N - 1 : p - 1;
      d[p] = d[p + N] = x;
    }
    const float* View() const { return d + p; }
  };

  // 48 kHz, 0-1800 Hz pass band (3 dB ripple), 8 kHz+ stop band (-80 dB).
  float Filter1Decim() const {
    const float* b = dec1_.View() + (32 - 21);
    return 0.000066177472224418f * (b[0] + b[20]) + 0.0009613901552378511f * (b[1] + b[19]) +
           0.003835090815380887f * (b[2] + b[18]) + 0.010496532623165526f * (b[3] + b[17]) +
           0.02272703591356282f * (b[4] + b[16]) + 0.041464390530886956f * (b[5] + b[15]) +
           0.06591039391505207f * (b[6] + b[14]) + 0.09309984953947406f * (b[7] + b[13]) +
           0.11829177835273737f * (b[8] + b[12]) + 0.13620590247679107f * (b[9] + b[11]) +
           0.14270010010002276f * b[10];
  }
  // Half-band at 16 kHz.
  float Filter2Decim() const {
    const float* b = dec2_.View() + (16 - 15);
    return -0.00299995f * (b[0] + b[14]) + 0.01858487f * (b[2] + b[12]) +
           -0.06984829f * (b[4] + b[10]) + 0.30421664f * (b[6] + b[8]) + 0.5f * b[7];
  }
  // 16 kHz, 0-3600 Hz pass band, 4400-8000 Hz stop band, gain 2.
  float Filter1aInterp() const {
    const float* b = int1_.View() + (32 - 25);
    return -0.0028536199247471473f * (b[0] + b[24]) + -0.040326725115203695f * (b[1] + b[23]) +
           -0.036134596458820015f * (b[2] + b[22]) + 0.033522051189265496f * (b[3] + b[21]) +
           -0.031442224275585025f * (b[4] + b[20]) + 0.03258337681750486f * (b[5] + b[19]) +
           -0.03538414864961937f * (b[6] + b[18]) + 0.038811868988079715f * (b[7] + b[17]) +
           -0.042204493894155204f * (b[8] + b[16]) + 0.045128824129776035f * (b[9] + b[15]) +
           -0.04736995557907843f * (b[10] + b[14]) + 0.048831901671617876f * (b[11] + b[13]) +
           0.9507771467941135f * b[12];
  }
  float Filter1bInterp() const {
    const float* b = int1_.View() + (32 - 25);
    return -0.015961858776449508f * (b[0] + b[23]) + -0.056128740058266235f * (b[1] + b[22]) +
           0.011026026040094625f * (b[2] + b[21]) + 0.003198795994721635f * (b[3] + b[20]) +
           -0.01108582057161854f * (b[4] + b[19]) + 0.01951384497860086f * (b[5] + b[18]) +
           -0.030860282826182514f * (b[6] + b[17]) + 0.04707993944078406f * (b[7] + b[16]) +
           -0.07155908583004919f * (b[8] + b[15]) + 0.1129220770668398f * (b[9] + b[14]) +
           -0.2033122562119347f * (b[10] + b[13]) + 0.6336728217960803f * (b[11] + b[12]);
  }
  // 48 kHz, 0-3600 Hz pass band, 8 kHz+ stop band, gain 3.
  float Filter2aInterp() const {
    const float* b = int2_.View() + (16 - 11);
    return 0.00036440608905813593f * b[0] + 0.0005821260464558225f * b[1] +
           -0.043244023722481956f * b[2] + -0.10310036386076359f * b[3] +
           0.13604229993913602f * b[4] + 0.5503466630244301f * b[5] +
           0.4407091552750118f * b[6] + 0.009420000864297772f * b[7] +
           -0.09801301258361905f * b[8] + -0.019627176246818184f * b[9] +
           0.001762424830497545f * b[10];
  }
  float Filter2bInterp() const {
    const float* b = int2_.View() + (16 - 11);
    return 0.001112114188613258f * (b[0] + b[10]) + -0.005449383064836152f * (b[1] + b[9]) +
           -0.07276547446584428f * (b[2] + b[8]) + -0.0709695783332148f * (b[3] + b[7]) +
           0.2904591843823435f * (b[4] + b[6]) + 0.590541634315722f * b[5];
  }
  float Filter2cInterp() const {
    const float* b = int2_.View() + (16 - 11);
    return 0.001762424830497545f * b[0] + -0.019627176246818184f * b[1] +
           -0.09801301258361905f * b[2] + 0.009420000864297772f * b[3] +
           0.4407091552750118f * b[4] + 0.5503466630244301f * b[5] +
           0.13604229993913602f * b[6] + -0.10310036386076359f * b[7] +
           -0.043244023722481956f * b[8] + 0.0005821260464558225f * b[9] +
           0.00036440608905813593f * b[10];
  }

  History<32> dec1_, int1_;
  History<16> dec2_, int2_;
  float out_[kFactor] = {};
  float low_ = 0.0f, out_now_ = 0.0f;
  int phase_ = 0;
};

}  // namespace fx

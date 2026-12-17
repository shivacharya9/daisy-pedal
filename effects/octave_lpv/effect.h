// octave_lpv: a low-latency phase vocoder with the Terrarium's lessons.
// Version 7 of the poly-octave comparison.
//
// THE STARTING POINT
// v1 (octave_pv) is a peak-based phase vocoder (Laroche & Dolson): FFT each
// frame (4x overlap), find the peaks, copy each peak's region of bins to
// f/2 and 2f, rotate its phase so it keeps advancing at the new speed,
// inverse FFT, overlap-add. Clean shifts, but it was slow (27-107 ms) and
// weak on low notes.
//
// WHAT THE TERRARIUM (v6a) TAUGHT, AND WHERE IT GOES HERE
// [8k] It only listens below ~1.8 kHz and runs at 8 kHz. For an FFT that
//      means 6x less work per frame, so a whole frame is done in one go
//      (v1 had to spread it over a hop, which cost a hop of latency).
// [W]  Its narrow filters are *causal*: a 20 Hz-wide band reacts within
//      ~20 ms, weighted towards the most recent input. An FFT window of
//      the same resolution is symmetric, so its centre (where the analysis
//      "is") lags the newest sample by half the window. The fix is a
//      lopsided ("low-delay") window pair:
//        analysis:  rises slowly over most of the frame, then drops to
//                   zero over the last H/4 samples (most weight on
//                   recent input);
//        synthesis: non-zero only on the last 2H samples, chosen so that
//                   analysis x synthesis there is a sin^2 bump that adds up
//                   to exactly 1 at hop H.
//      Then each frame only *outputs* its newest 2H samples, and the
//      octaves lag by 2H instead of v1's N + H.
// [H]  At 8 kHz an FFT is cheap, so the overlap can be far beyond 4x: a
//      1024 frame (7.8 Hz bins, fine enough for low chords) with a hop of
//      32-128 samples (32x-8x overlap). The latency is set by the hop,
//      the low-note resolution by the frame, so they no longer trade off:
//      8 ms at the fastest setting, on low E as well as A4. (The Terrarium
//      needs ~60 ms for its octave up to reach half level on low E,
//      because its narrow low bands ring up slowly.)
// [R]  Phase reference at the frame's newest sample (the buffer is rotated
//      so that sample sits at index 0), because that is where the output
//      is taken. v1 used the frame centre.
// [V]  A second octave down (r = 1/4), and the dark octave EQ, as on the
//      Terrarium.
//
//   in -+----------------------------------------------------- x dry ----> + -> limit -> out
//       |                                                                  ^
//       +-> 48k -> 8k -> low-delay window -> FFT -> peaks -> regions to   |
//           f/2, 2f, f/4 -> IFFT -> short synthesis window -> overlap-add  |
//           -> 48k -> octave EQ ------------------------------------------+
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"
#include "fx/resample6.h"
#include "fx/smooth.h"

namespace fx::octave_lpv {

constexpr size_t kMaxN = 1024;
constexpr size_t kMaxBins = kMaxN / 2 + 1;
constexpr size_t kRing = 2 * kMaxN;
constexpr size_t kRingMask = kRing - 1;
constexpr size_t kMaxPeaks = kMaxBins / 3 + 1;
constexpr float kPeakFloor = 1e-9f;  // peaks quieter than -90 dB are ignored
constexpr float kMaxInHz = 1800.0f;  // [8k] nothing above this is octaved
constexpr int kVoices = 3;           // down, up, two down
constexpr float kRatio[kVoices] = {0.5f, 2.0f, 0.25f};
// T1 picks the hop H; the frame stays 1024 (128 ms at 8 kHz, 7.8 Hz bins),
// because resolution is what separates low chord notes. The octaves lag by
// 2H. Swept on the real recording: 2048 was no better, 512 much worse.
constexpr size_t kSizes[3] = {1024, 1024, 1024};
constexpr size_t kHops[3] = {32, 64, 128};  // 8 / 16 / 32 ms
// The analysis window falls to zero over the last H/4 samples. A longer
// fall scored worse: the synthesis window divides by it, so a slow fall
// amplifies frame-to-frame errors in the newest samples.
constexpr float kFallPerHop = 0.25f;

// Buffers at namespace scope (zero-filled at boot, not stored in flash).
// About 30 KB, in internal SRAM: they are read every frame.
static float g_in_ring[kRing];
static float g_ola[kRing];
static float g_win_a[kMaxN], g_win_s[kMaxN];
static float g_buf[kMaxN];
static Complex g_spec[2][kMaxBins];  // this frame's and the last frame's
static Complex g_out_spec[kMaxBins];
static float g_theta[2][kVoices][kMaxBins];
static uint16_t g_peaks[kMaxPeaks];
static RealFft<kMaxN> g_fft;

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_lpv",
        "Polyphonic octaves: low-latency phase vocoder at 8 kHz (v7).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)", nullptr,
         nullptr},
        {"Latency: up=8 ms mid=16 ms down=32 ms (slightly cleaner)",
         "Sub low cut: up=off mid=120 Hz down=200 Hz",
         "Octave EQ: up=Terrarium (-11 dB highs, +5 dB lows) mid=half down=flat"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / Resample6::kFactor;
    g_fft.InitTables();
    rs_.Reset();
    dry_.Init(sr_, 20.0f, 1.0f);
    for (auto& g : gain_) g.Init(fs_, 20.0f, 0.0f);
    switch_fade_.Init(fs_, 2.0f, 1.0f);
    eq_mode_ = -1;
    first_controls_ = true;
    Configure(kSizes[1], kHops[1]);
    requested_n_ = n_;
    requested_hop_ = hop_;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(2.0f * c.knob[0]);
    gain_[0].SetTarget(2.0f * c.knob[1]);
    gain_[1].SetTarget(2.0f * c.knob[2]);
    gain_[2].SetTarget(2.0f * c.knob[3]);
    requested_n_ = kSizes[int(c.toggle[0])];
    requested_hop_ = kHops[int(c.toggle[0])];
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    sub_low_cut_hz_ = kLowCut[int(c.toggle[1])];
    const int eq = int(c.toggle[2]);
    if (eq != eq_mode_) {
      eq_mode_ = eq;
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      high_shelf_.Set(-11.0f * kScale[eq], 140.0f, sr_, true);
      low_shelf_.Set(5.0f * kScale[eq], 160.0f, sr_, false);
    }
    switch_fade_.SetTarget(Pending() ? 0.0f : 1.0f);
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& g : gain_) g.Snap(g.Target());
      if (Pending()) Configure(requested_n_, requested_hop_);
      switch_fade_.Snap(1.0f);
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      if (rs_.PushInput(x)) rs_.PushOutput(LowRateStep(rs_.Low()));
      const float wet = low_shelf_.Process(high_shelf_.Process(rs_.Output()));
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
    }
  }

  size_t FrameSize() const { return n_; }
  // Octave lag in 8 kHz samples (the resampling adds ~1.5 ms more).
  size_t LatencyLowSamples() const { return 2 * hop_; }

 private:
  bool Pending() const { return requested_n_ != n_ || requested_hop_ != hop_; }

  void Configure(size_t n, size_t hop) {
    n_ = n;
    hop_ = hop;
    bins_ = n / 2 + 1;
    g_fft.SetSize(n);
    // [W] Low-delay window pair (see the header comment).
    const size_t fall = size_t(kFallPerHop * float(hop_)), rise = n - fall;
    for (size_t i = 0; i < n; ++i) {
      g_win_a[i] = i < rise ? 0.5f - 0.5f * std::cos(kPi * (float(i) + 0.5f) / float(rise))
                            : 0.5f + 0.5f * std::cos(kPi * (float(i - rise) + 0.5f) / float(fall));
      g_win_s[i] = 0.0f;
    }
    for (size_t j = 0; j < 2 * hop_; ++j) {
      const size_t i = n - 2 * hop_ + j;
      const float s = std::sin(kPi * (float(j) + 0.5f) / float(2 * hop_));
      g_win_s[i] = s * s / g_win_a[i];
    }
    std::memset(g_in_ring, 0, sizeof(g_in_ring));
    std::memset(g_ola, 0, sizeof(g_ola));
    std::memset(g_spec, 0, sizeof(g_spec));
    std::memset(g_theta, 0, sizeof(g_theta));
    cur_ = 0;
    t_ = 0;
    hop_count_ = 0;
  }

  float LowRateStep(float x) {
    g_in_ring[t_ & kRingMask] = x;
    if (++hop_count_ == hop_) {
      hop_count_ = 0;
      Frame(t_);
    }
    const float y = g_ola[t_ & kRingMask] * switch_fade_.Next();
    g_ola[t_ & kRingMask] = 0.0f;
    ++t_;
    if (Pending() && switch_fade_.Value() < 1e-4f) {
      Configure(requested_n_, requested_hop_);
      switch_fade_.SetTarget(1.0f);
    }
    return FlushDenormal(y);
  }

  // One frame, newest input sample at index `newest`. At 8 kHz this is
  // small enough to do all at once (~0.1-0.3 ms of CPU every 8-32 ms).
  void Frame(uint32_t newest) {
    for (int v = 0; v < kVoices; ++v) frame_gain_[v] = gain_[v].Value();
    for (size_t i = 0; i < hop_; ++i)  // the gains move once per frame
      for (auto& g : gain_) g.Next();
    // [W][R] Window, and rotate so the newest sample lands at index 0.
    const uint32_t start = newest + 1 - uint32_t(n_);
    for (size_t i = 0; i < n_; ++i)
      g_buf[(i + 1) & (n_ - 1)] = g_in_ring[(start + i) & kRingMask] * g_win_a[i];
    Complex* cur = g_spec[cur_];
    Complex* prev = g_spec[cur_ ^ 1];
    g_fft.Forward(g_buf, cur);
    for (size_t k = 0; k < bins_; ++k) g_out_spec[k] = {};
    FindPeaks(cur);
    ShiftPeaks(cur, prev);
    g_fft.Inverse(g_out_spec, g_buf);
    // Only the newest 2H samples carry synthesis weight. Sample i of the
    // frame is input time start + i; it comes out 2H later.
    for (size_t i = n_ - 2 * hop_; i < n_; ++i) {
      const float y = g_fft.InverseSample(g_buf, (i + 1) & (n_ - 1));
      g_ola[(start + i + 2 * hop_) & kRingMask] += y * g_win_s[i];
    }
    cur_ ^= 1;
    theta_cur_ ^= 1;
  }

  void FindPeaks(const Complex* cur) {
    num_peaks_ = 0;
    // A full-scale sine's peak |X| is about sum(window) / 2.
    float wsum = 0.0f;
    for (size_t i = 0; i < n_; ++i) wsum += g_win_a[i];
    const float norm = 4.0f / (wsum * wsum);
    top_bin_ = size_t(kMaxInHz * float(n_) / fs_);
    for (size_t k = 2; k + 2 < bins_ && k <= top_bin_; ++k) {
      const float p = Norm2(cur[k]);
      if (p * norm < kPeakFloor) continue;
      if (p > Norm2(cur[k - 1]) && p >= Norm2(cur[k + 1]) && p > Norm2(cur[k - 2]) &&
          p >= Norm2(cur[k + 2]))
        g_peaks[num_peaks_++] = uint16_t(k);
    }
  }

  // As v1: each peak's region (halfway to its neighbours) is copied whole
  // to r times its frequency and rotated by theta, which grows by
  // (r - 1) w H per frame so the copy advances at r times the speed.
  void ShiftPeaks(const Complex* cur, const Complex* prev) {
    const float two_pi_over_n = kTwoPi / float(n_);
    const float hop = float(hop_);
    const int tp = theta_cur_ ^ 1, tn = theta_cur_;
    for (size_t p = 0; p < num_peaks_; ++p) {
      const size_t kp = g_peaks[p];
      const size_t lo = p == 0 ? 1 : (g_peaks[p - 1] + kp) / 2 + 1;
      // The last region stops at the 1.8 kHz limit: anything above it
      // (the resampler only attenuates it) must not ride along.
      const size_t hi = p + 1 == num_peaks_ ? top_bin_ : (kp + g_peaks[p + 1]) / 2;
      // True frequency from the phase advance since the last frame (the
      // window's own phase is the same in both frames, so it cancels).
      const Complex x = cur[kp];
      const float dphi = std::atan2(x.im * prev[kp].re - x.re * prev[kp].im,
                                    x.re * prev[kp].re + x.im * prev[kp].im);
      const float dev = WrapPi(dphi - two_pi_over_n * float(kp) * hop);
      const float w = two_pi_over_n * float(kp) + dev / hop;
      const float f_bins = w / two_pi_over_n;
      const float f_hz = w * fs_ / kTwoPi;
      for (int v = 0; v < kVoices; ++v) {
        const float r = kRatio[v];
        const long target = std::lround(f_bins * r);
        if (target < 1 || target > long(bins_) - 2) continue;
        const long shift = target - long(kp);
        const float theta = WrapPi(g_theta[tp][v][kp] + (r - 1.0f) * w * hop);
        float g = frame_gain_[v];
        if (v != 1) g *= SubLowCut(f_hz);
        const Complex rot = {g * std::cos(theta), g * std::sin(theta)};
        for (size_t k = lo; k <= hi; ++k) {
          g_theta[tn][v][k] = theta;
          const long j = long(k) + shift;
          if (j < 1 || j > long(bins_) - 2) continue;
          g_out_spec[j] = g_out_spec[j] + rot * cur[k];
        }
      }
    }
  }

  float SubLowCut(float f_hz) const {
    if (sub_low_cut_hz_ <= 0.0f) return 1.0f;
    const float x = f_hz / sub_low_cut_hz_, x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }

  static float WrapPi(float a) { return a - kTwoPi * std::floor((a + kPi) / kTwoPi); }

  struct Shelf {  // Audio EQ Cookbook shelf, as in the Terrarium's Q library
    float b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(double db, double hz, double fs, bool high) {
      const double a = std::pow(10.0, db / 40.0), beta = std::sqrt(a + a);
      const double w = 2.0 * 3.14159265358979323846 * hz / fs, c = std::cos(w), s = std::sin(w);
      const double sg = high ? 1.0 : -1.0;
      const double B0 = a * ((a + 1) + sg * (a - 1) * c + beta * s);
      const double B1 = -sg * 2 * a * ((a - 1) + sg * (a + 1) * c);
      const double B2 = a * ((a + 1) + sg * (a - 1) * c - beta * s);
      const double A0 = (a + 1) - sg * (a - 1) * c + beta * s;
      const double A1 = sg * 2 * ((a - 1) - sg * (a + 1) * c);
      const double A2 = (a + 1) - sg * (a - 1) * c - beta * s;
      b0 = float(B0 / A0);
      b1 = float(B1 / A0);
      b2 = float(B2 / A0);
      a1 = float(A1 / A0);
      a2 = float(A2 / A0);
    }
    float Process(float x) {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return FlushDenormal(y);
    }
  };

  float sr_ = 48000.0f, fs_ = 8000.0f;
  size_t n_ = 0, hop_ = 1, bins_ = 1, requested_n_ = 0, requested_hop_ = 0;
  float sub_low_cut_hz_ = 0.0f;
  size_t num_peaks_ = 0, top_bin_ = 0;
  int cur_ = 0, theta_cur_ = 0;
  uint32_t t_ = 0;
  size_t hop_count_ = 0;
  float frame_gain_[kVoices] = {};
  int eq_mode_ = -1;
  bool first_controls_ = true;
  Resample6 rs_;
  Smoothed dry_, gain_[kVoices], switch_fade_;
  Shelf high_shelf_, low_shelf_;
};

}  // namespace fx::octave_lpv

// stft_octave.h: shared plumbing for the FFT-based octave effects (v8+).
//
// Every FFT octave since v7 has the same outer shape, and only the middle
// (how a spectrum becomes its octaves) differs:
//
//   in -> 48k -> 8k -> low-delay STFT -> [the effect's idea] -> overlap-add
//      -> 8k -> 48k -> octave EQ -> + dry -> out
//
// This header holds the shared parts so each effect.h only shows its idea:
//
//   LowDelayStft<N, Tag>  the low-delay analysis/synthesis of v7 (see
//                         dev/octave/octave_lpv/effect.h for the why).
//   OctaveShell<Derived>  controls, resampling, gains, EQ, latency switch.
//                         Derived provides Configure(hop) and
//                         float Step(float x8k) -> octave sample at 8 kHz.
//
// Controls are the same on every version so they are easy to compare:
//   K1 dry, K2 octave down, K3 octave up, K4 two down (0-200%, unity at
//   noon); T1 latency 8/16/32 ms; T2 sub low cut off/120/200 Hz; T3 octave
//   EQ Terrarium/half/flat.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"
#include "fx/resample6.h"
#include "fx/smooth.h"

namespace fx::stft_octave {

constexpr int kVoices = 3;  // octave down, octave up, two octaves down
constexpr float kRatio[kVoices] = {0.5f, 2.0f, 0.25f};
constexpr float kMaxInHz = 1800.0f;           // nothing above this is octaved

constexpr float kFallPerHop = 0.25f;  // see octave_lpv
constexpr size_t kMinFall = 8;        // a steeper end raises the window's sidelobes

inline float WrapPi(float a) { return a - kTwoPi * std::floor((a + kPi) / kTwoPi); }
// Fast sine/cosine and atan2. The shifters call these thousands of times a
// frame (once per bin near every peak), and the library versions were the
// biggest single cost (on the Daisy, newlib's atan2f/sinf/cosf are slow,
// general-purpose routines). These polynomials are accurate to ~1e-5
// radians (phase errors 100 dB below the signal), which no one can hear.
inline void FastSinCos(float a, float& s, float& c) {
  // Reduce to r in [-pi/4, pi/4] plus a quarter-turn count q, then rotate.
  const float q = std::nearbyint(a * (2.0f / kPi));
  const float r = a - q * (0.5f * kPi), r2 = r * r;
  const float sr = r * (1.0f + r2 * (-1.0f / 6 + r2 * (1.0f / 120 + r2 * (-1.0f / 5040))));
  const float cr = 1.0f + r2 * (-0.5f + r2 * (1.0f / 24 + r2 * (-1.0f / 720 + r2 * (1.0f / 40320))));
  switch (int(q) & 3) {
    case 0: s = sr, c = cr; break;
    case 1: s = cr, c = -sr; break;
    case 2: s = -sr, c = -cr; break;
    default: s = -cr, c = sr; break;
  }
}
inline float FastAtan2(float y, float x) {
  const float ax = std::fabs(x), ay = std::fabs(y);
  const float mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
  if (mx == 0.0f) return 0.0f;
  const float t = mn / mx, t2 = t * t;  // atan(t) on [0, 1], minimax fit
  float a = t * (0.99997726f + t2 * (-0.33262347f + t2 * (0.19354346f + t2 * (-0.11643287f +
                 t2 * (0.05265332f + t2 * -0.01172120f)))));
  if (ay > ax) a = 0.5f * kPi - a;
  if (x < 0.0f) a = kPi - a;
  return y < 0.0f ? -a : a;
}
inline Complex Polar(float mag, float phase) {
  float s, c;
  FastSinCos(phase, s, c);
  return {mag * c, mag * s};
}
inline float Arg(Complex z) { return FastAtan2(z.im, z.re); }
// a * conj(b)
inline Complex MulConj(Complex a, Complex b) {
  return {a.re * b.re + a.im * b.im, a.im * b.re - a.re * b.im};
}

// The low-delay STFT of v7. Buffers are static members (one set per
// <N, Tag>), so they are zero-filled at boot and never stored in flash.
// Use: Push(x) every 8 kHz sample; when it returns true, read Cur()/Prev(),
// build an output spectrum and call Synthesise(); then Pop() the output.
// SynthHops (S): the output overlaps S frames and lags by S x hop. S = 2
// is v7's design; S = 4 averages more frames, which lowers the faint hiss
// that frame-to-frame differences leave (measured ~10 dB lower).
template <size_t N, class Tag, size_t SynthHops = 2>
class LowDelayStft {
 public:
  static constexpr size_t kBins = N / 2 + 1;
  static constexpr size_t kRing = 2 * N, kMask = kRing - 1;

  void InitTables() {
    fft_.InitTables();
    fft_.SetSize(N);
  }

  void Configure(size_t hop) {
    hop_ = hop;
    // Analysis: Hann rise over most of the frame, quick fall at the end.
    const size_t fall = std::max(kMinFall, size_t(kFallPerHop * float(hop))), rise = N - fall;
    wsum_ = 0.0f;
    for (size_t i = 0; i < N; ++i) {
      wa_[i] = i < rise ? 0.5f - 0.5f * std::cos(kPi * (float(i) + 0.5f) / float(rise))
                        : 0.5f + 0.5f * std::cos(kPi * (float(i - rise) + 0.5f) / float(fall));
      ws_[i] = 0.0f;
      wsum_ += wa_[i];
    }
    // Synthesis: only the newest S*H samples; wa * ws = sin^2 / (S/2),
    // and S copies of sin^2 at hop H add up to S/2, so the frames sum to 1.
    span_ = SynthHops * hop;
    for (size_t j = 0; j < span_; ++j) {
      const size_t i = N - span_ + j;
      const float s = std::sin(kPi * (float(j) + 0.5f) / float(span_));
      ws_[i] = s * s / wa_[i] * (2.0f / float(SynthHops));
    }
    std::memset(ring_, 0, sizeof(ring_));
    std::memset(ola_, 0, sizeof(ola_));
    std::memset(spec_, 0, sizeof(spec_));
    t_ = 0;
    count_ = 0;
    cur_ = 0;
  }

  bool Push(float x) {
    ring_[t_ & kMask] = x;
    if (++count_ < hop_) return false;
    count_ = 0;
    Analyse();
    return true;
  }

  float Pop() {
    const float y = ola_[t_ & kMask];
    ola_[t_ & kMask] = 0.0f;
    ++t_;
    return FlushDenormal(y);
  }

  const Complex* Cur() const { return spec_[cur_]; }
  const Complex* Prev() const { return spec_[cur_ ^ 1]; }
  size_t Hop() const { return hop_; }
  // |X|^2 * PeakNorm() is the squared amplitude of a sine at a bin centre.
  float PeakNorm() const { return 4.0f / (wsum_ * wsum_); }

  void Synthesise(const Complex* out) {
    fft_.Inverse(out, buf_);
    for (size_t i = N - span_; i < N; ++i) {
      const float y = fft_.InverseSample(buf_, (i + 1) & (N - 1));
      ola_[(start_ + i + span_) & kMask] += y * ws_[i];
    }
  }

 private:
  void Analyse() {
    cur_ ^= 1;
    start_ = t_ + 1 - uint32_t(N);
    // Rotate so the newest sample sits at index 0: phases are then
    // measured at the newest sample, where the output is taken.
    for (size_t i = 0; i < N; ++i) buf_[(i + 1) & (N - 1)] = ring_[(start_ + i) & kMask] * wa_[i];
    fft_.Forward(buf_, spec_[cur_]);
  }

  static inline float ring_[kRing], ola_[kRing], wa_[N], ws_[N], buf_[N];
  static inline Complex spec_[2][kBins];
  static inline RealFft<N> fft_;
  size_t hop_ = 1, count_ = 0, span_ = 2;
  uint32_t t_ = 0, start_ = 0;
  int cur_ = 0;
  float wsum_ = 1.0f;
};

// Median of 9 values with a fixed compare-and-swap network (Paeth/Devillard
// "opt_med9", 19 min/max pairs, no branches). It gives exactly the same
// answer as sorting, about 5x faster than std::nth_element on 9 floats,
// which mattered: the mask runs it for every bin of every frame.
inline float Median9(float* p) {
  auto s = [p](int a, int b) {
    const float lo = p[a] < p[b] ? p[a] : p[b], hi = p[a] < p[b] ? p[b] : p[a];
    p[a] = lo;
    p[b] = hi;
  };
  s(1, 2); s(4, 5); s(7, 8); s(0, 1); s(3, 4); s(6, 7); s(1, 2); s(4, 5); s(7, 8);
  s(0, 3); s(5, 8); s(4, 7); s(3, 6); s(1, 4); s(2, 5); s(4, 7); s(4, 2); s(6, 4);
  s(4, 2);
  return p[4];
}

// The tonal mask of octave_hpss (v8c), shared: each bin is compared with
// the median magnitude of the bins around it (every other bin within
// +-8, to halve the work); a bin far above its
// neighbourhood is tonal and kept, one that is not is turned down:
// out = in * |X|^2 / (|X|^2 + (beta * median)^2). Bins above `top` are
// zeroed. The mask never goes below `floor` (the effects set it to
// 1 - Knob 5). `mag` is scratch space of the same size.
inline void TonalMask(const Complex* in, Complex* out, float* mag, size_t bins, size_t top,
                      float beta = 4.0f, float floor = 0.0f) {
  constexpr int kHalf = 8;
  const size_t last = top + kHalf + 2 < bins ? top + kHalf + 2 : bins - 1;
  for (size_t k = 0; k <= last; ++k) mag[k] = std::sqrt(Norm2(in[k]));
  for (size_t k = 0; k < bins; ++k) out[k] = {};
  for (size_t k = 1; k <= top + 2 && k < bins; ++k) {
    float w[kHalf + 1];
    int n = 0;
    for (int j = -kHalf; j <= kHalf; j += 2) {  // every other bin: half the work
      const long i = long(k) + j;
      if (i >= 1 && i <= long(last)) w[n++] = mag[i];
    }
    float m9;
    if (n == kHalf + 1) {
      m9 = Median9(w);  // the usual case: a fixed sorting network
    } else {               // near the edges: fewer neighbours
      std::nth_element(w, w + n / 2, w + n);  // the median, in place (no allocation)
      m9 = w[n / 2];
    }
    const float med = beta * m9, p = mag[k] * mag[k];
    const float m = p / (p + med * med + 1e-20f);
    out[k] = (floor + (1.0f - floor) * m) * in[k];
  }
}

// The fade expander of octave_hpss (v8c), from DIY octave-divider forum
// lore: impose the input's envelope on the octaves, with the gain falling
// faster (10 ms) than the envelope decays (80 ms), so fading notes go quiet
// smoothly instead of crackling. Below -40 dBFS the octaves expand 2:1.
struct FadeExpander {
  float env = 0.0f, gain = 0.0f;
  float Next(float x, float fs) {
    const float ax = std::fabs(x);
    env += (ax > env ? 0.2f : 1.0f / (0.080f * fs)) * (ax - env);
    const float target = std::fmin(1.0f, env / 0.01f);
    gain += (target > gain ? 1.0f / (0.002f * fs) : 1.0f / (0.010f * fs)) * (target - gain);
    return gain;
  }
};

// Audio EQ Cookbook shelf, as in the Terrarium's Q library.
struct Shelf {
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

// Controls, resampling, levels and EQ shared by the FFT octave versions.
// H0..H2: the hop for each T1 position (8 kHz samples).
template <class Derived, size_t H0 = 32, size_t H1 = 64, size_t H2 = 128>
class OctaveShell : public EffectBase {
 public:
  static constexpr size_t kHops[3] = {H0, H1, H2};

 public:
  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / Resample6::kFactor;
    rs_.Reset();
    dry_.Init(sr_, 20.0f, 1.0f);
    for (auto& g : gain_) g.Init(fs_, 20.0f, 0.0f);
    knob5_.Init(fs_, 20.0f, 0.0f);
    switch_fade_.Init(fs_, 2.0f, 1.0f);
    eq_mode_ = -1;
    first_controls_ = true;
    high_shelf_ = {};
    low_shelf_ = {};
    self().Setup();
    hop_ = requested_hop_ = kHops[1];
    self().Configure(hop_);
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(2.0f * c.knob[0]);
    for (int v = 0; v < kVoices; ++v) gain_[v].SetTarget(2.0f * c.knob[v + 1]);
    knob5_.SetTarget(c.knob[4]);
    requested_hop_ = kHops[int(c.toggle[0])];
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    sub_low_cut_hz_ = kLowCut[int(c.toggle[1])];
    const int eq = fixed_eq_ >= 0 ? fixed_eq_ : int(c.toggle[2]);
    if (eq != eq_mode_) {
      eq_mode_ = eq;
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      high_shelf_.Set(-11.0f * kScale[eq], 140.0f, sr_, true);
      low_shelf_.Set(5.0f * kScale[eq], 160.0f, sr_, false);
    }
    self().ExtraControls(c);
    // A latency change rebuilds the windows: fade out, switch, fade in.
    switch_fade_.SetTarget(requested_hop_ == hop_ ? 1.0f : 0.0f);
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& g : gain_) g.Snap(g.Target());
      knob5_.Snap(knob5_.Target());
      if (requested_hop_ != hop_) {
        hop_ = requested_hop_;
        self().Configure(hop_);
      }
      switch_fade_.Snap(1.0f);
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      if (rs_.PushInput(x)) rs_.PushOutput(LowRate(rs_.Low()));
      const float wet = low_shelf_.Process(high_shelf_.Process(rs_.Output()));
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
    }
  }

  size_t Hop() const { return hop_; }

 protected:
  // The voice levels for one frame; the smoothers move on by one hop.
  void FrameGains(float* g) {
    for (int v = 0; v < kVoices; ++v) g[v] = gain_[v].Value();
    for (size_t i = 0; i < hop_; ++i) {
      for (auto& s : gain_) s.Next();
      knob5_.Next();
    }
  }
  // Weight for a sub voice made from an input partial at f_hz (T2).
  float SubLowCut(float f_hz) const {
    if (sub_low_cut_hz_ <= 0.0f) return 1.0f;
    const float x = f_hz / sub_low_cut_hz_, x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }
  float LowRateHz() const { return fs_; }
  float Knob5() const { return knob5_.Value(); }  // K5, smoothed, for effects that use it
  // For effects that use Toggle 3 for something else: fix the octave EQ
  // (0 = Terrarium, 1 = half, 2 = flat). Call in Setup().
  void FixEq(int mode) { fixed_eq_ = mode; }
  // Derived effects may hide this to read more controls (K6, T2, T3).
  void ExtraControls(const Controls&) {}

 private:
  Derived& self() { return static_cast<Derived&>(*this); }

  float LowRate(float x) {
    const float y = self().Step(x) * switch_fade_.Next();
    if (requested_hop_ != hop_ && switch_fade_.Value() < 1e-4f) {
      hop_ = requested_hop_;
      self().Configure(hop_);
      switch_fade_.SetTarget(1.0f);
    }
    return y;
  }

  float sr_ = 48000.0f, fs_ = 8000.0f, sub_low_cut_hz_ = 0.0f;
  size_t hop_ = 64, requested_hop_ = 64;
  int eq_mode_ = -1, fixed_eq_ = -1;
  bool first_controls_ = true;
  Resample6 rs_;
  Smoothed dry_, gain_[kVoices], switch_fade_, knob5_;
  Shelf high_shelf_, low_shelf_;
};

}  // namespace fx::stft_octave

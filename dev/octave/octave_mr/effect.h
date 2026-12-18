// octave_mr: polyphonic octave down + up from a multi-resolution
// sinusoidal analysis, with an attack split. Version 4b of the poly-octave
// comparison.
//
// THE IDEA
// v1 showed that a long FFT window is the cleanest way to separate the
// notes of a chord: at 4096 points (85 ms) the octave up measured as clean
// as anything we have. Its problem was latency (107 ms) and smeared
// attacks. Two observations cut that down:
//   - Only the LOW notes need a long window. Telling 82 Hz from 123 Hz takes
//     tens of ms; telling 330 Hz from 370 Hz needs far less. So there are
//     two analyses [M]: a long one below ~250 Hz (run at 3 kHz, cheap) and a
//     short one above (run at 12 kHz). Both are delayed to line up, so the
//     total latency is the long window's: 39 / 55 / 67 ms (Toggle 1).
//   - Pick attacks aren't notes. Octaving them is what turns an attack into
//     grit. Each spectral peak is followed from frame to frame [T]; only
//     peaks whose phase advances like a steady sine ("tonal") are octaved.
//     Noise and attacks fail that test and are left to the dry signal.
//
// HOW EACH ANALYSIS WORKS (per hop)
//   1. Hann-window the last L samples, zero-phase (centre at index 0), FFT
//      of N >= 2L (zero-padded, so the peaks are smooth to interpolate).
//   2. Find the peaks: local maxima that stand out from the window's
//      sidelobes. Refine each peak's frequency (parabola through the log
//      magnitudes) and amplitude.
//   3. [T] Match each peak to the previous frame's. The phase must have
//      advanced by frequency x hop; how well it did gives a tonal score.
//   4. [S] Synthesis by spectral "stamping": for each tonal peak, add the
//      window's own spectrum, centred at 2f (up) and f/2 (down), with the
//      right amplitude and phase. The up phase is exactly twice the
//      measured phase. The down phase is half of it, +pi if that keeps it
//      continuous with the previous frame. The inverse FFT then gives a
//      Hann-shaped burst of clean sines; overlap-adding the bursts gives
//      steady tones. Nothing from between the peaks (noise, the other
//      notes' leakage) is copied, unlike v1's region shifting.
//
//   in -+--------------------------------------------------- x dry -----> + -> limit -> out
//       |                                                                 ^
//       +-> 48k -> 12k -> 55 Hz HP -+-> short analysis (peaks >= 200 Hz) -+-> delay --+
//                                   +-> 3k -> long analysis (< 300 Hz) -> 12k ---------+
//                                         (crossfade 200-300 Hz by peak frequency)    |
//                                         up, down -> levels -> 12k -> 48k -----------+
//
// What about phase-gradient (PGHI) reconstruction? It rebuilds a phase that
// is consistent across neighbouring bins, which matters when you move bins
// around. Here every peak is redrawn as a whole from one phase value, so
// its bins are consistent by construction. PGHI would add nothing.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"
#include "fx/smooth.h"

namespace fx::octave_mr {

constexpr int kDecim = 4;  // 48 kHz -> 12 kHz, and 12 kHz -> 3 kHz
constexpr int kDecimTaps = 37;
constexpr int kInterpTaps = 96;
constexpr int kInterpPhase = kInterpTaps / kDecim;
constexpr int kLowTaps = 47;  // 12k <-> 3k filters; delay 23 samples at 12k
constexpr int kMaxPeaks = 48;

// [M] Crossover between the two analyses, by the frequency of the guitar's
// partial: below kXoverLo only the long analysis plays it, above kXoverHi
// only the short one, smooth crossfade between.
constexpr float kXoverLo = 200.0f, kXoverHi = 300.0f;
constexpr float kLowestHz = 55.0f;    // nothing below is octaved
constexpr float kHighestHz = 1400.0f; // nor above (24th fret high E: 1319)

// Toggle 1: window lengths. Longer = separates closer notes, but later.
struct Mode {
  int low_len;   // long window, samples at 3 kHz
  int low_hop;   // its hop (a divisor of low_len, so the windows add flat)
  int high_len;  // short window, samples at 12 kHz (hop: len / 8)
};
// Long / short window (the lowest notes it can separate), total latency:
//   up   fast:     32 ms / 20 ms  (notes ~60 Hz apart)  39 ms
//   mid  balanced: 48 ms / 28 ms  (~42 Hz apart)         55 ms
//   down clean:    60 ms / 40 ms  (~33 Hz apart)         67 ms
// The short window can be fairly long at no cost in latency: its output
// waits for the long one anyway. It only needs to stay short enough to
// keep attacks crisp.
constexpr Mode kModes[3] = {{96, 6, 240}, {144, 6, 336}, {180, 6, 480}};

// [M] What the long analysis knows about a partial's octave down, so the
// short one can agree with it in the crossover zone (see Frame()).
struct SubRef {
  float hz = 0.0f;
  Complex sub;          // sub phase at the frame centre
  uint32_t time = 0;    // frame centre, in 12 kHz samples
};

inline float Smoothstep(float e0, float e1, float x) {
  const float t = Clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// One sinusoidal analysis/resynthesis at one resolution.
// kN: FFT size (power of two), at least 2x the longest window.
template <int kN>
class Analysis {
 public:
  static constexpr int kRing = kN;  // holds a window (<= kN/2) plus a hop

  void InitTables() { fft_.InitTables(); fft_.SetSize(kN); }

  // fs: this analysis's sample rate. len: window length (even, <= kN/2).
  // [lo_hz, hi_hz): peaks it looks for. own(f) = how much of a partial at
  // f it plays (the crossover).
  void Configure(float fs, int len, int hop, float lo_hz, float hi_hz, bool low_side) {
    fs_ = fs;
    len_ = len;
    hop_ = hop;  // short hops: the latency is len + hop
    lo_bin_ = lo_hz * kN / fs;
    hi_bin_ = hi_hz * kN / fs;
    low_side_ = low_side;
    // The window's spectrum ("kernel"), sampled every 1/kKernelRes bin out
    // to kKernelBins. Zero-phase Hann of length L, endpoint dropped:
    //   W(v) = 0.5 D(v) + 0.25 D(v - N/L) + 0.25 D(v + N/L),
    //   D(v) = sin(pi v (L-1) / N) / sin(pi v / N)   (a Dirichlet kernel).
    const double r = double(kN) / len;
    for (int i = 0; i < kKernelSize; ++i) {
      const double v = double(i) / kKernelRes;
      kernel_[i] = float(0.5 * Dirichlet(v) + 0.25 * Dirichlet(v - r) + 0.25 * Dirichlet(v + r));
    }
    // Overlap-add gain: Hann windows at hop H sum to L / (2 H).
    ola_gain_ = 1.0f / (float(len_) / (2.0f * float(hop_)));
    mainlobe_ = 2.0f * float(r);  // half-width of the window's main lobe, bins
    // [T] Compare phases with the frame half a window back (a quarter let
    // too much noise through; a whole window delayed new notes).
    lag_ = int(0.5f * float(len) / float(hop) + 0.5f);
    lag_ = lag_ < 1 ? 1 : (lag_ > kLagMax ? kLagMax : lag_);
    Reset();
  }

  void Reset() {
    for (float& v : in_) v = 0.0f;
    for (float& v : out_up_) v = 0.0f;
    for (float& v : out_down_) v = 0.0f;
    pos_ = 0;
    since_hop_ = 0;
    num_prev_ = 0;
    hist_pos_ = hist_count_ = 0;
  }

  // Samples of delay from input to output.
  int Latency() const { return len_ + hop_ - 1; }

  // Push one input sample; returns this sample's (delayed) outputs.
  // now: time of x in 12 kHz samples; tick: 12 kHz samples per sample
  // here. refs: the long analysis's latest partials (or nullptr); after
  // each frame, `publish` (if not null) receives this analysis's partials.
  void Process(float x, float low_cut_hz, uint32_t now, uint32_t tick, const SubRef* refs,
               const int* num_refs, SubRef* publish, int* num_publish, float& up,
               float& down) {
    in_[pos_ & (kRing - 1)] = x;
    ++pos_;
    if (++since_hop_ == hop_) {
      since_hop_ = 0;
      // The frame centre is len/2 - 1 samples before the newest one.
      const uint32_t centre_time = now - uint32_t(len_ / 2 - 1) * tick;
      Frame(low_cut_hz, centre_time, refs, refs ? *num_refs : 0);
      if (publish) {
        int n = 0;
        for (int i = 0; i < num_prev_; ++i) {
          publish[n].hz = prev_[i].bin * fs_ / float(kN);
          publish[n].sub = prev_[i].sub;
          publish[n].time = centre_time;
          ++n;
        }
        *num_publish = n;
      }
    }
    // Read the sample that every frame has now finished writing, and clear
    // its slot for reuse.
    const size_t r = (pos_ - size_t(Latency()) - 1) & (kRing - 1);
    up = out_up_[r] * ola_gain_;
    down = out_down_[r] * ola_gain_;
    out_up_[r] = out_down_[r] = 0.0f;
  }

 private:
  static constexpr int kKernelRes = 32;
  static constexpr int kKernelBins = kN / 16;  // > 2.5 main lobes
  static constexpr int kKernelSize = kKernelBins * kKernelRes + 2;

  struct Peak {
    float bin = 0.0f;       // interpolated frequency, in bins
    float amp = 0.0f;       // sine amplitude
    Complex ph;             // unit phasor of the phase at the frame centre
    Complex sub = {1.0f, 0.0f};  // phase used for its octave down
    float tonal = 0.0f;     // [T] running tonal score, 0..1
  };

  struct Past {
    float bin;
    Complex ph;
  };

  // Index of the peak in list[0..n) (sorted by bin) nearest to `bin`,
  // within `tol` bins, or -1.
  template <class T>
  static int Match(const T* list, int n, float bin, float tol) {
    int lo = 0, hi = n;  // first entry with list[i].bin >= bin
    while (lo < hi) {
      const int mid = (lo + hi) / 2;
      if (list[mid].bin < bin) lo = mid + 1;
      else hi = mid;
    }
    int best = -1;
    float best_d = tol;
    for (int q = lo - 1; q <= lo; ++q) {
      if (q < 0 || q >= n) continue;
      const float d = std::fabs(list[q].bin - bin);
      if (d < best_d) {
        best_d = d;
        best = q;
      }
    }
    return best;
  }

  double Dirichlet(double v) const {
    const double s = std::sin(M_PI * v / kN);
    if (std::fabs(s) < 1e-12) return len_ - 1.0;
    return std::sin(M_PI * v * (len_ - 1) / kN) / s;
  }

  float Kernel(float offset) const {  // window spectrum at `offset` bins
    const float a = std::fabs(offset) * kKernelRes;
    const int i = int(a);
    if (i >= kKernelSize - 1) return 0.0f;
    const float t = a - float(i);
    return kernel_[i] + t * (kernel_[i + 1] - kernel_[i]);
  }

  // Add a sine (amplitude amp, phase ph at the frame centre, frequency bin)
  // to spec: the window's spectrum, centred on `bin`. Its negative-
  // frequency twin matters only for very low bins; it is added as well.
  void Stamp(Complex* spec, float bin, float amp, Complex ph) const {
    const float reach = 2.5f * mainlobe_;
    const Complex c = (0.5f * amp) * ph;
    int j0 = int(bin - reach), j1 = int(bin + reach) + 1;
    if (j0 < 0) j0 = 0;
    if (j1 > kN / 2) j1 = kN / 2;
    for (int j = j0; j <= j1; ++j) spec[j] = spec[j] + Kernel(float(j) - bin) * c;
    if (bin < reach) {
      const Complex cc = Conj(c);
      for (int j = 0; j <= int(reach - bin) + 1 && j <= kN / 2; ++j)
        spec[j] = spec[j] + Kernel(float(j) + bin) * cc;
    }
  }

  void Frame(float low_cut_hz, uint32_t centre_time, const SubRef* refs, int num_refs) {
    // 1. Window the last len_ samples, zero-phase: sample n of the window
    //    (n = -L/2 .. L/2-1 around the centre) goes to index n mod N.
    const size_t newest = pos_ - 1;
    const size_t centre = newest - size_t(len_ / 2) + 1;
    const int half = len_ / 2;
    for (int i = 0; i < kN; ++i) buf_[i] = 0.0f;
    for (int n = -half; n < half; ++n) {
      const float w = 0.5f + 0.5f * std::cos(kTwoPi * float(n) / float(len_));
      buf_[(n + kN) & (kN - 1)] = w * in_[(centre + size_t(n)) & (kRing - 1)];
    }
    fft_.Forward(buf_, spec_);
    for (int k = 0; k <= kN / 2; ++k) mag_[k] = Norm2(spec_[k]);

    // 2. Peaks. Each must be the largest within half a main lobe (the
    //    window's own shape), and not a sidelobe of a bigger peak nearby:
    //    Hann sidelobes are 31 dB down, so within 3 main lobes of a bigger
    //    peak a candidate must be within 30 dB of it.
    float loudest = 0.0f;
    for (int k = 1; k < kN / 2; ++k) loudest = mag_[k] > loudest ? mag_[k] : loudest;
    const float floor = 1e-6f * loudest + 1e-14f;  // 60 dB down
    const int guard = int(0.5f * mainlobe_ + 0.5f);
    const int side = int(1.5f * mainlobe_ + 0.5f);
    Peak cur[kMaxPeaks];
    int num = 0;
    const int k_lo = int(lo_bin_) > guard ? int(lo_bin_) : guard + 1;
    const int k_hi = int(hi_bin_) < kN / 2 - side - 1 ? int(hi_bin_) : kN / 2 - side - 1;
    for (int k = k_lo; k <= k_hi && num < kMaxPeaks; ++k) {
      const float m = mag_[k];
      if (m <= floor) continue;
      bool peak = true;
      for (int j = 1; j <= guard && peak; ++j) peak = m > mag_[k - j] && m >= mag_[k + j];
      if (!peak) continue;
      for (int j = -side; j <= side && peak; ++j)
        if (mag_[k + j] > 1000.0f * m) peak = false;  // a sidelobe
      if (!peak) continue;
      // Parabola through the log magnitudes of k-1, k, k+1.
      const float a = std::log(mag_[k - 1] + 1e-30f), b = std::log(m),
                  c = std::log(mag_[k + 1] + 1e-30f);
      const float den = a - 2.0f * b + c;
      float d = den < 0.0f ? 0.5f * (a - c) / den : 0.0f;
      d = Clamp(d, -0.5f, 0.5f);
      Peak& p = cur[num++];
      p.bin = float(k) + d;
      // |X| = (amp / 2) W(d) (natural log of power: exp(b / 2) = |X|).
      p.amp = 2.0f * std::exp(0.5f * b) / Kernel(d);
      const float mk = std::sqrt(m);
      p.ph = (1.0f / mk) * spec_[k];  // zero-phase window: the sine's phase
    }

    // 3. [T] Tonal score. A steady sine's phase advances by exactly
    //    frequency x time. Check that against the frame from ~L/2 ago (an
    //    adjacent frame is no test: it shares 15/16 of its samples, so
    //    even noise looks steady). Noise and pick attacks fail it; their
    //    peaks are then not octaved: the "attack split".
    const float tol_bins = 0.5f * mainlobe_;
    const int lagged = (hist_pos_ + kLagMax - lag_) % kLagMax;
    for (int i = 0; i < num; ++i) {
      Peak& p = cur[i];
      const float tol = tol_bins > 0.03f * p.bin ? tol_bins : 0.03f * p.bin;
      float q = 0.6f;  // nothing to compare with yet: lean towards "tonal"
      if (hist_count_ >= lag_) {
        const int o = Match(hist_[lagged], hist_num_[lagged], p.bin, tol);
        if (o >= 0) {
          const Past& old = hist_[lagged][o];
          const float w = 0.5f * (p.bin + old.bin) * kTwoPi / float(kN) * float(lag_ * hop_);
          const float agree = (p.ph * Conj(old.ph * Complex{std::cos(w), std::sin(w)})).re;
          q = agree > 0.0f ? agree * agree : 0.0f;
        }
      }
      // Continue the peak from the previous frame: its score, and its
      // octave-down phase.
      const int best = Match(prev_, num_prev_, p.bin, tol);
      if (best < 0) {
        p.tonal = 0.55f;  // new: neutral until the lagged test can judge it
        p.sub = Half(p.ph, Complex{1.0f, 0.0f}, false);
        continue;
      }
      const Peak& o = prev_[best];
      p.tonal = 0.5f * o.tonal + 0.5f * q;
      // Octave down: the sub's phase should have advanced by half of
      // (mean frequency x hop); of the two half-angles, take the closer.
      const float w = 0.5f * (p.bin + o.bin) * kTwoPi / float(kN) * float(hop_);
      const Complex sub_pred = o.sub * Complex{std::cos(0.5f * w), std::sin(0.5f * w)};
      p.sub = Half(p.ph, sub_pred, true);
    }

    // [M] In the crossover zone both analyses play a partial's sub. Their
    // two half-angles can differ by pi (each picked its own at the start),
    // and then the two subs cancel. So here the short analysis takes the
    // long one's choice: predict the long analysis's sub phase forward to
    // this frame's centre and pick the half-angle closest to it.
    for (int i = 0; i < num && num_refs > 0; ++i) {
      Peak& p = cur[i];
      const float hz = p.bin * fs_ / float(kN);
      if (hz > kXoverHi + 20.0f) continue;
      for (int r = 0; r < num_refs; ++r) {
        if (std::fabs(refs[r].hz - hz) > 0.03f * hz) continue;
        const float dt = float(int32_t(centre_time - refs[r].time));  // 12 kHz samples
        const float a = 0.5f * kTwoPi * refs[r].hz / 12000.0f * dt;
        p.sub = Half(p.ph, refs[r].sub * Complex{std::cos(a), std::sin(a)}, true);
        break;
      }
    }

    // 4. [S] Stamp the octaves of the tonal peaks into fresh spectra.
    for (int k = 0; k <= kN / 2; ++k) up_spec_[k] = down_spec_[k] = Complex{};
    const float hz_per_bin = fs_ / float(kN);
    for (int i = 0; i < num; ++i) {
      const Peak& p = cur[i];
      const float hz = p.bin * hz_per_bin;
      // Crossover [M], guitar range, and the attack split [T].
      const float x = Smoothstep(kXoverLo, kXoverHi, hz);
      float own = low_side_ ? 1.0f - x : x;
      own *= Smoothstep(kLowestHz - 10.0f, kLowestHz + 10.0f, hz) *
             (1.0f - Smoothstep(kHighestHz - 100.0f, kHighestHz + 100.0f, hz));
      own *= Smoothstep(0.3f, 0.8f, p.tonal);
      if (own <= 0.0f) continue;
      const float amp = own * p.amp;
      if (2.0f * p.bin < float(kN / 2) - 2.5f * mainlobe_)
        Stamp(up_spec_, 2.0f * p.bin, amp, p.ph * p.ph);
      // Sub low cut (Toggle 2), 4th order, by the note's frequency (as v1).
      float cut = 1.0f;
      if (low_cut_hz > 0.0f) {
        const float r = hz / low_cut_hz, r4 = r * r * r * r;
        cut = r4 / std::sqrt(1.0f + r4 * r4);
      }
      Stamp(down_spec_, 0.5f * p.bin, cut * amp, p.sub);
    }

    // Inverse FFTs, overlap-added around the frame centre.
    AddFrame(up_spec_, out_up_, centre);
    AddFrame(down_spec_, out_down_, centre);

    for (int i = 0; i < num; ++i) {
      prev_[i] = cur[i];
      hist_[hist_pos_][i] = {cur[i].bin, cur[i].ph};
    }
    num_prev_ = num;
    hist_num_[hist_pos_] = num;
    hist_pos_ = (hist_pos_ + 1) % kLagMax;
    if (hist_count_ < kLagMax) ++hist_count_;
  }

  void AddFrame(const Complex* spec, float* out, size_t centre) {
    fft_.Inverse(spec, buf_);
    const int half = len_ / 2;
    for (int n = -half; n < half; ++n)
      out[(centre + size_t(n)) & (kRing - 1)] += fft_.InverseSample(buf_, size_t((n + kN) & (kN - 1)));
  }

  // Half the angle of unit phasor u: the bisector of 1 and u, or its
  // opposite. With `track`, pick the one closer to `want`.
  static Complex Half(Complex u, Complex want, bool track) {
    Complex h = u + Complex{1.0f, 0.0f};
    const float n2 = Norm2(h);
    h = n2 > 1e-12f ? (1.0f / std::sqrt(n2)) * h : Complex{0.0f, 1.0f};
    if (track && (h * Conj(want)).re < 0.0f) h = -1.0f * h;
    return h;
  }

  RealFft<kN> fft_;
  float fs_ = 12000.0f;
  int len_ = 0, hop_ = 1;
  float lo_bin_ = 0.0f, hi_bin_ = 0.0f, mainlobe_ = 4.0f, ola_gain_ = 0.25f;
  bool low_side_ = false;
  float kernel_[kKernelSize];
  float in_[kRing];
  float out_up_[kRing], out_down_[kRing];
  size_t pos_ = 0;
  int since_hop_ = 0;
  float buf_[kN];
  Complex spec_[kN / 2 + 1], up_spec_[kN / 2 + 1], down_spec_[kN / 2 + 1];
  float mag_[kN / 2 + 1];
  Peak prev_[kMaxPeaks];
  int num_prev_ = 0;
  static constexpr int kLagMax = 16;
  Past hist_[kLagMax][kMaxPeaks];  // [T] the last few frames' peaks
  int hist_num_[kLagMax] = {};
  int hist_pos_ = 0, hist_count_ = 0, lag_ = 1;
};

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_mr",
        "Polyphonic octave down + up, multi-resolution sine analysis with attack split (v4b).",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)", nullptr, nullptr, nullptr},
        {"Window: up=fast (39 ms) mid=balanced (55 ms) down=clean (67 ms)",
         "Sub low cut: up=off mid=120 Hz down=200 Hz", nullptr},
        nullptr,
        0.4f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / kDecim;
    DesignLowpass(decim_fir_, kDecimTaps, 6000.0f / sr_, 1.0f);
    DesignLowpass(interp_fir_, kInterpTaps, 6000.0f / sr_, float(kDecim));
    for (int q = 0; q < kDecim; ++q)
      for (int j = 0; j < kInterpPhase; ++j)
        interp_phase_fir_[q][j] = interp_fir_[(kInterpPhase - 1 - j) * kDecim + q];
    // 12k <-> 3k: passes the long analysis's input (< 300 Hz) and its
    // octave up (< 600 Hz), stops what would fold back from above 1.5 kHz.
    DesignLowpass(low_fir_, kLowTaps, 900.0f / fs_, 1.0f);
    for (int q = 0; q < kDecim; ++q)
      for (int j = 0; j < kLowPhase; ++j) {
        const int t = (kLowPhase - 1 - j) * kDecim + q;
        low_phase_fir_[q][j] = t < kLowTaps ? float(kDecim) * low_fir_[t] : 0.0f;
      }
    low_.InitTables();
    high_.InitTables();

    dry_.Init(sr_, 20.0f, 0.5f);
    level_[0].Init(fs_, 20.0f, 0.5f);
    level_[1].Init(fs_, 20.0f, 0.5f);
    hp_in_.HighPass(55.0f, fs_);
    hp_down_.Init(12.0f, fs_);
    hp_up_.Init(40.0f, fs_);
    switch_fade_.Init(fs_, 2.0f, 1.0f);
    low_cut_hz_ = 0.0f;
    first_controls_ = true;
    SetMode(0);
    requested_mode_ = 0;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    level_[0].SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    level_[1].SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    requested_mode_ = int(c.toggle[0]);
    switch_fade_.SetTarget(requested_mode_ == mode_ ? 1.0f : 0.0f);
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    low_cut_hz_ = kLowCut[int(c.toggle[1])];
    if (first_controls_) {  // power-up: start at the knob positions
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      level_[0].Snap(level_[0].Target());
      level_[1].Snap(level_[1].Target());
      if (requested_mode_ != mode_) SetMode(requested_mode_);
      switch_fade_.Snap(1.0f);
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      decim_hist_[decim_pos_] = decim_hist_[decim_pos_ + kDecimTaps] = x;
      if (++decim_pos_ == kDecimTaps) decim_pos_ = 0;
      if (++phase_ == kDecim) {
        phase_ = 0;
        PushLowRate(LowRateStep(Decimate()));
      }
      const float octaves = Interpolate();
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + octaves);
      out_r[i] = SoftLimit(dry * in_r[i] + octaves);
    }
  }

  int ModeIndex() const { return mode_; }
  // Input-to-octave delay in ms (both analyses line up at this).
  float LatencyMs() const {
    return 1000.0f * (float(total_delay_) / fs_) +
           1000.0f * float((kDecimTaps - 1) / 2 + kInterpTaps / 2) / sr_;
  }

 private:
  static constexpr int kLowPhase = (kLowTaps + kDecim - 1) / kDecim;  // 12

  void SetMode(int m) {
    mode_ = m;
    const Mode& md = kModes[m];
    low_.Configure(fs_ / kDecim, md.low_len, md.low_hop, kLowestHz - 15.0f, kXoverHi + 30.0f, true);
    high_.Configure(fs_, md.high_len, md.high_len / 8, kXoverLo - 30.0f, kHighestHz + 120.0f, false);
    // [M] Line the short analysis up with the long one (in 12 kHz samples):
    // long = 2 x (kLowTaps - 1) / 2 filter delay + 4 x its own latency.
    total_delay_ = (kLowTaps - 1) + kDecim * low_.Latency();
    align_ = total_delay_ - high_.Latency();
    for (float& v : delay_up_) v = 0.0f;
    for (float& v : delay_down_) v = 0.0f;
    for (float& v : low_hist_) v = 0.0f;
    for (float& v : low_up_hist_) v = 0.0f;
    for (float& v : low_down_hist_) v = 0.0f;
    delay_pos_ = low_pos_ = lo_out_pos_ = 0;
    low_phase_ = 0;
    low_up_ = low_down_ = 0.0f;
    num_refs_ = 0;
    hp_in_.z1 = hp_in_.z2 = 0.0f;
  }

  static void DesignLowpass(float* h, int taps, float cutoff, float gain) {
    double sum = 0;
    const double mid = 0.5 * (taps - 1);
    for (int i = 0; i < taps; ++i) {
      const double t = i - mid;
      const double sinc = t == 0 ? 2 * cutoff : std::sin(2 * M_PI * cutoff * t) / (M_PI * t);
      const double a = 2 * M_PI * i / (taps - 1);
      const double win = 0.42 - 0.5 * std::cos(a) + 0.08 * std::cos(2 * a);
      h[i] = float(sinc * win);
      sum += h[i];
    }
    for (int i = 0; i < taps; ++i) h[i] = float(h[i] / sum * gain);
  }

  float Decimate() const {
    float acc = 0.0f;
    const float* x = &decim_hist_[decim_pos_];
    for (int t = 0; t < kDecimTaps; ++t) acc += decim_fir_[kDecimTaps - 1 - t] * x[t];
    return acc;
  }

  // One 12 kHz sample.
  float LowRateStep(float x_in) {
    const float x = hp_in_.Process(x_in);

    // Short analysis, then delay it to line up with the long one.
    ++now_;
    float hu, hd;
    high_.Process(x, low_cut_hz_, now_, 1, refs_, &num_refs_, nullptr, nullptr, hu, hd);
    delay_up_[delay_pos_] = hu;
    delay_down_[delay_pos_] = hd;
    const size_t rd = (delay_pos_ + kDelay - size_t(align_)) & (kDelay - 1);
    float up = delay_up_[rd], down = delay_down_[rd];
    delay_pos_ = (delay_pos_ + 1) & (kDelay - 1);

    // Long analysis at 3 kHz: low-pass, keep every 4th sample, analyse,
    // then back up to 12 kHz (zero-stuffing + the same low-pass, by phase).
    low_hist_[low_pos_] = low_hist_[low_pos_ + kLowTaps] = x;
    if (++low_pos_ == size_t(kLowTaps)) low_pos_ = 0;
    if (low_phase_ == 0) {
      float acc = 0.0f;
      const float* h = &low_hist_[low_pos_];
      for (int t = 0; t < kLowTaps; ++t) acc += low_fir_[kLowTaps - 1 - t] * h[t];
      // This 3 kHz sample is the 12 kHz input from (kLowTaps-1)/2 ago.
      low_.Process(acc, low_cut_hz_, now_ - uint32_t((kLowTaps - 1) / 2), kDecim, nullptr,
                   nullptr, refs_, &num_refs_, low_up_, low_down_);
      low_up_hist_[lo_out_pos_] = low_up_hist_[lo_out_pos_ + kLowPhase] = low_up_;
      low_down_hist_[lo_out_pos_] = low_down_hist_[lo_out_pos_ + kLowPhase] = low_down_;
      if (++lo_out_pos_ == size_t(kLowPhase)) lo_out_pos_ = 0;
    }
    {
      const float* h = &low_phase_fir_[low_phase_][0];
      const float* yu = &low_up_hist_[lo_out_pos_];
      const float* yd = &low_down_hist_[lo_out_pos_];
      float au = 0.0f, ad = 0.0f;
      for (int j = 0; j < kLowPhase; ++j) {
        au += h[j] * yu[j];
        ad += h[j] * yd[j];
      }
      up += au;
      down += ad;
    }
    low_phase_ = (low_phase_ + 1) & (kDecim - 1);

    const float out = switch_fade_.Next() * (level_[0].Next() * hp_down_.Process(down) +
                                             level_[1].Next() * hp_up_.Process(up));
    if (requested_mode_ != mode_ && switch_fade_.Value() < 1e-4f) {
      SetMode(requested_mode_);
      switch_fade_.SetTarget(1.0f);
    }
    return FlushDenormal(out);
  }

  void PushLowRate(float y) {
    interp_hist_[interp_pos_] = interp_hist_[interp_pos_ + kInterpPhase] = y;
    if (++interp_pos_ == size_t(kInterpPhase)) interp_pos_ = 0;
  }

  float Interpolate() const {
    float acc = 0.0f;
    const float* y = &interp_hist_[interp_pos_];
    const float* h = &interp_phase_fir_[phase_][0];
    for (int j = 0; j < kInterpPhase; ++j) acc += h[j] * y[j];
    return acc;
  }

  struct HighPass {  // two one-pole high-passes in a row (12 dB/octave)
    float a = 0.0f, lp1 = 0.0f, lp2 = 0.0f;
    void Init(float hz, float fs) { a = 1.0f - std::exp(-kTwoPi * hz / fs); lp1 = lp2 = 0.0f; }
    float Process(float x) {
      lp1 += a * (x - lp1);
      const float y = x - lp1;
      lp2 += a * (y - lp2);
      return y - lp2;
    }
  };
  // 2nd-order Butterworth high-pass at 55 Hz (as v3): rumble and handling
  // noise are not octaved.
  struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void HighPass(float hz, float fs) {
      const float w = kTwoPi * hz / fs, c = std::cos(w), al = std::sin(w) / (2.0f * 0.7071f);
      const float a0 = 1.0f + al;
      b0 = (1.0f + c) / 2.0f / a0;
      b1 = -(1.0f + c) / a0;
      b2 = b0;
      a1 = -2.0f * c / a0;
      a2 = (1.0f - al) / a0;
      z1 = z2 = 0.0f;
    }
    float Process(float x) {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
  };

  static constexpr size_t kDelay = 1024;  // > longest alignment (~850)

  float sr_ = 48000.0f, fs_ = 12000.0f;
  int mode_ = 0, requested_mode_ = 0;
  bool first_controls_ = true;
  float low_cut_hz_ = 0.0f;
  Analysis<256> low_;    // 3 kHz: 11.7 Hz bins, windows up to 60 ms
  Analysis<1024> high_;  // 12 kHz: 11.7 Hz bins, windows up to 40 ms
  int total_delay_ = 0, align_ = 0;
  uint32_t now_ = 0;  // 12 kHz sample clock
  SubRef refs_[kMaxPeaks];
  int num_refs_ = 0;

  float decim_fir_[kDecimTaps];
  float interp_fir_[kInterpTaps];
  float interp_phase_fir_[kDecim][kInterpPhase];
  float decim_hist_[2 * kDecimTaps];
  float interp_hist_[2 * kInterpPhase];
  size_t decim_pos_ = 0, interp_pos_ = 0;
  int phase_ = 0;

  float low_fir_[kLowTaps];
  float low_phase_fir_[kDecim][kLowPhase];
  float low_hist_[2 * kLowTaps];
  float low_up_hist_[2 * kLowPhase], low_down_hist_[2 * kLowPhase];
  size_t low_pos_ = 0, lo_out_pos_ = 0;
  int low_phase_ = 0;
  float low_up_ = 0.0f, low_down_ = 0.0f;

  float delay_up_[kDelay], delay_down_[kDelay];
  size_t delay_pos_ = 0;

  Biquad hp_in_;
  HighPass hp_down_, hp_up_;
  Smoothed dry_, level_[2], switch_fade_;
};

}  // namespace fx::octave_mr

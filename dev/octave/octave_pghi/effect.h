// octave_pghi: octaves by Phase Gradient Heap Integration.
// Version 8a of the poly-octave comparison.
//
// THE PROBLEM IT ATTACKS
// A phase vocoder has two jobs: decide each output bin's *magnitude*
// (easy: move each peak's lobe to its new frequency) and its *phase*
// (hard). v1 and v7 copy each peak's whole region and give it one phase
// rotation, advanced from the previous frame at the *input* peak bin.
// When a peak moves to a neighbouring bin, or two peaks' regions change
// sizes, that rotation jumps: the output then has small phase
// discontinuities, heard as "phasiness" and fine grit.
//
// THE IDEA (Prusa & Holighaus, "Phase Vocoder Done Right", EUSIPCO 2017;
// real-time form: Prusa & Soendergaard, "Real-time spectrogram inversion
// using phase gradient heap integration", DAFx 2016)
// Phase is something you *integrate*. Its slope along time is the bin's
// frequency; its slope along frequency is (minus) the time position of
// the energy in the frame. Both slopes are known for the shifted output:
//   - along time: r x the partial's measured frequency;
//   - along frequency: the same as the input's at the source bin (an
//     attack must stay where it is in time; only its pitch moves).
// So: start from the loudest bins and integrate outwards, always
// stepping from a bin whose phase is already set to its quietest
// unset neighbour, either forwards in time (from the same bin's phase in
// the last frame) or sideways in frequency (from a neighbour in this
// frame). A max-heap keyed by magnitude picks the order, so errors are
// pushed into quiet bins where they cannot be heard. Bins that were
// silent last frame (new notes) take the input's phase.
//
// Magnitudes are moved per peak with a *fractional* shift (no rounding
// to whole bins), using v7's peak regions.
//
//   in -> 8k -> low-delay STFT -> peaks -> per voice: lobes moved to r f
//      (magnitude, time slope, frequency slope) -> heap integration of
//      the phase -> IFFT -> overlap-add -> 48k
#pragma once
#include "fx/stft_octave.h"

namespace fx::octave_pghi {

using namespace fx::stft_octave;
constexpr size_t kN = 1024;
constexpr size_t kBins = kN / 2 + 1;
constexpr float kTolerance = 1e-4f;  // bins 80 dB below the loudest are left silent
struct Tag {};

struct VoiceState {
  float phase[kBins], freq[kBins], mag[kBins];
};

static Complex g_out[kBins];
static float g_amp[kBins], g_dphi[kBins], g_arg[kBins];
static float g_mag[kBins], g_freq[kBins], g_slope[kBins], g_src_arg[kBins], g_phase[kBins];
static bool g_done[kBins];
static VoiceState g_voice[kVoices];
static uint16_t g_peaks[kBins / 3 + 1];
static float g_heap_key[3 * kBins];
static uint16_t g_heap_val[3 * kBins];

// A fixed-size binary max-heap (no allocation in the audio thread).
class Heap {
 public:
  void Clear() { n_ = 0; }
  bool Empty() const { return n_ == 0; }
  void Push(float key, uint16_t val) {
    size_t i = n_++;
    while (i > 0) {
      const size_t parent = (i - 1) / 2;
      if (g_heap_key[parent] >= key) break;
      g_heap_key[i] = g_heap_key[parent];
      g_heap_val[i] = g_heap_val[parent];
      i = parent;
    }
    g_heap_key[i] = key;
    g_heap_val[i] = val;
  }
  uint16_t Pop() {
    const uint16_t top = g_heap_val[0];
    const float key = g_heap_key[--n_];
    const uint16_t val = g_heap_val[n_];
    size_t i = 0;
    for (;;) {
      size_t c = 2 * i + 1;
      if (c >= n_) break;
      if (c + 1 < n_ && g_heap_key[c + 1] > g_heap_key[c]) ++c;
      if (g_heap_key[c] <= key) break;
      g_heap_key[i] = g_heap_key[c];
      g_heap_val[i] = g_heap_val[c];
      i = c;
    }
    g_heap_key[i] = key;
    g_heap_val[i] = val;
    return top;
  }

 private:
  size_t n_ = 0;
};

class Effect final : public OctaveShell<Effect> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_pghi",
        "Polyphonic octaves: phase vocoder with phase gradient heap integration (v8a).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)", nullptr,
         nullptr},
        {"Latency: up=8 ms mid=16 ms down=32 ms", "Sub low cut: up=off mid=120 Hz down=200 Hz",
         "Octave EQ: up=Terrarium mid=half down=flat"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Setup() { stft_.InitTables(); }

  void Configure(size_t hop) {
    stft_.Configure(hop);
    std::memset(g_voice, 0, sizeof(g_voice));
  }

  float Step(float x) {
    if (stft_.Push(x)) Frame();
    return stft_.Pop();
  }

 private:
  void Frame() {
    float g[kVoices];
    FrameGains(g);
    const Complex* cur = stft_.Cur();
    const Complex* prev = stft_.Prev();
    const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
    const float bin_w = kTwoPi / float(kN), hop = float(stft_.Hop());
    for (size_t k = 0; k < kBins; ++k) {
      g_out[k] = {};
      g_amp[k] = k <= top + 2 ? std::sqrt(Norm2(cur[k])) : 0.0f;
      g_arg[k] = Arg(cur[k]);
    }
    // Phase slope along frequency (bin k -> k+1).
    for (size_t k = 0; k + 1 < kBins; ++k) g_dphi[k] = WrapPi(g_arg[k + 1] - g_arg[k]);
    FindPeaks(top);
    for (int v = 0; v < kVoices; ++v) {
      // 1. Move each peak's lobe to r times its frequency.
      for (size_t k = 0; k < kBins; ++k) g_mag[k] = 0.0f;
      for (size_t p = 0; p < num_peaks_; ++p) {
        const size_t kp = g_peaks[p];
        const size_t lo = p == 0 ? 1 : (g_peaks[p - 1] + kp) / 2 + 1;
        const size_t hi = p + 1 == num_peaks_ ? top : (kp + g_peaks[p + 1]) / 2;
        const float f_bins = PeakFreq(cur, prev, kp, bin_w * hop);
        const float r = kRatio[v];
        const float shift = (r - 1.0f) * f_bins;
        const float gain = g[v] * (v == 1 ? 1.0f : SubLowCut(f_bins * LowRateHz() / float(kN)));
        const long m0 = std::max(1L, long(std::ceil(float(lo) + shift)));
        const long m1 = std::min(long(kBins) - 2, long(std::floor(float(hi) + shift)));
        for (long m = m0; m <= m1; ++m) {
          const float u = float(m) - shift;
          const long i = std::min(long(u), long(kBins) - 2);
          const float fr = u - float(i);
          const float a = gain * ((1.0f - fr) * g_amp[i] + fr * g_amp[i + 1]);
          if (a <= g_mag[m]) continue;  // overlapping lobes: the louder one wins
          g_mag[m] = a;
          g_freq[m] = r * f_bins;
          g_slope[m] = (1.0f - fr) * g_dphi[i] + fr * g_dphi[i + 1];
          g_src_arg[m] = g_arg[fr < 0.5f ? i : i + 1];
        }
      }
      // 2. Integrate the phase.
      Integrate(g_voice[v], bin_w * hop);
      for (size_t m = 1; m + 1 < kBins; ++m)
        if (g_mag[m] > 0.0f) g_out[m] = g_out[m] + Polar(g_mag[m], g_phase[m]);
    }
    stft_.Synthesise(g_out);
  }

  void Integrate(VoiceState& s, float advance_per_bin) {
    float loudest = 0.0f;
    for (size_t m = 0; m < kBins; ++m) loudest = std::fmax(loudest, std::fmax(g_mag[m], s.mag[m]));
    const float tol = kTolerance * loudest;
    constexpr uint16_t kFromPrev = 0x4000, kFromNew = 0x8000;
    heap_.Clear();
    for (size_t m = 0; m < kBins; ++m) {
      g_done[m] = false;
      g_phase[m] = 0.0f;
      if (s.mag[m] > tol && g_mag[m] > tol) heap_.Push(s.mag[m], uint16_t(m) | kFromPrev);
    }
    for (int pass = 0; pass < 2; ++pass) {
      if (pass == 1)  // whatever is left is new: seed it with the input's phase
        for (size_t m = 1; m + 1 < kBins; ++m)
          if (!g_done[m] && g_mag[m] > tol) heap_.Push(g_mag[m], uint16_t(m) | kFromNew);
      while (!heap_.Empty()) {
        const uint16_t e = heap_.Pop();
        const size_t m = e & 0x3fff;
        if (e & (kFromPrev | kFromNew)) {
          if (g_done[m]) continue;
          // Along time: trapezoid rule on the two frames' frequencies.
          g_phase[m] = (e & kFromPrev)
                           ? s.phase[m] + 0.5f * advance_per_bin * (s.freq[m] + g_freq[m])
                           : g_src_arg[m];
          g_done[m] = true;
          heap_.Push(g_mag[m], uint16_t(m));
          continue;
        }
        // Along frequency, to the unset neighbours.
        if (m + 2 < kBins && !g_done[m + 1] && g_mag[m + 1] > tol) {
          g_phase[m + 1] = g_phase[m] + g_slope[m];
          g_done[m + 1] = true;
          heap_.Push(g_mag[m + 1], uint16_t(m + 1));
        }
        if (m > 1 && !g_done[m - 1] && g_mag[m - 1] > tol) {
          g_phase[m - 1] = g_phase[m] - g_slope[m - 1];
          g_done[m - 1] = true;
          heap_.Push(g_mag[m - 1], uint16_t(m - 1));
        }
      }
    }
    for (size_t m = 0; m < kBins; ++m) {
      s.phase[m] = WrapPi(g_phase[m]);
      s.freq[m] = g_freq[m];
      s.mag[m] = g_done[m] ? g_mag[m] : 0.0f;
      if (!g_done[m]) g_mag[m] = 0.0f;
    }
  }

  // The peak's frequency in bins, from the phase advance since the last
  // frame. Averaged over the three loudest bins of the lobe (weighted by
  // power): a neighbouring note's leakage pulls single-bin estimates
  // around, and the error is doubled in the octave up.
  static float PeakFreq(const Complex* cur, const Complex* prev, size_t kp, float rad_per_bin) {
    float sum = 0.0f, wsum = 0.0f;
    for (size_t k = kp - 1; k <= kp + 1; ++k) {
      const float w = Norm2(cur[k]);
      const float dev = WrapPi(Arg(MulConj(cur[k], prev[k])) - rad_per_bin * float(k));
      sum += w * (float(k) + dev / rad_per_bin);
      wsum += w;
    }
    return sum / (wsum + 1e-30f);
  }

  void FindPeaks(size_t top) {
    num_peaks_ = 0;
    const float norm = stft_.PeakNorm();
    for (size_t k = 2; k + 2 < kBins && k <= top; ++k) {
      const float p = g_amp[k] * g_amp[k];
      if (p * norm < 1e-9f) continue;
      if (g_amp[k] > g_amp[k - 1] && g_amp[k] >= g_amp[k + 1] && g_amp[k] > g_amp[k - 2] &&
          g_amp[k] >= g_amp[k + 2])
        g_peaks[num_peaks_++] = uint16_t(k);
    }
  }

  LowDelayStft<kN, Tag> stft_;
  Heap heap_;
  size_t num_peaks_ = 0;
};

}  // namespace fx::octave_pghi

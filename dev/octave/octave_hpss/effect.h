// octave_hpss: v7's low-latency phase vocoder, shifting only what is tonal.
// Version 8c of the poly-octave comparison.
//
// THE IDEA
// A pick attack, a palm mute or fret noise is broadband: it has no
// pitch, so its "octave" is just smeared noise and phasey clicks (the
// Terrarium forum thread calls it a "PEEYOWNG" on palm mutes). Music
// separation research splits sound into harmonic and percussive parts
// with two median filters (Fitzgerald 2010, "Harmonic/percussive
// separation using median filtering"; Driedger, Mueller & Ewert 2014 use
// it to time-stretch the two parts differently):
//   - along time, a tonal partial is steady, a hit is not;
//   - along frequency, a hit is flat (every bin similar), a partial is a
//     narrow peak.
// The time median needs future frames (latency), so only the frequency
// half is used here: each bin is compared with the median of the bins
// around it (every other bin within +-8, 62 Hz each way). A peak far above its neighbourhood is tonal and kept; a bin
// that is no louder than its neighbourhood is noise and is turned down
// (soft mask m = |X|^2 / (|X|^2 + (4 * median)^2)). The octaves are then
// made by v7's peak shifting from the masked spectrum.
//
// THE PRICE (measured): a new note is short inside the frame, so it looks
// broadband at first and the mask holds it back until it has rung for a
// while: at full strength the octaves reach half level after ~25-30 ms
// instead of ~10 ms, and a steady sine loses a few dB. Knob 5 sets the
// strength (the mask never goes below 1 - K5), so you can trade attack
// speed for cleanliness.
//
// A SECOND, OLDER TRICK (from DIY octave-divider forum threads)
// Analog dividers "splutter" when the note fades, so builders impose the
// input's envelope on the output with an expander whose release is faster
// than the envelope's ("Craig Anderton's trick"). Here: below -40 dBFS the
// octaves are expanded 2:1, and the gain falls quickly (10 ms) but the
// envelope that drives it decays slowly (80 ms), so fading notes go
// quiet smoothly instead of crackling.
//
//   in -> 8k -> low-delay STFT -> tonal mask -> peaks -> shift to f/2,
//         2f, f/4 -> overlap-add -> expander (from the input envelope) -> out
#pragma once
#include <algorithm>

#include "fx/stft_octave.h"

namespace fx::octave_hpss {

using namespace fx::stft_octave;
constexpr size_t kN = 1024;
constexpr size_t kBins = kN / 2 + 1;
constexpr float kMaskBeta = 4.0f;   // a bin must beat 4x the median to count as tonal (2, 3, 4, 6 tried; 4 scored best)
constexpr float kGateLevel = 0.01f; // -40 dBFS
struct Tag {};

static Complex g_out[kBins];
static Complex g_masked[kBins];
static float g_mag[kBins];
static float g_theta[2][kVoices][kBins];
static uint16_t g_peaks[kBins / 3 + 1];

class Effect final : public OctaveShell<Effect> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_hpss",
        "Polyphonic octaves: v7 phase vocoder on the tonal part only, plus a fade expander (v8c).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Tonal filter: 0 = off, 1 = full (cleaner, but softer, later attacks)", nullptr},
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
    std::memset(g_theta, 0, sizeof(g_theta));
    theta_cur_ = 0;
    env_ = gate_ = 0.0f;
  }

  float Step(float x) {
    // Input envelope (fast attack, slow 80 ms release) and the expander
    // gain that follows it (2 ms up, 10 ms down).
    const float ax = std::fabs(x);
    env_ += (ax > env_ ? 0.2f : 1.0f / (0.080f * LowRateHz())) * (ax - env_);
    const float target = std::fmin(1.0f, env_ / kGateLevel);
    gate_ += (target > gate_ ? 1.0f / (0.002f * LowRateHz()) : 1.0f / (0.010f * LowRateHz())) *
             (target - gate_);
    if (stft_.Push(x)) Frame();
    return stft_.Pop() * gate_;
  }


 private:
  void Frame() {
    float g[kVoices];
    FrameGains(g);
    const Complex* cur = stft_.Cur();
    const Complex* prev = stft_.Prev();
    const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
    Mask(cur, top);
    for (auto& z : g_out) z = {};
    FindPeaks(top);
    ShiftPeaks(cur, prev, g, top);
    stft_.Synthesise(g_out);
    theta_cur_ ^= 1;
  }

  void Mask(const Complex* cur, size_t top) {
    // K5 = strength: 0 = off, 1 = full (see the header).
    TonalMask(cur, g_masked, g_mag, kBins, top, kMaskBeta, 1.0f - Knob5());
  }

  void FindPeaks(size_t top) {
    num_peaks_ = 0;
    const float norm = stft_.PeakNorm();
    for (size_t k = 2; k + 2 < kBins && k <= top; ++k) {
      const float p = Norm2(g_masked[k]);
      if (p * norm < 1e-9f) continue;
      if (p > Norm2(g_masked[k - 1]) && p >= Norm2(g_masked[k + 1]) && p > Norm2(g_masked[k - 2]) &&
          p >= Norm2(g_masked[k + 2]))
        g_peaks[num_peaks_++] = uint16_t(k);
    }
  }

  // v7's peak shifting (Laroche & Dolson): each peak's region is moved
  // to r times its frequency, its phase advancing r times as fast.
  void ShiftPeaks(const Complex* cur, const Complex* prev, const float* g, size_t top) {
    const float bin_w = kTwoPi / float(kN), hop = float(stft_.Hop());
    const int tp = theta_cur_ ^ 1, tn = theta_cur_;
    for (size_t p = 0; p < num_peaks_; ++p) {
      const size_t kp = g_peaks[p];
      const size_t lo = p == 0 ? 1 : (g_peaks[p - 1] + kp) / 2 + 1;
      const size_t hi = p + 1 == num_peaks_ ? top : (kp + g_peaks[p + 1]) / 2;

      const Complex x = cur[kp];
      const float dev = WrapPi(Arg(MulConj(x, prev[kp])) - bin_w * float(kp) * hop);
      const float w = bin_w * float(kp) + dev / hop;
      const float f_bins = w / bin_w, f_hz = w * LowRateHz() / kTwoPi;
      for (int v = 0; v < kVoices; ++v) {
        const float r = kRatio[v];
        const long target = std::lround(f_bins * r);
        if (target < 1 || target > long(kBins) - 2) continue;
        const long shift = target - long(kp);
        const float theta = WrapPi(g_theta[tp][v][kp] + (r - 1.0f) * w * hop);
        const float gain = g[v] * (v == 1 ? 1.0f : SubLowCut(f_hz));
        const Complex rot = Polar(gain, theta);
        for (size_t k = lo; k <= hi; ++k) {
          g_theta[tn][v][k] = theta;
          const long j = long(k) + shift;
          if (j < 1 || j > long(kBins) - 2) continue;
          g_out[j] = g_out[j] + rot * g_masked[k];
        }
      }
    }
  }

  LowDelayStft<kN, Tag> stft_;
  size_t num_peaks_ = 0;
  int theta_cur_ = 0;
  float env_ = 0.0f, gate_ = 0.0f;
};

}  // namespace fx::octave_hpss

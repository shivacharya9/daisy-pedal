// octave_fb: polyphonic octave down + octave up with a complex filterbank.
// Version 2 of the poly-octave comparison (v1 is octave_pv).
//
// THE IDEA (after Thuillier 2016, "Real-time polyphonic octave doubling for
// the guitar", Aalto University)
// Split the guitar into 42 narrow frequency bands. If a band is narrow
// enough, it holds at most one partial of one note: a single sine wave. A
// single sine is easy to shift by an octave *without knowing its pitch*:
// write the band as a complex number z = |z| e^(i theta) (an "analytic"
// signal: a rotating arrow whose length is the loudness and whose angle is
// the phase), then
//   octave up:   keep |z|, double the angle   ->  z * (z / |z|)
//   octave down: keep |z|, halve the angle    ->  a square root of z
// Doubling the angle doubles how fast it spins, i.e. doubles the frequency.
// Do that in every band, add the bands up: every note of a chord moves.
// No frames, no FFT: the latency is just the filters' own delay, a few ms
// for most notes (more for the lowest ones, see below).
//
//   in -+--------------------------------------------- x dry ----------> + -> limit -> out
//       |                                                                ^
//       +-> low-pass, 48k -> 12k -> 42 complex band-pass filters        |
//             each band: phase-correct -> double angle (up)             |
//                                      -> halve angle  (down)           |
//             sum bands -> x envelope match -> x levels -> 12k -> 48k --+
//
// THREE DETAILS THAT MAKE IT WORK
// 1. Running at 12 kHz. The octaves only need the guitar's 50 Hz - 2.4 kHz
//    (the octave up of 2.4 kHz is already 4.8 kHz). Low-passing and keeping
//    every 4th sample makes the filterbank 4x cheaper, and it is the
//    "band-limit the octave-up input" clean-up for free: pick noise and
//    fizz above ~3 kHz never get doubled.
// 2. Phase correction. A sine sits in 2-3 overlapping bands, and each band's
//    filter shifts its phase a different amount. Doubling would double those
//    differences until neighbouring bands cancel. So each band first
//    measures its sine's frequency (how far the arrow turned since the last
//    sample) and undoes its own filter's phase shift at that frequency. Then
//    all bands agree on the phase, and their doubled/halved versions add up.
// 3. Choosing the square root. Every number has two square roots (w and
//    -w), and picking the wrong one flips the octave-down's sign: a click.
//    Each band picks the root closest to what it and its neighbours output
//    a moment ago, which keeps it continuous in time and in step with its
//    neighbours.
//
// CLEAN-UP BUILT IN
// - Sub low cut (Toggle 2): drop the octave-down of bands below 120/200 Hz.
// - Envelope match (Knob 4): the narrow low bands react slowly and ring
//   after the note stops. This compares the octaves' envelope with the dry
//   guitar's and nudges the octave level towards it: punchier attacks,
//   tighter release.
//
// LIMITS
// - Two partials in one band (close notes in a chord) multiply into extra
//   tones: a slight roughness, the filterbank's version of the PV's blur.
// - Latency depends on pitch: a narrow band needs time. About 25 ms at the
//   low E, under 10 ms from ~300 Hz up. The PV is 27-107 ms for every note.
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex and its operators
#include "fx/smooth.h"

namespace fx::octave_fb {

constexpr int kDecim = 4;            // 48 kHz -> 12 kHz
constexpr float kLowHz = 50.0f;      // lowest band centre
constexpr float kHighHz = 2400.0f;   // highest band centre
constexpr float kBandsPerErb = 2.0f; // band density (see Init)
constexpr float kBandwidth = 0.7f;   // each band's width, in ERBs
constexpr int kMaxBands = 48;
constexpr int kDecimTaps = 37;       // anti-alias filter before 48k -> 12k
constexpr int kInterpTaps = 96;      // anti-image filter after 12k -> 48k
constexpr int kInterpPhase = kInterpTaps / kDecim;

// ERB = "equivalent rectangular bandwidth": how wide the ear's own filters
// are at frequency f (Glasberg & Moore). Spacing bands on the ERB scale
// gives narrow bands in the bass, where guitar partials are close together,
// and wider (faster) bands higher up.
inline float Erb(float hz) { return 24.7f * (4.37f * hz / 1000.0f + 1.0f); }
inline float ErbRate(float hz) { return 21.4f * std::log10(4.37f * hz / 1000.0f + 1.0f); }
inline float FromErbRate(float e) { return (std::pow(10.0f, e / 21.4f) - 1.0f) * 1000.0f / 4.37f; }

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_fb",
        "Polyphonic octave down + up, complex filterbank (v2). ~5-25 ms.",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)",
         "Envelope match (0 = natural, 1 = follows your picking)", nullptr,
         nullptr},
        {nullptr, "Sub low cut: up=off mid=120 Hz down=200 Hz", nullptr},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    const float fs = sr_ / kDecim;
    fs_ = fs;

    // ---- Bands: centres every 1/kBandsPerErb ERB from kLowHz to kHighHz.
    num_bands_ = 0;
    for (float e = ErbRate(kLowHz); e <= ErbRate(kHighHz) + 1e-3f && num_bands_ < kMaxBands;
         e += 1.0f / kBandsPerErb) {
      Band& b = bands_[num_bands_++];
      b.hz = FromErbRate(e);
      // A complex one-pole filter y = g x + p y, with pole p = r e^(i w):
      // a resonance at w whose width is set by how close r is to 1.
      // Two in a row (a "2-pole" band) give steeper sides.
      const float r = std::exp(-kPi * kBandwidth * Erb(b.hz) / fs);
      const float w = kTwoPi * b.hz / fs;
      b.p = {r * std::cos(w), r * std::sin(w)};
      b.g = 1.0f - r;
    }
    // Normalise: a sine at f shows up in neighbouring bands with total
    // magnitude S(f) = sum |H_k(f)|. Average S over the range (it varies by
    // ~2 dB) and divide by it, so an octave comes out at the input's level.
    double sum = 0;
    int count = 0;
    for (float hz = 100.0f; hz < 2000.0f; hz *= 1.01f, ++count) {
      const Complex e = {std::cos(kTwoPi * hz / fs), -std::sin(kTwoPi * hz / fs)};
      for (int k = 0; k < num_bands_; ++k) {
        const Band& b = bands_[k];
        const Complex d = Complex{1.0f, 0.0f} - b.p * e;  // H = (g / d)^2
        sum += b.g * b.g / Norm2(d);
      }
    }
    norm_ = float(count / sum);

    // ---- Resampling filters: windowed-sinc low-pass (Blackman window).
    DesignLowpass(decim_fir_, kDecimTaps, 6000.0f / sr_, 1.0f);
    DesignLowpass(interp_fir_, kInterpTaps, 6000.0f / sr_, float(kDecim));
    // Split into 4 "phases", reversed to match the oldest-first history:
    // output phase q uses taps q, q+4, q+8, ... (the zeros are skipped).
    for (int q = 0; q < kDecim; ++q)
      for (int j = 0; j < kInterpPhase; ++j)
        interp_phase_fir_[q][j] = interp_fir_[(kInterpPhase - 1 - j) * kDecim + q];

    dry_.Init(sr_, 20.0f, 0.5f);
    level_[0].Init(fs, 20.0f, 0.5f);
    level_[1].Init(fs, 20.0f, 0.5f);
    match_.Init(fs, 20.0f, 0.5f);
    hp_down_.Init(12.0f, fs);
    hp_up_.Init(40.0f, fs);
    low_cut_hz_ = 0.0f;
    UpdateLowCut();
    Reset();
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    level_[0].SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    level_[1].SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    match_.SetTarget(MapLin(c.knob[3], 0.0f, 1.0f));
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    const float cut = kLowCut[int(c.toggle[1])];
    if (cut != low_cut_hz_) {
      low_cut_hz_ = cut;
      UpdateLowCut();
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      // Each sample is stored twice, kDecimTaps apart, so the newest
      // kDecimTaps samples are always one contiguous run (no wrap-around
      // checks in the filter loop).
      decim_hist_[decim_pos_] = decim_hist_[decim_pos_ + kDecimTaps] = x;
      if (++decim_pos_ == kDecimTaps) decim_pos_ = 0;
      // Every 4th input sample: run the filterbank once at 12 kHz.
      if (++phase_ == kDecim) {
        phase_ = 0;
        PushLowRate(LowRateStep(Decimate()));
      }
      const float octaves = Interpolate();
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + octaves);
      out_r[i] = SoftLimit(dry * in_r[i] + octaves);
    }
    // Decaying IIR states end up as tiny "denormal" numbers: flush them.
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      if (Norm2(b.s2) < 1e-24f && Norm2(b.s1) < 1e-24f) {
        b.s1 = b.s2 = b.z_prev = b.down = {};
        b.inv_mag_prev = 0.0f;
      }
    }
  }

  int NumBands() const { return num_bands_; }

 private:
  struct Band {
    float hz = 0.0f;
    Complex p;              // pole
    float g = 0.0f;         // input gain, 1 - r: unity gain at the centre
    Complex s1, s2;         // filter states
    Complex z_prev;         // last band output, for the frequency estimate
    float inv_mag_prev = 0.0f;  // 1 / |z_prev| (0 = no previous)
    Complex down;           // last octave-down output (picks the sqrt sign)
    float down_weight = 1.0f;  // sub low cut for this band
  };

  void Reset() {
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      b.s1 = b.s2 = b.z_prev = b.down = {};
      b.inv_mag_prev = 0.0f;
    }
    for (float& v : decim_hist_) v = 0.0f;
    for (float& v : interp_hist_) v = 0.0f;
    decim_pos_ = interp_pos_ = 0;
    phase_ = 0;
    env_dry_ = env_oct_ = 0.0f;
    env_gain_ = 1.0f;
    hp_down_.lp1 = hp_down_.lp2 = hp_up_.lp1 = hp_up_.lp2 = 0.0f;
  }

  void UpdateLowCut() {
    // 4th-order Butterworth high-pass magnitude at each band's centre.
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      if (low_cut_hz_ <= 0.0f) {
        b.down_weight = 1.0f;
      } else {
        const float x = b.hz / low_cut_hz_;
        const float x4 = x * x * x * x;
        b.down_weight = x4 / std::sqrt(1.0f + x4 * x4);
      }
    }
  }

  // Windowed-sinc low-pass FIR: cutoff in cycles/sample at the 48 kHz rate.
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
    const float* x = &decim_hist_[decim_pos_];  // oldest .. newest
    for (int t = 0; t < kDecimTaps; ++t) acc += decim_fir_[kDecimTaps - 1 - t] * x[t];
    return acc;
  }

  // One 12 kHz sample through the filterbank; returns the scaled octaves.
  float LowRateStep(float x) {
    Complex sum_up, sum_down;
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      // Band-pass (2 complex poles). The x2 makes |z| equal to the sine's
      // amplitude: a real sine is half positive, half negative frequency,
      // and the band only keeps the positive half.
      b.s1 = b.g * Complex{x, 0.0f} + b.p * b.s1;
      b.s2 = b.g * b.s1 + b.p * b.s2;
      const Complex z = 2.0f * b.s2;
      const float mag2 = Norm2(z);
      if (mag2 < 1e-14f) {
        b.z_prev = z;
        b.inv_mag_prev = 0.0f;
        b.down = {};
        continue;
      }
      const float mag = std::sqrt(mag2);
      const float inv_mag = 1.0f / mag;
      Complex unit = inv_mag * z;  // the arrow's direction, length 1

      // Phase correction. u = how far the arrow turned since last sample,
      // as a unit complex number e^(i w). The band's filter H(w) = (g/d)^2
      // with d = 1 - p e^(-iw) shifted the phase by -2 arg(d); multiplying
      // by d^2 / |d|^2 (length 1) undoes it. No trig needed.
      if (b.inv_mag_prev > 0.0f) {
        const Complex u = (inv_mag * b.inv_mag_prev) * (z * Conj(b.z_prev));
        const Complex d = Complex{1.0f, 0.0f} - b.p * Conj(u);
        unit = (1.0f / Norm2(d)) * (unit * (d * d));
      }
      b.z_prev = z;
      b.inv_mag_prev = inv_mag;

      // Octave up: same length, doubled angle (unit * unit).
      sum_up = sum_up + mag * (unit * unit);

      // Octave down: same length, halved angle. The half-angle arrow is the
      // direction of (unit + 1), the bisector between 0 degrees and the
      // arrow. Then pick the sign (w or -w) closest to the recent outputs
      // of this band and its neighbours.
      const float len2 = 2.0f + 2.0f * unit.re;  // |unit + 1|^2
      Complex half = len2 > 1e-6f
                         ? (mag / std::sqrt(len2)) * Complex{1.0f + unit.re, unit.im}
                         : Complex{0.0f, mag};
      Complex ref = b.down;
      if (k > 0) ref = ref + bands_[k - 1].down;
      if (k + 1 < num_bands_) ref = ref + bands_[k + 1].down;
      if (half.re * ref.re + half.im * ref.im < 0.0f) half = -1.0f * half;
      b.down = half;
      sum_down = sum_down + b.down_weight * half;
    }

    // Only the real part is sound (the imaginary part is the same signal
    // shifted 90 degrees).
    // High-pass both voices (gentle, 40 Hz and 12 Hz). Squaring a band that
    // also caught a little of the sine's negative-frequency twin makes a DC
    // offset in the octave up; the sub's one just removes subsonic rumble.
    const float down = hp_down_.Process(sum_down.re * norm_);
    const float up = hp_up_.Process(sum_up.re * norm_);

    // Envelope match: peak followers (1 ms attack, 50 ms release) on the dry
    // (band-limited) guitar and on the octaves. Their ratio says how far the
    // octaves lag or ring compared with the playing.
    Follow(env_dry_, std::fabs(x));
    Follow(env_oct_, std::fabs(down) + std::fabs(up));
    const float ratio = env_oct_ > 1e-6f ? Clamp(env_dry_ / env_oct_, 0.0f, 2.0f) : 1.0f;
    const float m = match_.Next();
    env_gain_ += 0.02f * ((1.0f + m * (ratio - 1.0f)) - env_gain_);  // ~4 ms glide

    const float out = env_gain_ * (level_[0].Next() * down + level_[1].Next() * up);
    return FlushDenormal(out);
  }

  void Follow(float& env, float v) const {
    const float a = v > env ? 0.08f : 0.0017f;  // ~1 ms attack, ~50 ms release at 12 kHz
    env += a * (v - env);
  }

  void PushLowRate(float y) {
    interp_hist_[interp_pos_] = interp_hist_[interp_pos_ + kInterpPhase] = y;
    if (++interp_pos_ == size_t(kInterpPhase)) interp_pos_ = 0;
  }

  // Polyphase interpolation: the 12 kHz stream padded with 3 zeros between
  // samples, then low-passed. Only the non-zero samples are multiplied, so
  // each output uses 96 / 4 = 24 taps.
  float Interpolate() const {
    float acc = 0.0f;
    const float* y = &interp_hist_[interp_pos_];  // oldest .. newest
    const float* h = &interp_phase_fir_[phase_][0];
    for (int j = 0; j < kInterpPhase; ++j) acc += h[j] * y[j];
    return acc;
  }

  float sr_ = 48000.0f, fs_ = 12000.0f;
  Band bands_[kMaxBands];
  int num_bands_ = 0;
  float norm_ = 1.0f;
  float low_cut_hz_ = 0.0f;

  float decim_fir_[kDecimTaps];
  float interp_fir_[kInterpTaps];
  float interp_phase_fir_[kDecim][kInterpPhase];
  float decim_hist_[2 * kDecimTaps];
  float interp_hist_[2 * kInterpPhase];
  size_t decim_pos_ = 0, interp_pos_ = 0;
  int phase_ = 0;

  // 2nd-order (two one-pole) high-pass, for the octave outputs.
  struct HighPass {
    float a = 0.0f, lp1 = 0.0f, lp2 = 0.0f;
    void Init(float hz, float fs) { a = 1.0f - std::exp(-kTwoPi * hz / fs); lp1 = lp2 = 0.0f; }
    float Process(float x) {
      lp1 += a * (x - lp1);
      const float y = x - lp1;
      lp2 += a * (y - lp2);
      return y - lp2;
    }
  };
  HighPass hp_down_, hp_up_;

  float env_dry_ = 0.0f, env_oct_ = 0.0f, env_gain_ = 1.0f;
  Smoothed dry_, level_[2], match_;
};

}  // namespace fx::octave_fb

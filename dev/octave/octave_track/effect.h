// octave_track: polyphonic octave down + up, partial-tracking filterbank.
// Version 3 of the poly-octave comparison: v2 (octave_fb) made cleaner.
//
// WHY v1 AND v2 ARTIFACT
// Both treat "one analysis slot" (an FFT peak in v1, a filter band in v2)
// as one sine wave. On guitar chords that is often false: an E power chord
// has partials only 41 Hz apart, and in a G chord the 5th harmonic of G2
// (490 Hz) and the 4th of B2 (494 Hz) are 4 Hz apart. When two partials
// share a slot:
//   - octave up (squaring) also makes their *sum* frequency: an extra,
//     out-of-place tone ("intermodulation");
//   - octave down (square root) of two beating partials jumps whenever the
//     beat passes through zero: crackle.
// Measured on pure-harmonic test chords, the "wrong" energy was only 2-20 dB
// below the octave in v1 (2048) and v2.
//
// WHAT v3 CHANGES (each step is marked in the code)
//   [A] Guitar-only input: high-pass 55 Hz, and only 60 Hz - 1.4 kHz is
//       octaved (guitar fundamentals reach 1.32 kHz at the 24th fret). The
//       densely packed upper harmonics, where most collisions happen, are
//       left to the dry signal.
//   [B] Denser and (optionally) sharper bands: 3 per ERB, with 2 or 4 poles
//       (Toggle 1), so more partials get a band to themselves. Sharper
//       bands are cleaner but slower: you choose.
//   [C] One band per partial ("ownership"). Each band measures the exact
//       frequency it hears. Only the band whose centre is closest to that
//       frequency plays it (with a smooth hand-over between neighbours), at
//       the amplitude corrected for the filter's response. Bands that only
//       catch the edge of a neighbour's partial stay silent, and partials
//       are no longer summed from several bands with slightly different
//       errors.
//   [D] Stability gate. A band holding one partial measures a steady
//       frequency; a band holding two measures a wobbling one. Wobbling
//       bands are turned down: a little missing content instead of
//       crackle. Used in the balanced and clean modes only (see Mode).
//   [E] Pick-attack duck (Knob 4): for ~15 ms after a pick attack the
//       octaves dip, so the noise of the attack is not octaved into grit.
// From v2 it keeps: the 12 kHz internal rate, the per-band phase
// correction, the sign-tracked square root, and the sub low cut.
//
//   in -+------------------------------------------------ x dry --------> + -> limit -> out
//       |                                                                 ^
//       +-> low-pass, 48k -> 12k -> [A] 55 Hz high-pass -> 49 bands [B]  |
//             each band: phase-correct, [C] own? [D] steady? -> up, down  |
//             sum -> high-pass -> [E] attack duck -> levels -> 12k -> 48k-+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex and its operators
#include "fx/smooth.h"

namespace fx::octave_track {

constexpr int kDecim = 4;              // 48 kHz -> 12 kHz
constexpr float kLowHz = 60.0f;        // [A] lowest band centre
constexpr float kHighHz = 1400.0f;     // [A] highest band centre (24th fret high E = 1319 Hz)
constexpr float kBandsPerErb = 3.0f;   // [B] band density
// [B] Toggle 1 picks the band shape. Sharper bands separate close partials
// better but take longer to respond (a filter that tells 82 Hz from 123 Hz
// must listen for a while): the clean/fast trade-off, measured on test
// chords (half-level time for a low E / A4 note, and how far below the
// octave the "wrong" sound sits):
//   up   fast:     2 poles, 0.7 ERB   ~9 ms / 4 ms   9-18 dB (sub), 3-6 dB (up)
//   mid  balanced: 4 poles, 1.2 ERB  ~18 ms / 7 ms  12-31 dB, 5-20 dB
//   down clean:    4 poles, 0.8 ERB  ~24 ms / 11 ms 17-39 dB, 10-29 dB
struct Mode {
  int poles;
  float bandwidth_erb;  // width of each one-pole, in ERBs
  float avg_ms;         // frequency-average time (see [C])
  // [D] Frequency wobble (rms deviation of the measured frequency from its
  // average, rad/sample) at which a band is turned down to half; 0 = no
  // gate. 1e-3 is ~1.9 Hz rms at 12 kHz. Measured on test chords: in clean
  // mode the gate makes the sub up to 7 dB cleaner for ~1.5 dB of level.
  // The wide fast-mode bands hold two partials so often that the gate only
  // made the octaves 7 dB quieter, no cleaner, so it is off there.
  float wobble_gate;
};
constexpr Mode kModes[3] = {
    {2, 0.7f, 2.0f, 0.0f}, {4, 1.2f, 4.0f, 3e-3f}, {4, 0.8f, 4.0f, 1e-3f}};
constexpr int kMaxPoles = 4;
constexpr int kMaxBands = 64;
constexpr int kDecimTaps = 37;
constexpr int kInterpTaps = 96;
constexpr int kInterpPhase = kInterpTaps / kDecim;

inline float Erb(float hz) { return 24.7f * (4.37f * hz / 1000.0f + 1.0f); }
inline float ErbRate(float hz) { return 21.4f * std::log10(4.37f * hz / 1000.0f + 1.0f); }
inline float FromErbRate(float e) { return (std::pow(10.0f, e / 21.4f) - 1.0f) * 1000.0f / 4.37f; }

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_track",
        "Polyphonic octave down + up, partial-tracking filterbank (v3).",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)",
         "Pick-attack duck (0 = off, 1 = octaves dip 15 ms on each attack)",
         nullptr, nullptr},
        {"Tracking: up=fast (~9 ms) mid=balanced (~18 ms) down=clean (~24 ms)",
         "Sub low cut: up=off mid=120 Hz down=200 Hz", nullptr},
        nullptr,
        0.4f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    const float fs = sr_ / kDecim;
    fs_ = fs;

    num_bands_ = 0;
    for (float e = ErbRate(kLowHz); e <= ErbRate(kHighHz) + 1e-3f && num_bands_ < kMaxBands;
         e += 1.0f / kBandsPerErb) {
      Band& b = bands_[num_bands_++];
      b.hz = FromErbRate(e);
      const float w = kTwoPi * b.hz / fs;
      b.centre = {std::cos(w), std::sin(w)};
    }
    // [C] Hand-over zone: a band plays partials up to one neighbour-spacing
    // away from its centre, fading out as the neighbour fades in.
    for (int k = 0; k < num_bands_; ++k) {
      const float lo = k > 0 ? bands_[k - 1].hz : 2 * bands_[0].hz - bands_[1].hz;
      const float hi = k + 1 < num_bands_ ? bands_[k + 1].hz
                                          : 2 * bands_[k].hz - bands_[k - 1].hz;
      bands_[k].spacing_lo = kTwoPi * (bands_[k].hz - lo) / fs;  // rad/sample
      bands_[k].spacing_hi = kTwoPi * (hi - bands_[k].hz) / fs;
    }

    DesignLowpass(decim_fir_, kDecimTaps, 6000.0f / sr_, 1.0f);
    DesignLowpass(interp_fir_, kInterpTaps, 6000.0f / sr_, float(kDecim));
    for (int q = 0; q < kDecim; ++q)
      for (int j = 0; j < kInterpPhase; ++j)
        interp_phase_fir_[q][j] = interp_fir_[(kInterpPhase - 1 - j) * kDecim + q];

    dry_.Init(sr_, 20.0f, 0.5f);
    level_[0].Init(fs, 20.0f, 0.5f);
    level_[1].Init(fs, 20.0f, 0.5f);
    duck_depth_.Init(fs, 20.0f, 0.5f);
    hp_in_.HighPass(55.0f, fs);
    hp_down_.Init(12.0f, fs);
    hp_up_.Init(40.0f, fs);
    level_a_ = 1.0f - std::exp(-1.0f / (0.03f * fs));      // 30 ms
    fast_att_ = 1.0f - std::exp(-1.0f / (0.0005f * fs));   // 0.5 ms
    fast_rel_ = 1.0f - std::exp(-1.0f / (0.005f * fs));    // 5 ms
    slow_a_ = 1.0f - std::exp(-1.0f / (0.05f * fs));       // 50 ms
    duck_rec_ = 1.0f - std::exp(-1.0f / (0.015f * fs));    // 15 ms
    switch_fade_.Init(fs, 2.0f, 1.0f);
    low_cut_hz_ = 0.0f;
    UpdateLowCut();
    SetMode(0);
    requested_mode_ = 0;
    first_controls_ = true;
    Reset();
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    level_[0].SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    level_[1].SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    duck_depth_.SetTarget(MapLin(c.knob[3], 0.0f, 1.0f));
    // Changing the band shape restarts the filterbank: fade out first.
    requested_mode_ = int(c.toggle[0]);
    switch_fade_.SetTarget(requested_mode_ == mode_ ? 1.0f : 0.0f);
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    const float cut = kLowCut[int(c.toggle[1])];
    if (cut != low_cut_hz_) {
      low_cut_hz_ = cut;
      UpdateLowCut();
    }
    // At power-up there is nothing to fade from: start at the knob
    // positions and in the chosen mode, instead of gliding from defaults.
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      level_[0].Snap(level_[0].Target());
      level_[1].Snap(level_[1].Target());
      duck_depth_.Snap(duck_depth_.Target());
      if (requested_mode_ != mode_) SetMode(requested_mode_);
      switch_fade_.Snap(1.0f);
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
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
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      if (Norm2(b.s[0]) < 1e-24f && Norm2(b.s[poles_ - 1]) < 1e-24f) b.Clear();
    }
  }

  int NumBands() const { return num_bands_; }
  int ModeIndex() const { return mode_; }

 private:
  struct Band {
    float hz = 0.0f;
    Complex p, centre;      // pole, and e^(i w_centre)
    float g = 0.0f;
    float spacing_lo = 0.0f, spacing_hi = 0.0f;
    Complex s[kMaxPoles];
    Complex z_prev, turn_avg1, turn_avg2;
    float wobble = 0.0f;
    float power = 0.0f;     // slow average of |z|^2 (onset detection)
    Complex down;           // last octave-down output (unweighted)
    float weight = 0.0f;    // last ownership x stability weight
    float static_weight = 0.0f;  // weight, refreshed every 4th sample
    Complex rot = {1.0f, 0.0f};  // filter phase correction
    float gain_fix = 1.0f;       // filter gain correction
    float down_weight = 1.0f;
    void Clear() {
      for (Complex& v : s) v = {};
      z_prev = turn_avg1 = turn_avg2 = down = {};
      wobble = weight = power = static_weight = 0.0f;
      rot = {1.0f, 0.0f};
      gain_fix = 1.0f;
    }
  };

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

  void SetMode(int m) {
    mode_ = m;
    const Mode& md = kModes[m];
    poles_ = md.poles;
    gate_ = md.wobble_gate;
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      const float r = std::exp(-kPi * md.bandwidth_erb * Erb(b.hz) / fs_);
      const float w = kTwoPi * b.hz / fs_;
      b.p = {r * std::cos(w), r * std::sin(w)};
      b.g = 1.0f - r;  // unity gain at the centre, per pole
      b.Clear();
    }
    u_avg_a_ = 1.0f - std::exp(-1.0f / (0.001f * md.avg_ms * fs_));
    wobble_a_ = 1.0f - std::exp(-1.0f / (0.005f * fs_ / 4.0f));  // 5 ms at 3 kHz
  }

  void Reset() {
    for (int k = 0; k < num_bands_; ++k) bands_[k].Clear();
    for (float& v : decim_hist_) v = 0.0f;
    for (float& v : interp_hist_) v = 0.0f;
    decim_pos_ = interp_pos_ = 0;
    phase_ = 0;
    env_fast_ = env_slow_ = 0.0f;
    duck_ = 1.0f;
    loudest_ = 0.0f;
    hp_in_.z1 = hp_in_.z2 = 0.0f;
  }

  void UpdateLowCut() {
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

  // [C] Ownership: 1 at the band's centre, fading smoothly to 0 at the
  // neighbour's centre. smoothstep(t) + smoothstep(1 - t) = 1, so two
  // neighbours that hear the same partial hand it over without a level dip.
  static float Ownership(float offset, float spacing) {
    const float t = std::fabs(offset) / spacing;
    if (t >= 1.0f) return 0.0f;
    return 1.0f - t * t * (3.0f - 2.0f * t);
  }

  // Ownership [C], wobble [D] and the filter corrections for one band,
  // from its averaged frequency. Called every 4th sample per band.
  void UpdateControl(Band& b, Complex turn, float mag2, float floor) const {
    b.static_weight = 0.0f;
    // Offset of the averaged frequency from the band centre, in rad/sample.
    // For small angles, angle(v) ~ v.im / v.re. Bands more than 60 dB below
    // the loudest band only hold leakage and noise.
    const Complex v = b.turn_avg2 * Conj(b.centre);
    if (mag2 <= floor || v.re <= 0.0f || v.im * v.im >= 0.75f * v.re * v.re) {
      b.wobble = 0.0f;
      return;
    }
    const float off = v.im / v.re;
    float weight = Ownership(off, off < 0.0f ? b.spacing_lo : b.spacing_hi);
    if (weight <= 0.0f) {
      b.wobble = 0.0f;
      return;
    }
    const float t2 = Norm2(turn), ta2 = Norm2(b.turn_avg2);
    if (t2 < 1e-30f || ta2 < 1e-30f) return;
    const Complex u = (1.0f / std::sqrt(t2)) * turn;
    const Complex ua = (1.0f / std::sqrt(ta2)) * b.turn_avg2;

    // [D] Wobble: how far the instantaneous frequency strays from its
    // average (rms, smoothed over ~5 ms). One partial: ~0.5 Hz of jitter.
    // Two partials beating in the band: it swings by tens of Hz at the beat
    // rate. Capped at 10x the gate point, so after a note change the gate
    // re-opens within ~10 ms.
    if (gate_ > 0.0f) {
      const float dev = std::sqrt(Norm2(u - ua));
      b.wobble += wobble_a_ * ((dev < 10.0f * gate_ ? dev : 10.0f * gate_) - b.wobble);
      // Only the wobble above half the gate point counts: a clean single
      // partial still shows ~2-3e-4 of jitter (from the filter's
      // negative-frequency leakage), and that must not turn it down.
      const float excess = b.wobble > 0.5f * gate_ ? b.wobble - 0.5f * gate_ : 0.0f;
      weight *= gate_ / (gate_ + excess);
    }

    // Phase and level correction, from the averaged frequency: the filter's
    // phase changes steeply with frequency, so correcting with the jittery
    // instantaneous estimate would add more error than it removes. Each
    // pole is g/d with d = 1 - p e^(-iw): undo its phase with d/|d| and its
    // gain with |d|/g, once per pole. Only one band plays each partial now,
    // so it must play it at full size.
    const Complex d = Complex{1.0f, 0.0f} - b.p * Conj(ua);
    const float dd = Norm2(d);
    const Complex dn = (1.0f / std::sqrt(dd)) * d;
    Complex rot = dn;
    for (int j = 1; j < poles_; ++j) rot = rot * dn;
    b.rot = rot;
    const float pair_fix = dd / (b.g * b.g);  // (|d|/g)^2: two poles' worth
    const float gain_fix = poles_ == 4 ? pair_fix * pair_fix : pair_fix;
    b.gain_fix = gain_fix < 4.0f ? gain_fix : 4.0f;
    b.static_weight = weight;
  }

  float LowRateStep(float x_in) {
    const float x = hp_in_.Process(x_in);  // [A]
    Complex sum_up, sum_down;
    const float floor = 1e-6f * loudest_ + 1e-10f;  // from the last sample
    float loudest = 0.0f;
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      // Band-pass: poles_ complex one-pole filters in a row.
      Complex in = {x, 0.0f};
      for (int j = 0; j < poles_; ++j) in = b.s[j] = b.g * in + b.p * b.s[j];
      const Complex z = 2.0f * in;

      // Frequency this band hears: how far z turned since the last sample.
      // turn = z * conj(z_prev) points at angle w (rad/sample); its length
      // (|z|^2) does not matter for the angle, so no division is needed.
      const Complex turn = z * Conj(b.z_prev);
      b.z_prev = z;
      const float mag2 = Norm2(z);

      // A new note in this band (power jumps well above its recent level):
      // restart the frequency average from the new frequency instead of
      // gliding there from the old one.
      b.power += level_a_ * (mag2 - b.power);
      if (mag2 > 9.0f * b.power + 1e-8f) b.turn_avg1 = b.turn_avg2 = turn;

      // [C] The measured frequency jitters a little (the band also catches
      // a trace of the sine's negative-frequency twin, and of neighbouring
      // partials). The ownership weight is steep, so that jitter would turn
      // into audible amplitude wobble: average the turn over a few ms (two
      // one-pole smoothers) and use the average for ownership and the
      // corrections below.
      b.turn_avg1 = b.turn_avg1 + u_avg_a_ * (turn - b.turn_avg1);
      b.turn_avg2 = b.turn_avg2 + u_avg_a_ * (b.turn_avg1 - b.turn_avg2);

      loudest = mag2 > loudest ? mag2 : loudest;

      // The slow parts (ownership, wobble, corrections) only change over
      // milliseconds, so each band refreshes them every 4th sample, the
      // bands taking turns. This cuts the CPU cost by ~3x.
      if (((k + ctrl_phase_) & 3) == 0) UpdateControl(b, turn, mag2, floor);
      if (b.static_weight <= 0.0f || mag2 <= 0.0f) {
        b.down = {};
        b.weight = 0.0f;
        continue;
      }
      const float weight = b.static_weight;
      const float mag = std::sqrt(mag2);
      const Complex unit = (1.0f / mag) * (z * b.rot);
      const float amp = mag * b.gain_fix;

      sum_up = sum_up + (weight * amp) * (unit * unit);

      const float len2 = 2.0f + 2.0f * unit.re;
      Complex half = len2 > 1e-6f
                         ? (amp / std::sqrt(len2)) * Complex{1.0f + unit.re, unit.im}
                         : Complex{0.0f, amp};
      // Sign: agree with this band's last output and with whichever
      // neighbours are playing (weighted), so hand-overs stay in phase.
      Complex ref = 0.1f * b.down + b.weight * b.down;
      if (k > 0) ref = ref + bands_[k - 1].weight * bands_[k - 1].down;
      if (k + 1 < num_bands_) ref = ref + bands_[k + 1].weight * bands_[k + 1].down;
      if (half.re * ref.re + half.im * ref.im < 0.0f) half = -1.0f * half;
      b.down = half;
      b.weight = weight;
      sum_down = sum_down + (weight * b.down_weight) * half;
    }

    loudest_ = loudest;
    ctrl_phase_ = (ctrl_phase_ + 1) & 3;
    const float down = hp_down_.Process(sum_down.re);
    const float up = hp_up_.Process(sum_up.re);

    // [E] Pick-attack duck: a fast envelope jumping well above a slow one
    // means a new attack. Dip the octaves, then recover over ~15 ms.
    const float a = std::fabs(x);
    env_fast_ += (a > env_fast_ ? fast_att_ : fast_rel_) * (a - env_fast_);
    env_slow_ += slow_a_ * (a - env_slow_);
    const float jump = env_slow_ > 1e-6f ? env_fast_ / env_slow_ : 0.0f;
    const float hit = Clamp((jump - 1.5f) / 1.5f, 0.0f, 1.0f);
    const float target = 1.0f - duck_depth_.Next() * hit;
    duck_ = target < duck_ ? target : duck_ + duck_rec_ * (target - duck_);

    const float out = duck_ * switch_fade_.Next() *
                      (level_[0].Next() * down + level_[1].Next() * up);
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

  float sr_ = 48000.0f, fs_ = 12000.0f;
  int mode_ = 0, requested_mode_ = 0, poles_ = 2;
  bool first_controls_ = true;
  float gate_ = 0.0f;  // [D] wobble gate point for this mode
  Band bands_[kMaxBands];
  int num_bands_ = 0;
  float low_cut_hz_ = 0.0f;

  float decim_fir_[kDecimTaps];
  float interp_fir_[kInterpTaps];
  float interp_phase_fir_[kDecim][kInterpPhase];
  float decim_hist_[2 * kDecimTaps];
  float interp_hist_[2 * kInterpPhase];
  size_t decim_pos_ = 0, interp_pos_ = 0;
  int phase_ = 0;

  // [A] Input high-pass: 2nd-order Butterworth at 55 Hz (a "biquad", RBJ
  // cookbook form). Flat from ~80 Hz (low E: -0.8 dB, drop D: -1.2 dB),
  // 12 dB/octave below, so rumble and handling noise are not octaved.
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
    float Process(float x) {  // transposed direct form II
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
  };
  Biquad hp_in_;
  HighPass hp_down_, hp_up_;
  float wobble_a_ = 0.0f, u_avg_a_ = 0.0f, level_a_ = 0.0f;
  float fast_att_ = 0.0f, fast_rel_ = 0.0f, slow_a_ = 0.0f, duck_rec_ = 0.0f;
  float env_fast_ = 0.0f, env_slow_ = 0.0f, duck_ = 1.0f;
  float loudest_ = 0.0f;  // largest band power in the last 12 kHz sample
  int ctrl_phase_ = 0;
  Smoothed dry_, level_[2], duck_depth_, switch_fade_;
};

}  // namespace fx::octave_track

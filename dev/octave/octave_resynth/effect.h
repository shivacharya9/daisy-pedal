// octave_resynth: octave down on the lowest note + polyphonic octave up,
// both *resynthesised* by oscillators. Version 4a of the poly-octave
// comparison, built on the v3 (octave_track) filterbank.
//
// WHY RESYNTHESISE
// v1-v3 make the octaves by bending the guitar's own signal: squaring a
// band's phase (up) or halving it (down). Whatever else is in the band
// gets bent too. A second partial leaking in comes out as stray tones;
// two partials beating come out as crackle. v4a only *measures* the guitar
// (frequency and level of each partial) and plays fresh sine oscillators
// from those measurements, smoothed. A measurement that wobbles makes the
// oscillator wobble a little, not spray new frequencies.
//
// THE PARTS (marked in the code)
//   [A]-[D] From v3: guitar-range input, 49 bands at 3 per ERB, ownership
//       (only the band closest to a partial plays it), and the wobble gate
//       in the balanced and clean modes.
//   [P] Ghost rejection. A band between two partials can average them into
//       a frequency right at its centre (82 Hz + 123 Hz reads as ~103 Hz).
//       A real partial is a peak across the band powers; a ghost sits in
//       the dip between two, so it may not play.
//   [U] Octave up: per band, an oscillator at twice the band's *averaged*
//       frequency. It is pulled gently towards the guitar's doubled phase,
//       so neighbouring bands agree during a hand-over. The pull is strong
//       just after a note starts and relaxes to ~50-100 ms. Then a
//       neighbouring note beating at, say, 40 Hz barely moves it. That
//       beating is what squaring (v2, v3) turns into a stray sum tone.
//   [S] Octave down: ONE oscillator, an octave below the lowest note, like
//       a bass-synth pedal. A single sine can't beat or crackle, whatever
//       the chord. The hard part is picking the note:
//         - the lowest band owning a partial within 20 dB of the loudest;
//         - it must read steady, or have a 2nd harmonic (else it may be a
//           ghost of two unresolved notes, and its sub would be out of key);
//         - a new pick must hold for 3 ms (a pick attack lights up bands
//           everywhere for a moment);
//         - a note is kept until it has been missing for 30 ms or falls
//           30 dB below the loudest;
//         - within a note the pitch is smoothed over 25 ms, and a new note
//           glides in 3 ms.
//       Knob 4 rounds the sub from a pure sine towards a square.
//
//   in -+-------------------------------------------------- x dry ------> + -> limit -> out
//       |                                                                 ^
//       +-> 48k -> 12k -> 55 Hz HP -> 49 bands -> measure f, level        |
//             per band: [U] oscillator at 2f -> sum -> up                  |
//             lowest note: [S] oscillator at f/2 -> tone -> down          |
//             levels -> 12k -> 48k ---------------------------------------+
//
// Trade-offs: the sub follows one note only (by design). On a strummed
// open G chord in fast mode the bands can't separate G2 from B2, so the
// sub may hold the wrong note until the chord rings out.
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex and its operators
#include "fx/smooth.h"

namespace fx::octave_resynth {

constexpr int kDecim = 4;              // 48 kHz -> 12 kHz
constexpr float kLowHz = 60.0f;        // [A] lowest band centre
constexpr float kHighHz = 1400.0f;     // [A] highest band centre (24th fret high E = 1319 Hz)
constexpr float kBandsPerErb = 3.0f;   // [B] band density
// [B] Toggle 1 picks the band shape, as in v3: sharper bands separate close
// partials better but take longer to respond. Half-level time for a low E
// / A4 note with harmonics (sub, up):
//   up   fast:     2 poles, 0.7 ERB   E2 20 / 18 ms, A4 11 / 7 ms
//   mid  balanced: 4 poles, 1.2 ERB   E2 25 / 27 ms, A4 12 / 11 ms
//   down clean:    4 poles, 0.8 ERB   E2 36 / 34 ms, A4 17 / 13 ms
struct Mode {
  int poles;
  float bandwidth_erb;  // width of each one-pole, in ERBs
  float avg_ms;         // frequency-average time (see [C])
  // [D] Frequency wobble (rms deviation of the measured frequency from its
  // average, rad/sample) at which a band is turned down to half; 0 = no
  // gate. 1e-3 is ~1.9 Hz rms at 12 kHz. Off in fast mode, as in v3.
  float wobble_gate;
  // [U]/[S] How quickly the oscillators follow the bands: their phase
  // lock and level smoothing time. Slower = smoother, but later.
  float follow_ms;
};
constexpr Mode kModes[3] = {
    {2, 0.7f, 4.0f, 0.0f, 2.0f}, {4, 1.2f, 4.0f, 3e-3f, 3.0f}, {4, 0.8f, 4.0f, 1e-3f, 4.0f}};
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
        "octave_resynth",
        "Octave down on the lowest note + polyphonic octave up, resynthesised (v4a).",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)",
         "Sub tone (0 = pure sine, 1 = rounded square)",
         nullptr, nullptr},
        {"Tracking: up=fast (~20 ms) mid=balanced (~27 ms) down=clean (~36 ms)",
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
      b.wc = w;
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
    tone_.Init(fs, 20.0f, 0.0f);
    glide_a_ = 1.0f - std::exp(-1.0f / (0.003f * fs));  // 3 ms sub glide
    miss_limit_ = int(0.03f * fs / 4.0f);  // 30 ms of checks at fs / 4
    proven_count_ = int(0.003f * fs / 4.0f);  // 3 ms
    hold_a_ = 1.0f - std::exp(-1.0f / (0.025f * fs));   // 25 ms
    sub_rel_ = 1.0f - std::exp(-1.0f / (0.015f * fs));  // 15 ms
    pw_a_ = 1.0f - std::exp(-1.0f / (0.001f * fs));     // 1 ms
    hp_in_.HighPass(55.0f, fs);
    hp_down_.Init(12.0f, fs);
    hp_up_.Init(40.0f, fs);
    level_a_ = 1.0f - std::exp(-1.0f / (0.03f * fs));      // 30 ms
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
    tone_.SetTarget(MapLin(c.knob[3], 0.0f, 1.0f));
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
      tone_.Snap(tone_.Target());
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
  int SubBand() const { return sub_band_; }
  float SubAmp() const { return sub_amp_; }
  float SubHz() const { return std::atan2(sub_turn_.im, sub_turn_.re) * fs_ / kTwoPi; }

 private:
  struct Band {
    float hz = 0.0f;
    Complex p, centre;      // pole, and e^(i w_centre)
    float g = 0.0f;
    float spacing_lo = 0.0f, spacing_hi = 0.0f;
    Complex s[kMaxPoles];
    Complex z_prev, turn_avg1, turn_avg2;
    float wobble = 0.0f;
    float pick_wobble = 1e-2f;  // [S] the same, but starts 'unproven'
    float power = 0.0f;     // slow average of |z|^2 (onset detection)
    Complex ua = {1.0f, 0.0f};     // averaged turn, unit length
    Complex turn2 = {1.0f, 0.0f};  // ua^2: the octave-up oscillator's step
    Complex osc = {1.0f, 0.0f};    // [U] octave-up oscillator (unit length)
    float osc_amp = 0.0f;          // its smoothed level
    float amp = 0.0f;              // corrected size of the partial heard
    float pw = 0.0f;               // [P] band power, smoothed ~1 ms
    float lock = 0.0f;             // [U] current phase pull
    float w = 0.0f;                // averaged frequency, rad/sample
    float wc = 0.0f;               // centre frequency, rad/sample
    float owned = 0.0f;            // amp x weight (its share of the partial)
    float static_weight = 0.0f;  // weight, refreshed every 4th sample
    Complex rot = {1.0f, 0.0f};  // filter phase correction
    float gain_fix = 1.0f;       // filter gain correction
    float down_weight = 1.0f;
    void Clear() {
      for (Complex& v : s) v = {};
      z_prev = turn_avg1 = turn_avg2 = {};
      ua = turn2 = osc = {1.0f, 0.0f};
      pick_wobble = 1e-2f;
      wobble = power = static_weight = osc_amp = amp = owned = pw = lock = 0.0f;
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
    amp_a_ = 1.0f - std::exp(-1.0f / (0.001f * md.follow_ms * fs_));
    // The steady phase pull is 25x slower than the level: slow enough to
    // ignore a neighbour beating at 40 Hz, fast enough to stay in phase.
    lock_ = 1.0f - std::exp(-1.0f / (0.025f * md.follow_ms * fs_));
    lock_fast_ = 1.0f - std::exp(-1.0f / (0.001f * fs_));  // 1 ms
    lock_relax_ = 1.0f - std::exp(-1.0f / (0.02f * fs_));  // 20 ms
    sub_band_ = -1;
    sub_amp_ = sub_hold_ = 0.0f;
    sub_miss_ = 0;
    pending_ = -1;
    pending_count_ = 0;
  }

  void Reset() {
    for (int k = 0; k < num_bands_; ++k) bands_[k].Clear();
    for (float& v : decim_hist_) v = 0.0f;
    for (float& v : interp_hist_) v = 0.0f;
    decim_pos_ = interp_pos_ = 0;
    phase_ = 0;
    sub_band_ = -1;
    sub_amp_ = sub_hold_ = 0.0f;
    sub_miss_ = 0;
    pending_ = -1;
    pending_count_ = 0;
    sub_osc_ = sub_turn_ = {1.0f, 0.0f};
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
  // [P] Is band k a peak of the (fast-smoothed) band powers?
  bool IsPeak(int k) const {
    const float p = bands_[k].pw;
    return (k == 0 || p >= bands_[k - 1].pw) && (k + 1 == num_bands_ || p >= bands_[k + 1].pw);
  }

  void UpdateControl(int k, Complex turn, float mag2, float floor) {
    Band& b = bands_[k];
    b.static_weight = 0.0f;
    // Offset of the averaged frequency from the band centre, in rad/sample.
    // For small angles, angle(v) ~ v.im / v.re. Bands more than 60 dB below
    // the loudest band only hold leakage and noise.
    const Complex v = b.turn_avg2 * Conj(b.centre);
    if (mag2 <= floor || v.re <= 0.0f || v.im * v.im >= 0.75f * v.re * v.re) {
      b.wobble = 0.0f;
      b.pick_wobble = 1e-2f;
      return;
    }
    const float off = v.im / v.re;
    float weight = Ownership(off, off < 0.0f ? b.spacing_lo : b.spacing_hi);
    // [P] A band between two partials hears both, and their mix can average
    // out to a frequency right at its centre: a "ghost" partial that isn't
    // there (82 Hz + 123 Hz looks like 103 Hz). Squaring or resynthesising
    // it gives exactly the stray sum tone we are trying to remove. A real
    // partial makes a peak across the band powers; a ghost sits in the dip
    // between two peaks. So a band plays only if it is a peak, or is
    // handing over to the peak next to it.
    const int toward = off < 0.0f ? k - 1 : k + 1;
    if (!IsPeak(k) && !(toward >= 0 && toward < num_bands_ && IsPeak(toward))) weight = 0.0f;
    if (weight <= 0.0f) {
      b.wobble = 0.0f;
      b.pick_wobble = 1e-2f;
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
    {
      // (Always measured: the sub's note picker [S] uses it too.)
      const float dev = std::sqrt(Norm2(u - ua));
      const float d = dev < 1e-2f ? dev : 1e-2f;
      b.wobble += wobble_a_ * (d - b.wobble);
      b.pick_wobble += wobble_a_ * (d - b.pick_wobble);
    }
    if (gate_ > 0.0f) {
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
    b.ua = ua;
    b.turn2 = ua * ua;
    b.w = std::atan2(ua.im, ua.re);
    const float pair_fix = dd / (b.g * b.g);  // (|d|/g)^2: two poles' worth
    const float gain_fix = poles_ == 4 ? pair_fix * pair_fix : pair_fix;
    b.gain_fix = gain_fix < 4.0f ? gain_fix : 4.0f;
    b.static_weight = weight;
  }

  float LowRateStep(float x_in) {
    const float x = hp_in_.Process(x_in);  // [A]
    float up = 0.0f;
    const float floor = 1e-6f * loudest_ + 1e-10f;  // from the last sample
    float loudest = 0.0f, loudest_owned = 0.0f;
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      // Band-pass: poles_ complex one-pole filters in a row.
      Complex in = {x, 0.0f};
      for (int j = 0; j < poles_; ++j) in = b.s[j] = b.g * in + b.p * b.s[j];
      const Complex z = 2.0f * in;

      // Frequency this band hears: how far z turned since the last sample.
      const Complex turn = z * Conj(b.z_prev);
      b.z_prev = z;
      const float mag2 = Norm2(z);

      // A new note in this band: restart the frequency average from the new
      // frequency instead of gliding there from the old one.
      b.power += level_a_ * (mag2 - b.power);
      if (mag2 > 9.0f * b.power + 1e-8f) {
        b.turn_avg1 = b.turn_avg2 = turn;
        b.lock = lock_fast_;  // [U] re-lock quickly after an onset
        b.pick_wobble = 1e-2f;  // [S] unproven until it reads steady
      }
      // Averaged frequency (two one-pole smoothers), as in v3.
      b.turn_avg1 = b.turn_avg1 + u_avg_a_ * (turn - b.turn_avg1);
      b.turn_avg2 = b.turn_avg2 + u_avg_a_ * (b.turn_avg1 - b.turn_avg2);
      loudest = mag2 > loudest ? mag2 : loudest;

      b.pw += pw_a_ * (mag2 - b.pw);
      if (((k + ctrl_phase_) & 3) == 0) UpdateControl(k, turn, mag2, floor);
      const float weight = mag2 > 0.0f ? b.static_weight : 0.0f;
      const float mag = std::sqrt(mag2);
      b.amp = weight > 0.0f ? mag * b.gain_fix : 0.0f;  // the partial's size
      b.owned = weight * b.amp;
      if (weight > 0.5f && b.amp * b.amp > loudest_owned) loudest_owned = b.amp * b.amp;

      // [U] Octave up by a phase-locked oscillator. It turns at twice the
      // band's *averaged* frequency, and is pulled gently (lock_) towards
      // the measured doubled phase, so it stays in phase with the guitar
      // (neighbouring bands agree at a hand-over) but ignores fast phase
      // and level wiggles, the ones that come from a second partial leaking
      // into the band. Those wiggles are what squaring turns into stray
      // tones; here they are simply not followed.
      const float target_amp = weight * b.amp;
      if (target_amp > 0.0f) {
        const Complex unit = (1.0f / mag) * (z * b.rot);
        const Complex doubled = unit * unit;
        if (b.osc_amp < 1e-7f) {  // starting: take its phase, lock tightly
          b.osc = doubled;
          b.lock = lock_fast_;
        }
        // The pull starts strong (the frequency estimate is still settling
        // just after a note starts) and relaxes to a gentle one in ~20 ms.
        b.lock += lock_relax_ * (lock_ - b.lock);
        b.osc = b.osc * b.turn2 + b.lock * (doubled - b.osc);
      } else if (b.osc_amp >= 1e-7f) {
        b.osc = b.osc * b.turn2;  // fading out: keep turning
      } else {
        continue;
      }
      // Keep |osc| = 1 without a square root (one Newton step: |osc| is
      // already within a fraction of a percent of 1).
      b.osc = (1.5f - 0.5f * Norm2(b.osc)) * b.osc;
      b.osc_amp += amp_a_ * (target_amp - b.osc_amp);
      up += b.osc_amp * b.osc.re;
    }
    loudest_ = loudest;
    ctrl_phase_ = (ctrl_phase_ + 1) & 3;

    const float sub = SubStep(loudest_owned);
    const float down = hp_down_.Process(sub);
    const float up_hp = hp_up_.Process(up);

    const float out = switch_fade_.Next() *
                      (level_[0].Next() * down + level_[1].Next() * up_hp);
    if (requested_mode_ != mode_ && switch_fade_.Value() < 1e-4f) {
      SetMode(requested_mode_);
      switch_fade_.SetTarget(1.0f);
    }
    return FlushDenormal(out);
  }

  // Is band k (or a neighbour taking over its partial) still playing a
  // partial at least `rel` (power ratio) of the loudest? Returns the band
  // holding most of it, or -1.
  int OwnerNear(int k, float min_amp2) const {
    int best = -1;
    float best_w = 0.5f;
    for (int j = k - 1; j <= k + 1; ++j) {
      if (j < 0 || j >= num_bands_) continue;
      const Band& b = bands_[j];
      if (b.static_weight > best_w && b.amp * b.amp >= min_amp2) {
        best = j;
        best_w = b.static_weight;
      }
    }
    return best;
  }

  // [S] A real note has a 2nd harmonic. Two close notes the bands can't
  // separate (G2 + B2 in an open G chord, 25 Hz apart) can look like one
  // "ghost" note in between (~110 Hz), and its sub would be out of key.
  // A ghost has no partial at twice its frequency, so check for one: some
  // band near 2f must hold a partial within 4% of 2f, at most 40 dB down.
  // A steady reading can't be a ghost (two notes in one band always beat),
  // so the check is only needed when the band's frequency wobbles.
  static constexpr float kSteady = 1e-3f;  // rad/sample rms (~1.9 Hz)
  bool HasOctave(int k) const {
    const Band& b = bands_[k];
    const float w2 = 2.0f * b.w;
    if (w2 > bands_[num_bands_ - 1].wc) return true;  // above our range
    for (int j = k + 1; j < num_bands_; ++j) {
      const Band& o = bands_[j];
      if (o.wc > 1.1f * w2) break;
      if (o.static_weight > 0.25f && std::fabs(o.w - w2) < 0.04f * w2 &&
          o.amp >= 0.01f * b.amp)
        return true;
    }
    return false;
  }

  // [S] Sub: one oscillator an octave below the lowest note being played,
  // like a bass-synth pedal. Monophonic on purpose: a single sine cannot
  // beat or crackle, whatever the chord.
  float SubStep(float loudest_owned) {
    // The lowest note: the lowest band that owns a partial within 20 dB of
    // the loudest one. Once chosen, keep it until it falls 30 dB below the
    // loudest (hysteresis, so a decaying low string doesn't flicker).
    const float strict = 0.01f * loudest_owned + 1e-8f;
    const float loose = 0.001f * loudest_owned + 1e-8f;
    // The choice is refreshed every 4th sample (3 kHz is plenty).
    if (ctrl_phase_ == 0) {
      int cand = -1;
      for (int k = 0; k < num_bands_; ++k) {
        const Band& b = bands_[k];
        if (b.static_weight > 0.5f && b.amp * b.amp >= strict &&
            (b.pick_wobble < kSteady || HasOctave(k))) {
          cand = k;
          break;
        }
      }
      const int kept = sub_band_ >= 0 ? OwnerNear(sub_band_, loose) : -1;
      // Two notes beating in nearby bands make a band's reading drop out
      // for a few ms at the beat rate. Don't let go of the note (or jump to
      // a higher one) unless it has been missing for 30 ms.
      sub_miss_ = kept >= 0 ? 0 : sub_miss_ + 1;
      // A new candidate must stay the lowest for a few ms before it is
      // believed: a pick attack briefly lights up bands everywhere.
      if (cand >= 0 && pending_ >= 0 && std::abs(cand - pending_) <= 1) {
        ++pending_count_;
      } else {
        pending_count_ = 0;
      }
      pending_ = cand;
      const bool proven = pending_count_ >= proven_count_;
      if (proven && cand < (kept >= 0 ? kept : sub_band_) - 1) sub_band_ = cand;
      else if (kept >= 0) sub_band_ = kept;
      else if (sub_band_ < 0 ? proven : sub_miss_ > miss_limit_) sub_band_ = proven ? cand : -1;
    }

    float target = 0.0f;
    if (sub_band_ >= 0) {
      const Band& b = bands_[sub_band_];
      // Half the band's averaged turn: the bisector of 1 and ua halves its
      // angle (valid for |angle| < pi, always true here).
      const Complex half = b.ua + Complex{1.0f, 0.0f};
      const float h2 = Norm2(half);
      if (h2 > 1e-12f && b.static_weight > 0.25f) {  // else hold the pitch
        const Complex h = (1.0f / std::sqrt(h2)) * half;
        if (sub_amp_ < 1e-6f) sub_turn_ = h;  // silent: jump straight there
        // A new note (more than ~half a semitone away) glides there in
        // ~3 ms. Within a note, the frequency is smoothed over ~25 ms: a
        // neighbouring note leaking into the band makes the measurement
        // wobble a few Hz, and a sub that followed it would warble.
        const Complex d = h * Conj(sub_turn_);
        const bool new_note = std::fabs(d.im) > 0.03f * std::fabs(h.im);
        const float a = new_note ? glide_a_ : hold_a_;
        sub_turn_ = sub_turn_ + a * (h - sub_turn_);
        sub_turn_ = (1.5f - 0.5f * Norm2(sub_turn_)) * sub_turn_;
      }
      // Level: the whole partial (the owner and any band sharing it).
      float wsum = 0.0f;
      for (int j = sub_band_ - 1; j <= sub_band_ + 1; ++j) {
        if (j < 0 || j >= num_bands_) continue;
        target += bands_[j].owned;
        wsum += bands_[j].static_weight;
      }
      target *= b.down_weight;  // sub low cut (Toggle 2)
      // While the note's reading drops out (see above), hold its level.
      if (wsum < 0.5f) target = sub_hold_;
      sub_hold_ = target;
    }
    // Rises as fast as the octave up, falls over ~15 ms: no level wobble
    // from the beating, and the note still stops cleanly.
    sub_amp_ += (target > sub_amp_ ? amp_a_ : sub_rel_) * (target - sub_amp_);
    sub_osc_ = sub_osc_ * sub_turn_;
    sub_osc_ = (1.5f - 0.5f * Norm2(sub_osc_)) * sub_osc_;
    // Knob 4 rounds the sine towards a square (odd harmonics), the classic
    // analog octave-down tone, which also carries better on small speakers.
    const float drive = 1.0f + 6.0f * tone_.Next();  // tone_.Value() below
    const float sine = sub_osc_.im;
    const float round = FastTanh(drive * sine) / FastTanh(drive);
    return sub_amp_ * (sine + tone_.Value() * (round - sine));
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
  float lock_fast_ = 0.0f, lock_relax_ = 0.0f, hold_a_ = 0.0f;
  float amp_a_ = 0.0f, lock_ = 0.0f, glide_a_ = 0.0f, pw_a_ = 0.0f;
  int sub_band_ = -1;          // [S] band holding the lowest note, or -1
  int sub_miss_ = 0, miss_limit_ = 90;  // checks (at 3 kHz) the note was missing
  int pending_ = -1, pending_count_ = 0, proven_count_ = 9;  // [S] candidate
  float sub_amp_ = 0.0f, sub_hold_ = 0.0f, sub_rel_ = 0.0f;
  Complex sub_osc_ = {1.0f, 0.0f}, sub_turn_ = {1.0f, 0.0f};
  float loudest_ = 0.0f;  // largest band power in the last 12 kHz sample
  int ctrl_phase_ = 0;
  Smoothed dry_, level_[2], tone_, switch_fade_;
};

}  // namespace fx::octave_resynth

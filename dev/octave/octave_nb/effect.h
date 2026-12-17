// octave_nb: polyphonic octave down + up from many narrow band-pass
// filters, tuned to feel immediate. Version 5 of the poly-octave
// comparison.
//
// THE IDEA (Thuillier 2016 "ERB-PS2", as used by the Terrarium poly octave)
// Split the guitar into many narrow bands with complex band-pass filters.
// Each band then holds roughly one partial, and its complex output z is
// that partial as a rotating arrow: |z| is its level, angle(z) its phase.
// Doubling the angle gives the octave up (z^2 / |z|), halving it the
// octave down (a square root, with its sign kept continuous). Then sum
// the bands. Our v2 did exactly this; v3 made it cleaner but slower.
//
// WHAT v5 CHANGES: LATENCY FIRST
// A band-pass filter responds in about 1 / (pi x bandwidth) per pole, so a
// narrow band is a slow band. v2/v3 sized every band by the ear's ERB
// scale, which makes the low bands only ~20-30 Hz wide: 10-25 ms on a
// low E. Like the Terrarium, v5 puts a floor under the bandwidth [L]:
// below a few hundred Hz the bands are wider than the ERB scale, so that
// no band is slower than Toggle 1's target (~4 / 7 / 10 ms). The price:
// close low notes (E2 and B2 are 41 Hz apart) share bands more often, so
// they mix more. And nothing above 2 kHz is octaved [A].
//
// LOW NOTES MAY TAKE A FEW CYCLES [P]
// A low E's octave down repeats every 24 ms: you cannot hear that note
// before about one of its cycles has played, however fast the filter. So
// the mid and down speeds let a band take up to 3 periods of its note
// when that is longer than the target: below ~750 Hz at mid, ~300 Hz at
// down (still under ~20 ms to half level on the low E). That makes the
// low bands narrow enough to tell E2 from B2 (41 Hz apart), which keeps
// power chords polyphonic, and cleaner on chords in general.
//
// Toggle 3 chooses how the bands become octaves, so the three ideas can be
// compared at the same latency:
//   up     SUM: every band plays what it hears, phase-corrected; the bands
//          add up (ERB-PS2 / Terrarium / our v2).
//   mid    OWN: only the band closest to a partial plays it, at the
//          corrected level (our v3's "ownership").
//   down   RESYNTH: like OWN, but each partial is played by fresh
//          oscillators at 2f and f/2 that follow the band smoothly (our
//          v4a's octave up, now used for both octaves, polyphonically).
//
//   in -+----------------------------------------------------- x dry -----> + -> limit -> out
//       |                                                                   ^
//       +-> 48k -> 12k -> 55 Hz HP -> bands (60 Hz - 2 kHz) [L]            |
//             -> SUM / OWN / RESYNTH -> up, down -> high-passes            |
//             -> up tone (Knob 4) -> levels -> 12k -> 48k -----------------+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex and its operators
#include "fx/smooth.h"

namespace fx::octave_nb {

constexpr int kDecim = 4;            // 48 kHz -> 12 kHz
constexpr float kLowHz = 60.0f;      // [A] lowest band centre
constexpr float kHighHz = 2000.0f;   // [A] highest band centre
constexpr float kBwErb = 0.7f;       // band width (per pole) in ERBs, above the floor
constexpr float kSpacing = 0.45f;    // centre spacing / band width
constexpr int kPoles = 2;            // per band: two complex one-poles in a row
constexpr int kMaxBands = 96;
constexpr int kDecimTaps = 37;
constexpr int kInterpTaps = 96;
constexpr int kInterpPhase = kInterpTaps / kDecim;

// [L] Toggle 1: the slowest band's delay. Two one-poles of bandwidth B
// (Hz, -3 dB) delay the centre frequency by 2 / (2 pi B / 2) = 2 / (pi B)
// seconds, so a target D needs B >= 2 / (pi D).
struct Mode {
  float delay_ms;   // target band delay
  float avg_ms;     // frequency averaging (OWN, RESYNTH)
  float follow_ms;  // oscillator level smoothing (RESYNTH)
  float cycles;     // low bands may take this many periods of their note
};
// up: every band ~4 ms (the Terrarium's choice). mid: ~4 ms, but a band
// may take 3 periods of its note [P] (so below ~750 Hz it is slower).
// down: ~10 ms bands, also 3 periods, smoother averaging: the cleanest.
constexpr Mode kModes[3] = {
    {4.0f, 1.0f, 1.0f, 0.0f}, {4.0f, 1.0f, 1.0f, 3.0f}, {10.0f, 2.0f, 2.0f, 3.0f}};

enum class Combine { kSum = 0, kOwn = 1, kResynth = 2 };

inline float Erb(float hz) { return 24.7f * (4.37f * hz / 1000.0f + 1.0f); }

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_nb",
        "Polyphonic octave down + up, narrow-band filterbank tuned for low latency (v5).",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)", "Octave up tone (0 = dark 1.5 kHz cut, 1 = open)",
         nullptr, nullptr},
        {"Speed: up=~4 ms all bands mid=~4 ms or 3 cycles of the note down=~10 ms or 3 cycles",
         "Sub low cut: up=off mid=120 Hz down=200 Hz",
         "Bands: up=sum (Terrarium/v2) mid=one band per note (v3) down=resynth"},
        nullptr,
        0.3f,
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
    dry_.Init(sr_, 20.0f, 0.5f);
    level_[0].Init(fs_, 20.0f, 0.5f);
    level_[1].Init(fs_, 20.0f, 0.5f);
    tone_.Init(fs_, 20.0f, 1.0f);
    switch_fade_.Init(fs_, 2.0f, 1.0f);
    hp_in_.HighPass(55.0f, fs_);
    hp_down_.Init(12.0f, fs_);
    hp_up_.Init(40.0f, fs_);
    level_a_ = 1.0f - std::exp(-1.0f / (0.03f * fs_));  // 30 ms
    pw_a_ = 1.0f - std::exp(-1.0f / (0.001f * fs_));    // 1 ms
    lock_fast_ = 1.0f - std::exp(-1.0f / (0.001f * fs_));
    lock_relax_ = 1.0f - std::exp(-1.0f / (0.02f * fs_));
    low_cut_hz_ = 0.0f;
    tone_last_ = -1.0f;
    combine_ = requested_combine_ = Combine::kSum;
    SetMode(0);
    requested_mode_ = 0;
    first_controls_ = true;
    for (float& v : decim_hist_) v = 0.0f;
    for (float& v : interp_hist_) v = 0.0f;
    decim_pos_ = interp_pos_ = 0;
    phase_ = 0;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    level_[0].SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    level_[1].SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    tone_.SetTarget(MapLin(c.knob[3], 0.0f, 1.0f));
    requested_mode_ = int(c.toggle[0]);
    requested_combine_ = Combine(int(c.toggle[2]));
    // Changing the bands or how they combine restarts them: fade out first.
    const bool same = requested_mode_ == mode_ && requested_combine_ == combine_;
    switch_fade_.SetTarget(same ? 1.0f : 0.0f);
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    const float cut = kLowCut[int(c.toggle[1])];
    if (cut != low_cut_hz_) {
      low_cut_hz_ = cut;
      UpdateLowCut();
    }
    if (first_controls_) {  // power-up: start at the knob positions
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      level_[0].Snap(level_[0].Target());
      level_[1].Snap(level_[1].Target());
      tone_.Snap(tone_.Target());
      combine_ = requested_combine_;
      if (requested_mode_ != mode_) SetMode(requested_mode_);
      else ClearBands();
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
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      if (Norm2(b.s[0]) < 1e-24f && Norm2(b.s[kPoles - 1]) < 1e-24f && b.osc_amp[0] < 1e-9f &&
          b.osc_amp[1] < 1e-9f)
        b.Clear();
    }
  }

  int NumBands() const { return num_bands_; }
  int ModeIndex() const { return mode_; }
  int CombineIndex() const { return int(combine_); }

 private:
  struct Band {
    float hz = 0.0f, bw = 0.0f;
    Complex p, centre;  // pole, e^(i w_centre)
    float g = 0.0f;     // input gain per pole (unity at the centre)
    float spacing_lo = 0.0f, spacing_hi = 0.0f;  // to the neighbours, rad/sample
    float down_weight = 1.0f;                    // sub low cut
    Complex s[kPoles];
    Complex z_prev, turn_avg1, turn_avg2;
    float power = 0.0f, pw = 0.0f;
    float weight = 0.0f;        // OWN / RESYNTH: share of the partial it plays
    Complex rot = {1.0f, 0.0f};  // filter phase correction
    float gain_fix = 1.0f;       // filter level correction
    Complex turn2 = {1.0f, 0.0f}, half_turn = {1.0f, 0.0f};  // oscillator steps
    Complex eps;                 // [I] image ratio at the measured frequency
    float img_gain = 1.0f;       // 1 / (1 - |eps|^2)
    float w = 0.0f;              // averaged frequency, rad/sample
    float sum_norm = 0.0f;       // SUM: 1 / S(w)
    Complex down;                // last octave-down phasor (sign tracking)
    float down_w = 0.0f;         // and the weight it was played with
    Complex osc[2] = {{1.0f, 0.0f}, {1.0f, 0.0f}};  // RESYNTH: up, down
    float osc_amp[2] = {0.0f, 0.0f};
    float lock = 0.0f;
    void Clear() {
      for (Complex& v : s) v = {};
      z_prev = turn_avg1 = turn_avg2 = down = {};
      power = pw = weight = down_w = lock = w = sum_norm = 0.0f;
      rot = turn2 = half_turn = {1.0f, 0.0f};
      gain_fix = 1.0f;
      eps = {};
      img_gain = 1.0f;
      osc[0] = osc[1] = {1.0f, 0.0f};
      osc_amp[0] = osc_amp[1] = 0.0f;
    }
  };

  // [L] Lay out the bands for mode m: width = max(0.7 ERB, floor), centres
  // 0.45 widths apart, so neighbouring bands overlap.
  void SetMode(int m) {
    mode_ = m;
    const Mode& md = kModes[m];
    num_bands_ = 0;
    for (float f = kLowHz; f <= kHighHz && num_bands_ < kMaxBands;) {
      const float delay_s = std::fmax(0.001f * md.delay_ms, md.cycles / f);
      const float floor_hz = 2.0f / (kPi * delay_s);
      const float bw = std::fmax(kBwErb * Erb(f), floor_hz);
      Band& b = bands_[num_bands_++];
      b.hz = f;
      b.bw = bw;
      const float w = kTwoPi * f / fs_;
      const float r = std::exp(-kPi * bw / fs_);
      b.centre = {std::cos(w), std::sin(w)};
      b.p = {r * std::cos(w), r * std::sin(w)};
      b.g = 1.0f - r;
      f += kSpacing * bw;
    }
    for (int k = 0; k < num_bands_; ++k) {
      const float lo = k > 0 ? bands_[k - 1].hz : 2 * bands_[0].hz - bands_[1].hz;
      const float hi = k + 1 < num_bands_ ? bands_[k + 1].hz : 2 * bands_[k].hz - bands_[k - 1].hz;
      bands_[k].spacing_lo = kTwoPi * (bands_[k].hz - lo) / fs_;
      bands_[k].spacing_hi = kTwoPi * (hi - bands_[k].hz) / fs_;
    }
    // SUM: a sine at f is heard by several overlapping bands; after phase
    // correction they add in phase, to S(f) = sum_k |H_k(f)|. Tabulate S
    // over the guitar range; each band divides its share by S at the
    // frequency it hears, so the sum plays a sine at its own level.
    for (int i = 0; i < kSumTable; ++i) {
      const float f = SumTableHz(i);
      const Complex e = {std::cos(kTwoPi * f / fs_), std::sin(kTwoPi * f / fs_)};
      double sum = 0;
      for (int k = 0; k < num_bands_; ++k) {
        const Complex d = Complex{1.0f, 0.0f} - bands_[k].p * Conj(e);
        sum += double(bands_[k].g * bands_[k].g) / Norm2(d);  // |H| for 2 poles
      }
      sum_table_[i] = float(1.0 / sum);
    }
    u_avg_a_ = 1.0f - std::exp(-1.0f / (0.001f * md.avg_ms * fs_));
    amp_a_ = 1.0f - std::exp(-1.0f / (0.001f * md.follow_ms * fs_));
    lock_ = 1.0f - std::exp(-1.0f / (0.025f * md.follow_ms * fs_));
    UpdateLowCut();
    ClearBands();
  }

  void ClearBands() {
    for (int k = 0; k < num_bands_; ++k) bands_[k].Clear();
    loudest_ = 0.0f;
    hp_in_.z1 = hp_in_.z2 = 0.0f;
    ctrl_phase_ = 0;
  }

  // Sub low cut: 4th-order, by the frequency the band hears (as v1-v4).
  // The band's centre is not enough here: v5's low bands are wide, so a
  // band centred at 150 Hz can be the one playing an 82 Hz note.
  float LowCutWeight(float hz) const {
    if (low_cut_hz_ <= 0.0f) return 1.0f;
    const float x = hz / low_cut_hz_, x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }
  void UpdateLowCut() {
    for (int k = 0; k < num_bands_; ++k) bands_[k].down_weight = LowCutWeight(bands_[k].hz);
  }

  static constexpr int kSumTable = 64;
  static float SumTableHz(int i) { return 40.0f * std::pow(60.0f, float(i) / (kSumTable - 1)); }
  float SumNorm(float hz) const {  // 1 / S(hz), linear in log-frequency
    // Guard: a silent band can report w = 0 (log -> -inf) or NaN, and
    // int(NaN) is undefined behaviour, so clamp the input first.
    if (!(hz > 40.0f)) hz = 40.0f;
    float x = std::log(hz / 40.0f) / std::log(60.0f) * (kSumTable - 1);
    if (!(x < float(kSumTable - 1) - 1e-3f)) x = float(kSumTable - 1) - 1e-3f;
    const int i = int(x);
    const float norm = sum_table_[i] + (x - float(i)) * (sum_table_[i + 1] - sum_table_[i]);
    // [A] The top bands are wide enough to hear a 2.5 kHz harmonic: in SUM
    // every band plays, so fade out anything heard above 2 kHz (OWN and
    // RESYNTH already drop it: it is never close to a band's centre).
    const float above = (hz - kHighHz) * (1.0f / 300.0f);
    return above <= 0.0f ? norm : above >= 1.0f ? 0.0f : norm * (1.0f - above);
  }

  static float Ownership(float offset, float spacing) {
    const float t = std::fabs(offset) / spacing;
    if (t >= 1.0f) return 0.0f;
    return 1.0f - t * t * (3.0f - 2.0f * t);
  }

  bool IsPeak(int k) const {
    const float p = bands_[k].pw;
    return (k == 0 || p >= bands_[k - 1].pw) && (k + 1 == num_bands_ || p >= bands_[k + 1].pw);
  }

  // The slow parts, refreshed every 4th sample per band: phase and level
  // correction at the band's averaged frequency, and (OWN, RESYNTH) the
  // band's share of the partial.
  void UpdateControl(int k, float mag2, float floor) {
    Band& b = bands_[k];
    b.weight = 0.0f;
    const float ta2 = Norm2(b.turn_avg2);
    if (mag2 <= floor || ta2 < 1e-30f) {
      b.weight = 0.0f;
      return;
    }
    const Complex ua = (1.0f / std::sqrt(ta2)) * b.turn_avg2;
    // Each pole is g / d with d = 1 - p e^(-iw): d/|d| undoes its phase,
    // |d|/g its level (as in v2/v3).
    const Complex d = Complex{1.0f, 0.0f} - b.p * Conj(ua);
    const float dd = Norm2(d);
    const Complex dn = (1.0f / std::sqrt(dd)) * d;
    b.rot = dn * dn;
    const float fix = dd / (b.g * b.g);
    b.gain_fix = fix < 4.0f ? fix : 4.0f;
    // [I] Image ratio eps = H(-w) / conj(H(w)) = conj(d)^2 / d'^2, with
    // d' = 1 - p e^(+iw). Capped where the band is too wide to tell +f from
    // -f at all (only possible for the lowest bands in the fastest mode).
    const Complex dp = Complex{1.0f, 0.0f} - b.p * ua;
    const Complex num = Conj(d) * Conj(d), den = dp * dp;
    Complex eps = (1.0f / Norm2(den)) * (num * Conj(den));
    float e2 = Norm2(eps);
    if (e2 > 0.6f) {
      eps = std::sqrt(0.6f / e2) * eps;
      e2 = 0.6f;
    }
    b.eps = eps;
    b.img_gain = 1.0f / (1.0f - e2);
    b.w = std::atan2(ua.im, ua.re);
    const float hz = b.w * fs_ / kTwoPi;
    b.sum_norm = SumNorm(hz);
    b.down_weight = LowCutWeight(hz);
    b.turn2 = ua * ua;
    Complex h = ua + Complex{1.0f, 0.0f};
    const float h2 = Norm2(h);
    b.half_turn = h2 > 1e-12f ? (1.0f / std::sqrt(h2)) * h : Complex{1.0f, 0.0f};
    if (combine_ == Combine::kSum) return;

    // Ownership (v3): 1 at the band's centre, handing over smoothly to the
    // neighbour. And the ghost check (v4a): a band in the dip between two
    // partials may not play the "average" of them.
    const Complex v = b.turn_avg2 * Conj(b.centre);
    b.weight = 0.0f;  // until shown to own a partial
    if (v.re <= 0.0f || v.im * v.im >= 0.75f * v.re * v.re) return;
    const float off = v.im / v.re;
    float weight = Ownership(off, off < 0.0f ? b.spacing_lo : b.spacing_hi);
    const int toward = off < 0.0f ? k - 1 : k + 1;
    if (!IsPeak(k) && !(toward >= 0 && toward < num_bands_ && IsPeak(toward))) weight = 0.0f;
    b.weight = weight;
  }

  float LowRateStep(float x_in) {
    const float x = hp_in_.Process(x_in);
    Complex up, down;
    const float floor = 1e-6f * loudest_ + 1e-10f;
    float loudest = 0.0f;
    for (int k = 0; k < num_bands_; ++k) {
      Band& b = bands_[k];
      Complex in = {x, 0.0f};
      for (int j = 0; j < kPoles; ++j) in = b.s[j] = b.g * in + b.p * b.s[j];
      // [I] A real sine is two arrows, at +f and -f. The band is centred
      // on +f, but a wide band still catches some of -f (its "image"), and
      // squaring that mix makes stray tones. Knowing the band's filter and
      // the frequency, the image is known exactly: z = a + eps conj(a),
      // where a is the arrow we want. Solve for a.
      const Complex zr = 2.0f * in;
      const Complex z = b.img_gain * (zr - b.eps * Conj(zr));
      const Complex turn = z * Conj(b.z_prev);
      b.z_prev = z;
      const float mag2 = Norm2(z);
      b.power += level_a_ * (mag2 - b.power);
      const bool onset = mag2 > 9.0f * b.power + 1e-8f;
      if (onset) {
        b.turn_avg1 = b.turn_avg2 = turn;  // a new note: restart the average
        b.lock = lock_fast_;
      }
      b.turn_avg1 = b.turn_avg1 + u_avg_a_ * (turn - b.turn_avg1);
      b.turn_avg2 = b.turn_avg2 + u_avg_a_ * (b.turn_avg1 - b.turn_avg2);
      b.pw += pw_a_ * (mag2 - b.pw);
      loudest = mag2 > loudest ? mag2 : loudest;
      if (((k + ctrl_phase_) & 3) == 0) UpdateControl(k, mag2, floor);
      // Nothing to play: a silent band, or (OWN / RESYNTH) a band that
      // doesn't own a partial and has no oscillator still fading out.
      const bool idle = combine_ == Combine::kSum
                            ? mag2 <= floor
                            : (mag2 <= floor || b.weight <= 0.0f) && b.osc_amp[0] == 0.0f &&
                                  b.osc_amp[1] == 0.0f;
      if (idle) {
        b.down = {};
        b.down_w = 0.0f;
        continue;
      }
      const float mag = std::sqrt(mag2);
      const Complex unit = mag > 0.0f ? (1.0f / mag) * (z * b.rot) : Complex{1.0f, 0.0f};

      // SUM: every band at its own (filter-shaped) level. OWN and RESYNTH:
      // only the owner, at the corrected level.
      const bool sum = combine_ == Combine::kSum;
      const float w = sum ? 1.0f : b.weight;
      const float amp = sum ? mag * b.sum_norm : mag * b.gain_fix;
      if (w <= 0.0f && combine_ != Combine::kResynth) {
        b.down = {};
        b.down_w = 0.0f;
        continue;
      }
      // Octave down: the square root of unit (half its angle), with the
      // sign that agrees with this band's last output and its playing
      // neighbours', so the bands stay in step (as v2/v3).
      // The reference weighs each band by how loudly it plays, and only
      // counts neighbours (two either side) hearing the same partial, so the
      // strongest band of a partial sets the sign for all of them.
      Complex half = HalfAngle(unit);
      Complex ref = (0.1f * amp + b.down_w) * b.down;
      if (sum) {
        // SUM: every band plays. Follow the louder neighbour, if one is
        // louder than this band: the signs then flow outwards from the
        // loudest band of each partial, so two bands can never settle into
        // opposite signs (which would cancel the sub). A band louder than
        // both neighbours keeps its own sign.
        const Band* lead = nullptr;
        float lead_w = amp;
        if (k > 0 && bands_[k - 1].down_w > lead_w) lead = &bands_[k - 1], lead_w = lead->down_w;
        if (k + 1 < num_bands_ && bands_[k + 1].down_w > lead_w) lead = &bands_[k + 1];
        if (lead) ref = lead->down;
      } else {
        for (int j = k - 2; j <= k + 2; ++j) {
          if (j == k || j < 0 || j >= num_bands_) continue;
          const Band& o = bands_[j];
          if (std::fabs(o.w - b.w) < 0.05f * b.w) ref = ref + o.down_w * o.down;
        }
      }
      if (half.re * ref.re + half.im * ref.im < 0.0f) half = -1.0f * half;
      b.down = half;
      b.down_w = w * amp;

      if (combine_ == Combine::kResynth) {
        Resynth(b, unit, half, w * amp, up, down);
        continue;
      }
      up = up + (w * amp) * (unit * unit);
      down = down + (w * amp * b.down_weight) * half;
    }
    loudest_ = loudest;
    ctrl_phase_ = (ctrl_phase_ + 1) & 3;

    // Octave up tone: two one-pole low-passes, 1.5 kHz (Knob 4 at 0) to
    // 6 kHz (fully open).
    const float t = tone_.Next();
    if (t != tone_last_) {  // only while the knob moves: pow/exp cost
      tone_last_ = t;
      const float cut = 1500.0f * std::pow(4.0f, t);
      tone_a_ = 1.0f - std::exp(-kTwoPi * cut / fs_);
    }
    const float a = tone_a_;
    float u = hp_up_.Process(up.re);
    tone1_ += a * (u - tone1_);
    tone2_ += a * (tone1_ - tone2_);
    u = tone2_;
    const float dn = hp_down_.Process(down.re);

    const float out = switch_fade_.Next() * (level_[0].Next() * dn + level_[1].Next() * u);
    if ((requested_mode_ != mode_ || requested_combine_ != combine_) &&
        switch_fade_.Value() < 1e-4f) {
      combine_ = requested_combine_;
      if (requested_mode_ != mode_) SetMode(requested_mode_);
      else ClearBands();
      switch_fade_.SetTarget(1.0f);
    }
    return FlushDenormal(out);
  }

  // RESYNTH (v4a): oscillators at twice and half the band's averaged
  // frequency, pulled gently towards the guitar's doubled / halved phase.
  // The pull is strong for ~20 ms after a note starts, then relaxes, so
  // a neighbouring partial beating in the band barely moves them.
  void Resynth(Band& b, Complex unit, Complex half, float target, Complex& up,
               Complex& down) {
    if (target > 0.0f && b.osc_amp[0] < 1e-7f) {  // starting: take the phases
      b.osc[0] = unit * unit;
      b.osc[1] = half;
      b.lock = lock_fast_;
    }
    b.lock += lock_relax_ * (lock_ - b.lock);
    // Up: step by ua^2, pull towards unit^2.
    Complex o = b.osc[0] * b.turn2;
    if (target > 0.0f) o = o + b.lock * (unit * unit - o);
    b.osc[0] = (1.5f - 0.5f * Norm2(o)) * o;
    // Down: step by sqrt(ua), pull towards the half angle whose sign was
    // agreed with the neighbouring bands above, so two bands playing the
    // same partial never end up in opposite phase (and cancel).
    o = b.osc[1] * b.half_turn;
    if (target > 0.0f) o = o + b.lock * (half - o);
    b.osc[1] = (1.5f - 0.5f * Norm2(o)) * o;
    for (int i = 0; i < 2; ++i) {
      b.osc_amp[i] += amp_a_ * (target - b.osc_amp[i]);
      if (target <= 0.0f && b.osc_amp[i] < 1e-6f) b.osc_amp[i] = 0.0f;  // faded out
    }
    up = up + b.osc_amp[0] * b.osc[0];
    down = down + (b.osc_amp[1] * b.down_weight) * b.osc[1];
  }

  // Half the angle of a unit phasor: the bisector of 1 and u.
  static Complex HalfAngle(Complex u) {
    const float len2 = 2.0f + 2.0f * u.re;
    return len2 > 1e-6f ? (1.0f / std::sqrt(len2)) * Complex{1.0f + u.re, u.im}
                        : Complex{0.0f, 1.0f};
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
  // 2nd-order Butterworth high-pass at 55 Hz: rumble is not octaved.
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

  float sr_ = 48000.0f, fs_ = 12000.0f;
  int mode_ = 0, requested_mode_ = 0;
  Combine combine_ = Combine::kSum, requested_combine_ = Combine::kSum;
  bool first_controls_ = true;
  Band bands_[kMaxBands];
  int num_bands_ = 0;
  float sum_table_[64];
  float low_cut_hz_ = 0.0f;

  float decim_fir_[kDecimTaps];
  float interp_fir_[kInterpTaps];
  float interp_phase_fir_[kDecim][kInterpPhase];
  float decim_hist_[2 * kDecimTaps];
  float interp_hist_[2 * kInterpPhase];
  size_t decim_pos_ = 0, interp_pos_ = 0;
  int phase_ = 0;

  Biquad hp_in_;
  HighPass hp_down_, hp_up_;
  float tone1_ = 0.0f, tone2_ = 0.0f;
  float level_a_ = 0.0f, pw_a_ = 0.0f, u_avg_a_ = 0.0f, amp_a_ = 0.0f;
  float lock_ = 0.0f, lock_fast_ = 0.0f, lock_relax_ = 0.0f;
  float tone_last_ = -1.0f, tone_a_ = 0.0f;
  float loudest_ = 0.0f;
  int ctrl_phase_ = 0;
  Smoothed dry_, level_[2], tone_, switch_fade_;
};

}  // namespace fx::octave_nb

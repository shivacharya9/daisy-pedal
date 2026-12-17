// octave_organ: versions 14-15 of the poly-octave comparison. v13C's
// octave down (Terrarium bands + fine bass bank, sign lock, band gate,
// envelope follow, compressor and tube: see effects/octave_sub/effect.h)
// with
//   - a sub EQ matched to organ bass notes, as a pre-octave filter (on
//     what feeds the octave down) and a post-octave filter (on the sub);
//   - two octaves down treated like the sub (sign lock for its four-way
//     ambiguity, harmonics, envelope, compressor);
//   - two octaves up;
//   - v15: the tube replaced by per-band harmonics (below).
//
// PER-BAND HARMONICS (v15). Shiv heard "crinkling" in the sub. Turning
// the v13C stages off one by one, on their recording, showed the tube was
// the main cause (with the band gate a distant second). A tube is one
// nonlinearity on the SUM of every sub note: with a chord in it, it makes
// not just each note's harmonics but sum and difference tones between
// notes (intermodulation), and those beat and burst at the moments the
// notes' peaks line up. That rough, crackly texture is the crinkle.
// The fix keeps the tube's harmonics but makes them per note: each band
// already holds one sub partial as a complex arrow z = |y| e^{i phi/2}.
// Squaring it gives the same partial's 2nd harmonic (angle doubled),
// cubing gives the 3rd, and no product between different bands is ever
// formed, so there is nothing to intermodulate. Each is divided by
// (|y| + knee) once per power, so the harmonics grow with level and then
// level off, like a tube's do: at the default settings they match the old
// tube's measured h2/h3 within ~1-3 dB from quiet to loud notes.
//
// THE SUB EQ (Toggle 2; the measurements are in README.md)
// Shiv found v13C's sub too heavy in the low mids. We compared its long-
// term spectrum, on strummed chords with the guitar's measured brightness,
// with the same notes played an octave down on two organ bass voices (a
// Hammond "888" bass registration and a 16' pipe principal). Where the
// sub is louder than the organs, the EQ cuts; where it is quieter, it
// adds. Pre and post filters do different jobs:
//   - Post (after octaving) shapes what you hear: an EQ on the sub,
//     like on a bass amp.
//   - Pre (before octaving) decides which guitar partials make a sub at
//     all. A pre low-pass removes the subs of the guitar's upper partials
//     (above ~1.1 kHz), which an organ note doesn't have and which only
//     add fizz. (In v14 it also kept them out of the tube, where they
//     would intermodulate; v15's per-band harmonics can't do that.)
// Toggle 2: up = v13C as you heard it, middle = organ EQ (post only),
// down = organ EQ (pre + post).
//
// TWO OCTAVES DOWN: halving the sub's angle again (the Terrarium's
// "down2"). It has a four-way ambiguity (x1, xi, x-1, x-i), so the sign
// lock becomes a quarter-turn lock: each band's sub2 arrow is rotated by
// the quarter turn that best agrees with its stronger neighbour's, after
// allowing for a quarter of the filters' phase difference.
//
// TWO OCTAVES UP: quadruple each band's angle: y^4 / |y|^3 (the octave
// up's y^2 / |y|, squared again). Only input up to 875 Hz is used (output
// <= 3.5 kHz, under the 8 kHz rate's 4 kHz limit), and it leaves through
// its own wide interpolator (core/fx/upsample6_wide.h), since the
// Terrarium's stops at 1.8 kHz. Toggle 3 sets how high the input reaches:
// up = 875 Hz (bright), middle = 600 Hz, down = 400 Hz (only the low
// strings' fundamentals: darkest and cleanest). We also tried the
// Terrarium port's "fast up" phase correction here: it measured 6-14 dB
// worse, because quadrupling also quadruples the noise of the band's
// frequency estimate, and it was no faster. Without it, the bands' fixed
// phase offsets on a steady note only change its level, not its purity.
//
//   in -+--------------------------------------------------------- x dry --> + -> limit -> out
//       +-> 48k -> 8k -> bands -+-> up (Terrarium), up EQ ------+             ^
//                               +-> down, down2 -> lock, gate,  +-> 48k ------+
//                               |   harmonics, env, comp -> EQ -+             |
//                               +-> up2 (<= 875 Hz in) -> up EQ -> wide 48k --+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/resample6.h"
#include "fx/smooth.h"
#include "fx/sub_band.h"
#include "fx/upsample6_wide.h"

namespace fx::octave_organ {

constexpr int kMainBands = 80;  // the Terrarium's bank
constexpr int kMaxFine = 48;    // the sub's bass bank (32 are used)
constexpr int kMaxSub = kMaxFine + kMainBands;
constexpr float kFineTopHz = 300.0f;
constexpr float kFineDensity = 1.5f;
// Two octaves up, Toggle 3: highest input band and the low-pass weight.
constexpr float kUp2TopHz[3] = {875.0f, 600.0f, 400.0f};
constexpr float kUp2LowPassHz[3] = {700.0f, 480.0f, 320.0f};

// One Audio EQ Cookbook biquad.
struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  enum Type { kPeak, kHighPass, kLowPass, kLowShelf, kHighShelf };
  void Set(Type t, double f0, double db, double q, double fs) {
    const double pi = 3.14159265358979323846;
    const double a = std::pow(10.0, db / 40.0), w = 2 * pi * f0 / fs;
    const double c = std::cos(w), s = std::sin(w), al = s / (2 * q);
    double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
    switch (t) {
      case kPeak:
        B0 = 1 + al * a, B1 = -2 * c, B2 = 1 - al * a, A0 = 1 + al / a, A1 = -2 * c, A2 = 1 - al / a;
        break;
      case kHighPass:
        B0 = (1 + c) / 2, B1 = -(1 + c), B2 = (1 + c) / 2, A0 = 1 + al, A1 = -2 * c, A2 = 1 - al;
        break;
      case kLowPass:
        B0 = (1 - c) / 2, B1 = 1 - c, B2 = (1 - c) / 2, A0 = 1 + al, A1 = -2 * c, A2 = 1 - al;
        break;
      case kLowShelf:
      case kHighShelf: {
        const double sg = t == kHighShelf ? 1.0 : -1.0, beta = 2 * std::sqrt(a) * al;
        B0 = a * ((a + 1) + sg * (a - 1) * c + beta);
        B1 = -sg * 2 * a * ((a - 1) + sg * (a + 1) * c);
        B2 = a * ((a + 1) + sg * (a - 1) * c - beta);
        A0 = (a + 1) - sg * (a - 1) * c + beta;
        A1 = sg * 2 * ((a - 1) - sg * (a + 1) * c);
        A2 = (a + 1) - sg * (a - 1) * c - beta;
        break;
      }
    }
    b0 = float(B0 / A0), b1 = float(B1 / A0), b2 = float(B2 / A0);
    a1 = float(A1 / A0), a2 = float(A2 / A0);
  }
  float Process(float x) {
    const float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return FlushDenormal(y);
  }
  double MagDb(double f, double fs) const {
    const double w = 2 * 3.14159265358979323846 * f / fs;
    const double c1 = std::cos(w), s1 = -std::sin(w), c2 = std::cos(2 * w), s2 = -std::sin(2 * w);
    const double nr = b0 + b1 * c1 + b2 * c2, ni = b1 * s1 + b2 * s2;
    const double dr = 1 + a1 * c1 + a2 * c2, di = a1 * s1 + a2 * s2;
    return 10 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di));
  }
};

// A cascade of up to 8 biquads, described by a table.
struct EqStage {
  Biquad::Type type;
  float hz, db, q;
};
class EqChain {
 public:
  void Set(const EqStage* stages, int n, float fs, float gain_db = 0.0f) {
    n_ = n;
    gain_ = DbToGain(gain_db);
    for (int i = 0; i < n; ++i) s_[i].Set(stages[i].type, stages[i].hz, stages[i].db, stages[i].q, fs);
    fs_ = fs;
  }
  void Reset() {
    for (auto& s : s_) s.z1 = s.z2 = 0.0f;
  }
  float Process(float x) {
    for (int i = 0; i < n_; ++i) x = s_[i].Process(x);
    return gain_ * x;
  }
  double MagDb(double f) const {
    double m = 20 * std::log10(gain_);
    for (int i = 0; i < n_; ++i) m += s_[i].MagDb(f, fs_);
    return m;
  }

 private:
  Biquad s_[8];
  int n_ = 0;
  float fs_ = 8000.0f, gain_ = 1.0f;
};

// Toggle 2 up: v13C's sub EQ as heard (v12 bass voicing + half of the
// Terrarium shelves, which applied to everything in v13 on Toggle 1 middle).
constexpr EqStage kV13Voicing[] = {
    {Biquad::kHighPass, 45.0f, 0.0f, 0.7071f}, {Biquad::kPeak, 58.0f, -4.0f, 1.0f},
    {Biquad::kPeak, 110.0f, 2.0f, 1.0f},       {Biquad::kPeak, 500.0f, 6.0f, 0.8f},
    {Biquad::kHighShelf, 140.0f, -5.5f, 0.7071f}, {Biquad::kLowShelf, 160.0f, 2.5f, 0.7071f},
};
// Toggle 2 middle: organ match, post-octave only. Measured flat (no EQ),
// v13C's sub already sits within +-1.6 dB of the organ notes from 63 to
// 800 Hz; v12's voicing plus the Terrarium's half shelves were what made
// it 2-3 dB heavy at 80-130 Hz and 2-3 dB thin at 250-320 Hz. So this is
// nearly flat: a rumble high-pass and two small corrections.
constexpr EqStage kOrganPost[] = {
    {Biquad::kHighPass, 40.0f, 0.0f, 0.7071f},
    {Biquad::kPeak, 100.0f, -1.0f, 0.9f},
    {Biquad::kPeak, 280.0f, 1.0f, 1.2f},
};
// Toggle 2 down: organ match, pre + post. Pre: a low-pass (24 dB/octave-
// like, by band centre) at 1.1 kHz on what feeds the subs, so the guitar's
// upper partials don't make subs. That leaves the sub thin above ~500 Hz,
// which the post EQ fills back in from the harmonics of the sub notes
// themselves (+6.5 dB at 750 Hz), and
// it trims 100 and 300 Hz to keep the low mids light.
constexpr float kOrganPreLowPassHz = 1100.0f;
constexpr EqStage kOrganPrePost[] = {
    {Biquad::kHighPass, 40.0f, 0.0f, 0.7071f},
    {Biquad::kPeak, 100.0f, -2.5f, 0.9f},
    {Biquad::kPeak, 300.0f, -2.5f, 1.0f},
    {Biquad::kPeak, 750.0f, 6.5f, 1.0f},
};
// The pre low-pass takes some energy away: +1.8 dB brings the sub back to
// v13C's level on the test recording, so Toggle 2 compares tone, not level.
constexpr float kOrganPrePostGainDb = 1.8f;

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_organ",
        "Polyphonic octaves: v13C sub with organ-matched EQ, plus two octaves up and down (v14).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Two octaves up level (unity at noon)",
         "Sub high-pass: 0 = off, 1 = 250 Hz (by band frequency)"},
        {"Up EQ (octave up, two up): up=Terrarium (-11 dB highs, +5 dB lows) mid=half down=flat",
         "Sub EQ: up=v13C as heard mid=organ match, post-octave only down=organ match, pre + post",
         "Two up input range: up=to 875 Hz (bright) mid=to 600 Hz down=to 400 Hz (darkest)"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / Resample6::kFactor;
    rs_.Reset();
    wide_.Reset();
    wide_phase_ = 0;
    for (int n = 0; n < kMainBands; ++n) main_[n].Design(MainHz(n), fs_, MainBandwidthHz(n));
    // The fine bass bank, as in v13 (octave_sub).
    first_main_ = 0;
    while (MainHz(first_main_) < kFineTopHz) ++first_main_;
    const float top = MainHz(first_main_);
    float hz[kMaxFine + 1];
    int count = 0;
    for (float f = MainHz(0); f < top && count < kMaxFine; ++count) {
      hz[count] = f;
      const float d = f < 200.0f ? kFineDensity : kFineDensity + (1.0f - kFineDensity) * (f - 200.0f) / 100.0f;
      f += MainSpacingHz(f) / d;
    }
    const float scale = (top - hz[0]) / (hz[count - 1] + MainSpacingHz(hz[count - 1]) - hz[0]);
    for (int i = 1; i < count; ++i) hz[i] = hz[0] + (hz[i] - hz[0]) * scale;
    hz[count] = top;
    fine_count_ = count;
    for (int i = 0; i < count; ++i) {
      const float a = hz[i + 1] - hz[i];
      const float b = i > 0 ? hz[i] - hz[i - 1] : a;
      fine_[i].Design(hz[i], fs_, 2.0f * a * b / (a + b));
    }
    sub_count_ = 0;
    for (int i = 0; i < fine_count_; ++i) sub_[sub_count_++].Attach(&fine_[i]);
    for (int n = first_main_; n < kMainBands; ++n) sub_[sub_count_++].Attach(&main_[n]);
    up2_mode_ = -1;
    up2_count_ = 0;

    for (auto& l : level_) l.Init(fs_, 20.0f, 0.0f);
    high_pass_.Init(fs_, 20.0f, 0.0f);
    weights_hp_ = -1.0f;
    weights_mode_ = -1;
    dry_.Init(sr_, 20.0f, 1.0f);
    up_eq_mode_ = sub_eq_mode_ = -1;
    env_ = {};
    amp_[0] = amp_[1] = {};
    tick_ = 0;
    first_controls_ = true;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(2.0f * c.knob[0]);
    for (int i = 0; i < 4; ++i) level_[i].SetTarget(2.0f * c.knob[i + 1]);  // down, up, down2, up2
    high_pass_.SetTarget(c.knob[5]);
    const int up_eq = int(c.toggle[0]);
    if (up_eq != up_eq_mode_) {
      // Toggle 1: the Terrarium's octave EQ, on the up voices only (the
      // subs have their own, Toggle 2). EQ changes are instant; the
      // shelves are gentle, so a flip makes at most a soft thump.
      up_eq_mode_ = up_eq;
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      const EqStage up[] = {{Biquad::kHighShelf, 140.0f, -11.0f * kScale[up_eq], 0.7071f},
                            {Biquad::kLowShelf, 160.0f, 5.0f * kScale[up_eq], 0.7071f}};
      up_eq_.Set(up, 2, fs_);
      up2_eq_.Set(up, 2, fs_);
    }
    const int sub_eq = int(c.toggle[1]);
    if (sub_eq != sub_eq_mode_) {
      sub_eq_mode_ = sub_eq;
      sub_eq_.Reset();
      if (sub_eq == 0)
        sub_eq_.Set(kV13Voicing, int(sizeof(kV13Voicing) / sizeof(EqStage)), fs_);
      else if (sub_eq == 1)
        sub_eq_.Set(kOrganPost, int(sizeof(kOrganPost) / sizeof(EqStage)), fs_);
      else
        sub_eq_.Set(kOrganPrePost, int(sizeof(kOrganPrePost) / sizeof(EqStage)), fs_, kOrganPrePostGainDb);
    }
    const int up2 = int(c.toggle[2]);
    if (up2 != up2_mode_) {
      // Two octaves up: the Terrarium bands up to the top frequency, with
      // a 24 dB/octave-like low-pass weight. (A switch can click softly.)
      up2_mode_ = up2;
      up2_count_ = 0;
      while (up2_count_ < kMainBands && MainHz(up2_count_) <= kUp2TopHz[up2]) {
        up2_weight_[up2_count_] = SubBandWeight(MainHz(up2_count_), 0.0f, kUp2LowPassHz[up2]);
        ++up2_count_;
      }
    }
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& l : level_) l.Snap(l.Target());
      high_pass_.Snap(high_pass_.Target());
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      // Read the wide interpolator's slot for this sample before a new
      // 8 kHz sample can arrive (Resample6 does the same internally).
      const float up2 = wide_.Output(wide_phase_);
      if (rs_.PushInput(x)) {
        rs_.PushOutput(OctaveStep(rs_.Low()));
        wide_.Push(up2_out_);
        wide_phase_ = 0;
      } else if (wide_phase_ < 5) {
        ++wide_phase_;
      }
      const float wet = rs_.Output() + up2;
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
    }
  }

  static float MainHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float MainSpacingHz(float hz) { return 0.027f * 0.69314718f * (hz + 420.0f); }
  static float MainBandwidthHz(int n) {
    const float a = MainHz(n + 1) - MainHz(n), b = MainHz(n) - MainHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }
  // The sub's pre-octave weight for an input band (Knob 6 high-pass, and
  // for Toggle 2 down the organ pre low-pass). For tests and the README.
  static float PreWeight(float hz, float hp_hz, int sub_eq_mode) {
    return SubBandWeight(hz, hp_hz, sub_eq_mode == 2 ? kOrganPreLowPassHz : 0.0f);
  }
  // |H| of the sub's post EQ at `hz`, in dB (for tests and the README).
  double SubEqDb(double hz) const { return sub_eq_.MagDb(hz); }

 private:
  // A complex 2-pole Butterworth band-pass (the Terrarium's design).
  struct Band {
    float hz = 0.0f, d0 = 0.0f;
    Complex d1, d2, c1, c2;  // coefficients
    Complex s1, s2, y, prev_y;

    void Design(float center, float fs, float bw) {
      // Audio EQ Cookbook low-pass (Q = 1/sqrt 2) with cutoff bw/2, then
      // every z^-1 replaced by e^(iw1) z^-1: the response slides up to the
      // band's centre and becomes one-sided (complex).
      hz = center;
      const double pi = 3.14159265358979323846;
      const double w0 = pi * bw / fs, cw = std::cos(w0), sw = std::sin(w0);
      const double a0 = 1.0 + std::sqrt(2.0) * sw / 2.0;
      const double g = (1.0 - cw) / (2.0 * a0);
      const double w1 = 2.0 * pi * center / fs;
      const double e1r = std::cos(w1), e1i = std::sin(w1);
      const double e2r = std::cos(2 * w1), e2i = std::sin(2 * w1);
      d0 = float(g);
      d1 = {float(e1r * 2 * g), float(e1i * 2 * g)};
      d2 = {float(e2r * g), float(e2i * g)};
      const double k1 = -2.0 * cw / a0, k2 = (1.0 - std::sqrt(2.0) * sw / 2.0) / a0;
      c1 = {float(e1r * k1), float(e1i * k1)};
      c2 = {float(e2r * k2), float(e2i * k2)};
      s1 = s2 = y = prev_y = {};
    }
    // Unit-length response at the frequency whose e^(iw) is u (|u| = 1).
    Complex Response(Complex u) const {
      const Complex e1 = Conj(u), e2 = e1 * e1;
      const Complex num = Complex{d0, 0.0f} + d1 * e1 + d2 * e2;
      const Complex den = Complex{1.0f, 0.0f} + c1 * e1 + c2 * e2;
      const Complex h = num * Conj(den);
      const float m2 = Norm2(h);
      return m2 > 1e-30f ? (1.0f / std::sqrt(m2)) * h : Complex{1.0f, 0.0f};
    }
    void Update(float x) {
      prev_y = y;
      y = s2 + Complex{d0 * x, 0.0f};
      s2 = s1 + x * d1 - c1 * y;
      s1 = x * d2 - c2 * y;
    }
  };

  // Square root of v with the angle halved into (-pi/2, pi/2], times |v|
  // (so |result| = |v|). With u = v / |v| on the unit circle, 1 + u points
  // exactly halfway between 1 and u (the diagonal of a rhombus), so the
  // half-angle arrow is (1 + u) / |1 + u|: one fast reciprocal square
  // root, where v14 used two exact square roots. Its real part is >= 0
  // and its imaginary part has v's sign, the same branch as before; at
  // u = -1 exactly (1 + u = 0) it takes +i, as v14 did.
  static Complex HalfAngle(Complex v, float inv_mag) {
    const Complex w{1.0f + v.re * inv_mag, v.im * inv_mag};
    const float n2 = Norm2(w);
    const Complex half = n2 > 1e-12f ? FastRsqrt(n2) * w : Complex{0.0f, v.im < 0.0f ? -1.0f : 1.0f};
    return {v.re * half.re + v.im * half.im, v.im * half.re - v.re * half.im};  // v * conj(half)
  }

  // One band's octave-down voices (see octave_sub for [2] and [3]).
  struct SubVoice {
    const Band* band;
    float sign, sign2;            // the Terrarium's unwrapped signs
    Complex down1, down2;         // sign * sqrt(y); sign2 * sqrt(down1)
    float lock, lock_gain;        // [2] sign lock: +-1 and its crossfade
    Complex lock2, lock2_gain;    // quarter-turn lock for down2 and its crossfade
    float mag, level, slow, local;
    Complex turn;
    float gate, gate_target, weight;
    float harm_k;  // 1 / (level + knee), for the per-band harmonics

    void Attach(const Band* b) {
      *this = SubVoice{};
      band = b;
      sign = sign2 = lock = lock_gain = gate = gate_target = weight = 1.0f;
      harm_k = 1.0f / kHarmKnee;
      lock2 = lock2_gain = {1.0f, 0.0f};
    }
  };
  // Compressor state, one per sub voice.
  struct Amp {
    float gain = 1.0f, dc = 0.0f;
  };
  struct Env {
    float sub = 0, lag = 0, gain = 1.0f;
  };

  float OctaveStep(float x) {
    UpdateWeights();
    for (int n = 0; n < kMainBands; ++n) main_[n].Update(x);
    for (int i = 0; i < fine_count_; ++i) fine_[i].Update(x);

    // Octave up: the Terrarium's, Re(y^2 / |y|) per band.
    // Two octaves up: Re(y^4 / |y|^3) on the bands up to 875 Hz.
    float up = 0.0f, up2 = 0.0f;
    const bool tick4 = (++tick_ & 3) == 0;
    for (int n = 0; n < kMainBands; ++n) {
      const Band& b = main_[n];
      const float m2 = Norm2(b.y);
      if (m2 < 1e-24f) continue;
      const float inv = FastRsqrt(m2);  // 1 / |y|
      up += (b.y.re * b.y.re - b.y.im * b.y.im) * inv;
      if (!want_up2_ || n >= up2_count_) continue;
      const Complex y2 = b.y * b.y, y4 = y2 * y2;
      up2 += up2_weight_[n] * y4.re * inv * inv * inv;
    }

    if (tick4) {
      UpdateGates();
      UpdateLocks();
    }

    float dn1 = 0.0f, dn2 = 0.0f, sub_power = 0.0f;
    for (int i = 0; i < sub_count_; ++i) {
      SubVoice& v = sub_[i];
      const Complex y = v.band->y, prev = v.band->prev_y;
      if (y.re < 0.0f && std::signbit(y.im) != std::signbit(prev.im)) v.sign = -v.sign;
      const float m2 = Norm2(y);
      v.gate += (v.gate_target > v.gate ? kGateOpen : kGateClose) * (v.gate_target - v.gate);
      v.lock_gain += kLockFade * (v.lock - v.lock_gain);
      v.lock2_gain = v.lock2_gain + kLockFade * (v.lock2 - v.lock2_gain);
      if (m2 < 1e-24f) {
        v.mag = 0.0f;
        v.level -= kLevelA * v.level;
        continue;
      }
      const float inv = FastRsqrt(m2);  // 1 / |y|
      v.mag = m2 * inv;
      v.level += kLevelA * (v.mag - v.level);
      v.turn = v.turn + kTurnA * (Conj(prev) * y - v.turn);
      const Complex prev_down1 = v.down1;
      v.down1 = v.sign * HalfAngle(y, inv);
      if (v.down1.re < 0.0f && std::signbit(v.down1.im) != std::signbit(prev_down1.im))
        v.sign2 = -v.sign2;
      const float g = v.weight * v.gate;
      if (g < 1e-4f) continue;  // gated or filtered out: skip the maths
      // [5] This band's sub plus its own 2nd and 3rd harmonics (v15).
      const float knee = v.harm_k;
      dn1 += g * Harmonics(v.lock_gain * v.down1, knee);
      sub_power += (g * v.mag) * (g * v.mag);
      if (want_dn2_) {
        v.down2 = v.sign2 * HalfAngle(v.down1, inv);  // |down1| = |y|
        dn2 += g * Harmonics(v.lock2_gain * v.down2, knee);
      }
    }

    // Envelope follow, then compressor, on each sub voice.
    const float shape = EnvelopeGain(sub_power);
    const float level = shape * std::sqrt(sub_power);
    dn1 = BassAmp(amp_[0], shape * dn1, level);
    if (want_dn2_) dn2 = BassAmp(amp_[1], shape * dn2, level);
    // The two-octave voices cost extra square roots and products per band:
    // skip them while their knobs are (and have settled at) zero.
    want_dn2_ = level_[2].Target() > 0.0f || level_[2].Value() > 1e-6f;
    want_up2_ = level_[3].Target() > 0.0f || level_[3].Value() > 1e-6f;

    const float sub = sub_eq_.Process(level_[0].Next() * dn1 + level_[2].Next() * dn2);
    up2_out_ = FlushDenormal(up2_eq_.Process(level_[3].Next() * up2));
    return FlushDenormal(up_eq_.Process(level_[1].Next() * up) + sub);
  }

  // Pre-octave weights: Knob 6 high-pass, and the organ pre low-pass on
  // Toggle 2 down.
  void UpdateWeights() {
    high_pass_.Next();
    if ((++weight_tick_ & 31) != 0) return;
    const float hp = kSubHighPassMaxHz * high_pass_.Value();
    if (std::fabs(hp - weights_hp_) <= 0.05f && sub_eq_mode_ == weights_mode_) return;
    weights_hp_ = hp;
    weights_mode_ = sub_eq_mode_;
    for (int i = 0; i < sub_count_; ++i) sub_[i].weight = PreWeight(sub_[i].band->hz, hp, sub_eq_mode_);
  }

  // [3] Band gate at v13's default (Knob 5 noon there): bands more than
  // 14 dB below the strongest within two places, or below 0.002, are
  // turned down as (level / threshold)^2.
  void UpdateGates() {
    for (int i = 0; i < sub_count_; ++i) {
      float local = 0.0f;
      for (int j = i - 2; j <= i + 2; ++j)
        if (j >= 0 && j < sub_count_) local = std::fmax(local, sub_[j].level);
      SubVoice& v = sub_[i];
      v.local = local;
      v.slow += 0.0247f * (v.level - v.slow);  // 20 ms (updated at 2 kHz)
      v.harm_k = 1.0f / (v.level + kHarmKnee);  // a divide at 2 kHz, not 8
      const float thr = std::fmax(kGateRel * local, kGateFloor);
      const float r = v.level / thr;
      v.gate_target = r >= 1.0f ? 1.0f : r * r;
    }
  }

  // [2] Sign locks, as in octave_sub, plus the quarter-turn lock for down2.
  void UpdateLocks() {
    for (int i = 1; i < sub_count_; ++i)
      if (RefIsLeft(i)) Lock(sub_[i], sub_[i - 1]);
    for (int i = sub_count_ - 2; i >= 0; --i)
      if (!RefIsLeft(i) && sub_[i + 1].level > sub_[i].level) Lock(sub_[i], sub_[i + 1]);
  }
  bool RefIsLeft(int i) const {
    if (i == 0) return false;
    const float l = sub_[i - 1].level, r = i + 1 < sub_count_ ? sub_[i + 1].level : 0.0f;
    return l > sub_[i].level && l >= r;
  }
  void Lock(SubVoice& v, const SubVoice& ref) const {
    if (v.level < 5e-4f || v.level < kLockRel * v.local) return;
    if (v.level < kDip * v.slow || ref.level < kDip * ref.slow) return;
    const Complex dt = v.turn * Conj(ref.turn);
    const float tt = std::sqrt(Norm2(v.turn) * Norm2(ref.turn));
    if (tt < 1e-30f || std::fabs(dt.im) > kSameFreq * tt) return;
    const Complex u = (1.0f / std::sqrt(Norm2(ref.turn))) * ref.turn;  // e^(iw)
    // A partial reaches band i turned by its filter phase phi_i(w); done
    // right, its sub is turned by phi_i / 2 and its sub2 by phi_i / 4.
    const Complex hv = HalfAngle(v.band->Response(u), 1.0f);
    const Complex hr = HalfAngle(ref.band->Response(u), 1.0f);
    const Complex rel = v.down1 * Conj(ref.down1) * Conj(hv * Conj(hr));
    if (v.lock * ref.lock * rel.re < kFlipDot * v.mag * ref.mag) v.lock = -v.lock;
    if (!want_dn2_) return;
    // down2: four candidates (x1, xi, x-1, x-i). Turn to the best one if
    // the current is more than ~78 degrees off.
    const Complex qv = HalfAngle(hv, 1.0f), qr = HalfAngle(hr, 1.0f);
    const Complex rel2 = (v.lock2 * v.down2) * Conj(ref.lock2 * ref.down2) * Conj(qv * Conj(qr));
    const float m = std::sqrt(Norm2(rel2));
    if (rel2.re >= 0.2f * m) return;
    // Re(r * rel2) for r = i, -1, -i is -im, -re, im.
    Complex r = {-1.0f, 0.0f};
    float best = -rel2.re;
    if (-rel2.im > best) best = -rel2.im, r = {0.0f, 1.0f};
    if (rel2.im > best) r = {0.0f, -1.0f};
    v.lock2 = r * v.lock2;
  }

  // [4] Envelope follow, as in v13B/C: undo the band filters' smear.
  float EnvelopeGain(float sub_power) {
    Env& e = env_;
    e.sub += kEnvA * (std::sqrt(sub_power) - e.sub);
    e.lag += kLagA * (e.sub - e.lag);
    const float r = (e.sub + 1e-5f) / (e.lag + 1e-5f);
    const float g = Clamp(r * r, 0.25f, 2.5f);
    e.gain += kGainA * (g - e.gain);
    return e.gain;
  }

  // One band's sub arrow z (|z| = |y|) plus its 2nd and 3rd harmonics:
  // Re(z + h2 z^2 k + h3 z^3 k^2), k = 1 / (level + knee) (level = |y|
  // smoothed over ~2 ms, so k is refreshed with the gates at 2 kHz). For a quiet band
  // (|y| << knee) the harmonics shrink like a tube's when driven softly;
  // for a loud one they approach h2 and h3 of the fundamental.
  static float Harmonics(Complex z, float k) {
    const Complex z2 = z * z, z3 = z2 * z;
    return z.re + kHarm2 * k * z2.re + kHarm3 * k * k * z3.re;
  }

  // Compressor (3:1, 5/120 ms), as in v13C. v14's tube came after it; v15
  // makes those harmonics per band instead (see the header). The DC
  // blocker stays as a guard: it costs one multiply.
  static float BassAmp(Amp& a, float s, float level) {
    const float target = level > kCompThr ? std::pow(kCompThr / level, 1.0f - 1.0f / 3.0f) : 1.0f;
    a.gain += (target < a.gain ? kCompAtk : kCompRel) * (target - a.gain);
    const float y = kCompMakeup * a.gain * s;
    a.dc += kDcA * (y - a.dc);
    return y - a.dc;
  }

  static constexpr float kLevelA = 0.0606f, kTurnA = 0.0606f;
  static constexpr float kGateOpen = 0.0606f, kGateClose = 0.0083f;
  static constexpr float kGateRel = 0.2f, kGateFloor = 0.002f;
  static constexpr float kLockFade = 0.0124f;
  static constexpr float kLockRel = 0.1f, kDip = 0.7f, kFlipDot = -0.5f, kSameFreq = 0.0024f;
  static constexpr float kEnvA = 0.0606f, kLagA = 0.00623f, kGainA = 0.0308f;
  static constexpr float kCompThr = 0.06f, kCompMakeup = 1.4f, kCompAtk = 0.0247f, kCompRel = 0.00104f;
  // Per-band harmonics, fitted to v14's tube: h2 -35/-29/-27/-25 dB and
  // h3 -49/-38/-33/-30 dB at input 0.05/0.1/0.2/0.4; these give
  // -31/-28/-26/-25 and -46/-39/-34/-31.
  static constexpr float kHarm2 = 0.12f, kHarm3 = 0.03f, kHarmKnee = 0.05f;
  static constexpr float kDcA = 0.0078f;

  float sr_ = 48000.0f, fs_ = 8000.0f;
  Resample6 rs_;
  Upsample6Wide wide_;
  int wide_phase_ = 0;
  Band main_[kMainBands];
  Band fine_[kMaxFine];
  SubVoice sub_[kMaxSub];
  float up2_weight_[kMainBands] = {};
  int fine_count_ = 0, first_main_ = 0, sub_count_ = 0, up2_count_ = 0;
  Smoothed level_[4];  // down, up, down2, up2
  Smoothed dry_, high_pass_;
  EqChain up_eq_, up2_eq_, sub_eq_;
  Env env_;
  Amp amp_[2];
  float up2_out_ = 0.0f;
  bool want_dn2_ = false, want_up2_ = false;
  int up_eq_mode_ = -1, sub_eq_mode_ = -1, weights_mode_ = -1, up2_mode_ = -1;
  float weights_hp_ = -1.0f;
  unsigned weight_tick_ = 0, tick_ = 0;
  bool first_controls_ = true;
};

}  // namespace fx::octave_organ

// octave: the finished polyphonic octave pedal (version 17 of the
// comparison; the experiments are in dev/octave/, with the whole story in
// dev/octave/README.md). Read README.md here first for the controls and
// the algorithm step by step; this header explains the pieces in code
// order.
//
// The octave voices are built on the Terrarium poly octave (a bank of
// narrow complex filters; dev/octave/octave_terrarium/effect.h explains
// it from scratch). On top of that:
//   - v13C's octave down (dev/octave/octave_sub/effect.h): fine bass
//     bank, sign lock, band gate, envelope follow, compressor;
//   - v14: a sub EQ matched to organ bass notes, as a pre-octave filter
//     (on what feeds the octave down) and a post-octave filter (on the
//     sub); two octaves down treated like the sub (sign lock for its
//     four-way ambiguity, harmonics, envelope, compressor); two octaves up;
//   - v15: the tube replaced by per-band harmonics (below);
//   - v16: Shiv's panel, and a Leslie / doubling chorus (Toggle 1) and
//     aging (Toggle 2) after the octaves: core/fx/leslie.h, doubler.h,
//     aging.h;
//   - v17: a fast octave up (each band's filter phase undone before
//     doubling; see FAST OCTAVE UP in OctaveStep).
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
// THE SUB EQ (Toggle 3; the measurements are in README.md)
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
// Toggle 3 (Toggle 2 before v16): up = "transposed guitar" EQ on every
// octave voice (v18; v13C's sub EQ before), middle = organ EQ (post
// only), down = organ EQ (pre + post).
//
// TWO OCTAVES DOWN: halving the sub's angle again (the Terrarium's
// "down2"). It has a four-way ambiguity (x1, xi, x-1, x-i), so the sign
// lock becomes a quarter-turn lock: each band's sub2 arrow is rotated by
// the quarter turn that best agrees with its stronger neighbour's, after
// allowing for a quarter of the filters' phase difference.
//
// TWO OCTAVES UP: quadruple each band's angle: y^4 / |y|^3 (the octave
// up's y^2 / |y|, squared again). Input above 875 Hz can't be used (its
// output would pass the 8 kHz rate's 4 kHz limit); since v16 the range is
// fixed at 600 Hz (v14 offered 875 / 600 / 400 Hz on Toggle 3). It leaves
// through its own wide interpolator (core/fx/upsample6_wide.h), since the
// Terrarium's stops at 1.8 kHz. We also tried the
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
#include "fx/aging.h"
#include "fx/biquad.h"
#include "fx/doubler.h"
#include "fx/leslie.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/resample6.h"
#include "fx/smooth.h"
#include "fx/sub_band.h"
#include "fx/upsample6_wide.h"

namespace fx::octave {

constexpr int kMainBands = 80;  // the Terrarium's bank
constexpr int kMaxFine = 48;    // the sub's bass bank (32 are used)
constexpr int kMaxSub = kMaxFine + kMainBands;
constexpr float kFineTopHz = 300.0f;
constexpr float kFineDensity = 1.5f;
// Two octaves up: highest input band and its low-pass weight, per range
// (v14's Toggle 3; v16 uses kUp2Range = middle).
constexpr float kUp2TopHz[3] = {875.0f, 600.0f, 400.0f};
constexpr float kUp2LowPassHz[3] = {700.0f, 480.0f, 320.0f};

// (Toggle 3 up was v13C's sub EQ until v17: the v12 bass voicing plus
// half of the Terrarium shelves; it is in dev/octave/octave_sub.)
// Toggle 3 middle: organ match, post-octave only. Measured flat (no EQ),
// v13C's sub already sits within +-1.6 dB of the organ notes from 63 to
// 800 Hz; v12's voicing plus the Terrarium's half shelves were what made
// it 2-3 dB heavy at 80-130 Hz and 2-3 dB thin at 250-320 Hz. So this is
// nearly flat: a rumble high-pass and two small corrections.
constexpr EqStage kOrganPost[] = {
    {Biquad::kHighPass, 40.0f, 0.0f, 0.7071f},
    {Biquad::kPeak, 100.0f, -1.0f, 0.9f},
    {Biquad::kPeak, 280.0f, 1.0f, 1.2f},
};
// Toggle 3 down: organ match, pre + post. Pre: a low-pass (24 dB/octave-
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
// v13C's level on the test recording, so Toggle 3 compares tone, not level.
constexpr float kOrganPrePostGainDb = 1.8f;

// Toggle 3 up (v18): "transposed guitar" EQ, one per octave voice. Goal:
// sound like a guitar PLAYED an octave (or two) higher or lower, not like
// the same guitar with its whole spectrum slid up or down.
//
// A guitar note's harmonic levels come from two kinds of things:
//   s(k): the string and the pluck, which depend on the harmonic NUMBER k
//         (they move with the pitch, so octaving already keeps them right);
//   b(F): the pickup and the instrument's fixed responses, which depend on
//         the absolute FREQUENCY F (a guitar played higher keeps them where
//         they are, but octaving moves them by the octave).
// We fitted dB(k, F) = s(k) + b(F) + note level to ~1000 notes (11,600
// partials) found in Shiv's recording. A voice that moves partials by a
// ratio R then needs G(F) = b(F) - b(F / R) to put b back where a played
// note would have it. (The fit can't tell a tilt in b from a tilt in s,
// but a tilt only changes G by a constant, i.e. the voice's level.) The
// curves were smoothed over half an octave, applied at 60% strength (the
// fit is noisiest at the ends) and fitted with these biquads; the fits
// are within 0.3-0.6 dB RMS. In words: the up voices keep more of their
// lows and lose some honk at 0.5-2 kHz; the down voices lose boom below
// ~100 Hz and gain body at 200-600 Hz, like a baritone guitar rather than
// a bass or an organ.
constexpr EqStage kTransposedUp1[] = {
    {Biquad::kLowShelf, 144.0f, 10.0f, 0.56f},
    {Biquad::kPeak, 833.0f, -3.8f, 0.84f},
};
constexpr EqStage kTransposedUp2[] = {
    {Biquad::kLowShelf, 376.0f, 10.0f, 0.73f},
    {Biquad::kPeak, 1083.0f, -3.1f, 0.74f},
    {Biquad::kPeak, 1891.0f, -2.2f, 1.0f},
};
constexpr EqStage kTransposedDn1[] = {
    {Biquad::kHighPass, 30.0f, 0.0f, 0.7071f},  // rumble guard
    {Biquad::kLowShelf, 60.0f, -10.0f, 0.47f},
    {Biquad::kPeak, 401.0f, 4.3f, 0.74f},
};
constexpr EqStage kTransposedDn2[] = {
    {Biquad::kHighPass, 25.0f, 0.0f, 0.7071f},
    {Biquad::kLowShelf, 83.0f, -8.4f, 0.69f},
    {Biquad::kPeak, 350.0f, 7.9f, 0.4f},
};
// Level trims so each voice keeps v17's loudness on the test recording.
constexpr float kTransposedUp1Db = -4.7f, kTransposedUp2Db = -4.7f;
constexpr float kTransposedDn1Db = -0.4f, kTransposedDn2Db = -1.1f;

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave",
        "Polyphonic octaves (v15 sub, two up and two down) with Leslie / doubling chorus and aging (v16).",
        {"Octave down level (0 to 200%, unity at noon)", "Dry level (0 to 200%, unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Toggle 1 effect intensity (Leslie depth / doubling amount)",
         "Two octaves up level (unity at noon)"},
        {"Effect: up=Leslie mid=none down=doubling chorus",
         "Aging: up=vintage EQ (band-pass) mid=normal down=mild hiss",
         "Octave EQ: up=transposed guitar (all 4 voices) mid=organ match sub, post-octave down=organ match sub, pre + post"},
        "Leslie speed: press to switch fast (tremolo) / slow (chorale)",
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
    leslie_.Init(sr_);
    doubler_.Init(sr_);
    aging_.Init(sr_);
    leslie_mix_.Init(sr_, 30.0f, 0.0f);
    doubler_mix_.Init(sr_, 30.0f, 0.0f);
    first_controls_ = true;
  }

  void SetControls(const Controls& c) override {
    // v16 panel: K1 down, K2 dry, K3 up, K4 two down, K5 Toggle 1 effect
    // intensity, K6 two up.
    level_[0].SetTarget(2.0f * c.knob[0]);  // octave down
    dry_.SetTarget(2.0f * c.knob[1]);
    level_[1].SetTarget(2.0f * c.knob[2]);  // octave up
    level_[2].SetTarget(2.0f * c.knob[3]);  // two down
    level_[3].SetTarget(2.0f * c.knob[5]);  // two up
    leslie_.SetIntensity(c.knob[4]);
    doubler_.SetIntensity(c.knob[4]);
    // Fixed since v16 (they lost their controls): sub high-pass at 125 Hz
    // (v15's noon), half Terrarium shelves on the up voices (v15's middle),
    // two-up input to 600 Hz (v15's middle).
    high_pass_.SetTarget(0.5f);
    // Up voices: the Terrarium's octave EQ at half strength, except on
    // Toggle 3 up, where every voice gets its "transposed guitar" EQ.
    const int up_eq = c.toggle[2] == Toggle::Up ? 0 : 1;
    if (up_eq != up_eq_mode_) {
      up_eq_mode_ = up_eq;
      if (up_eq == 0) {
        up_eq_.Set(kTransposedUp1, 2, fs_, kTransposedUp1Db);
        up2_eq_.Set(kTransposedUp2, 3, fs_, kTransposedUp2Db);
      } else {
        const EqStage up[] = {{Biquad::kHighShelf, 140.0f, -5.5f, 0.7071f},
                              {Biquad::kLowShelf, 160.0f, 2.5f, 0.7071f}};
        up_eq_.Set(up, 2, fs_);
        up2_eq_.Set(up, 2, fs_);
      }
    }
    if (up2_mode_ < 0) {
      // Two octaves up: the Terrarium bands up to the top frequency, with
      // a 24 dB/octave-like low-pass weight.
      up2_mode_ = kUp2Range;
      up2_count_ = 0;
      while (up2_count_ < kMainBands && MainHz(up2_count_) <= kUp2TopHz[kUp2Range]) {
        up2_weight_[up2_count_] = SubBandWeight(MainHz(up2_count_), 0.0f, kUp2LowPassHz[kUp2Range]);
        ++up2_count_;
      }
    }
    // Toggle 3: sub EQ (was Toggle 2 in v14/v15).
    const int sub_eq = int(c.toggle[2]);
    if (sub_eq != sub_eq_mode_) {
      sub_eq_mode_ = sub_eq;
      sub_eq_.Reset();
      dn2_eq_.Reset();
      if (sub_eq == 0) {
        sub_eq_.Set(kTransposedDn1, 3, fs_, kTransposedDn1Db);
        dn2_eq_.Set(kTransposedDn2, 3, fs_, kTransposedDn2Db);
      } else if (sub_eq == 1)
        sub_eq_.Set(kOrganPost, int(sizeof(kOrganPost) / sizeof(EqStage)), fs_);
      else
        sub_eq_.Set(kOrganPrePost, int(sizeof(kOrganPrePost) / sizeof(EqStage)), fs_, kOrganPrePostGainDb);
    }
    // Toggle 1: up = Leslie, middle = none, down = doubling chorus. Each
    // fades in or out over ~30 ms, so flipping the switch doesn't click.
    const Toggle t1 = c.toggle[0];
    // An effect that has fully faded out stops running (saving CPU); its
    // delay lines then hold old audio, so empty them before it returns.
    if (t1 == Toggle::Up && leslie_mix_.Value() == 0.0f) leslie_.Clear();
    if (t1 == Toggle::Down && doubler_mix_.Value() == 0.0f) doubler_.Clear();
    leslie_mix_.SetTarget(t1 == Toggle::Up ? 1.0f : 0.0f);
    doubler_mix_.SetTarget(t1 == Toggle::Down ? 1.0f : 0.0f);
    // Footswitch 1: Leslie speed, fast (tremolo) <-> slow (chorale).
    if (c.fs1_pressed) leslie_.SetFast(!leslie_.Fast());
    // Toggle 2: up = vintage EQ, middle = normal, down = hiss.
    aging_.SetMode(int(c.toggle[1]));
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& l : level_) l.Snap(l.Target());
      high_pass_.Snap(high_pass_.Target());
      leslie_mix_.Snap(leslie_mix_.Target());
      doubler_mix_.Snap(doubler_mix_.Target());
      leslie_.SnapIntensity();
      doubler_.SnapIntensity();
      aging_.Snap();
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    leslie_.BeginBlock(n);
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
      float l = dry * in_l[i] + wet, r = dry * in_r[i] + wet;
      // Toggle 1 effect, on the whole mix (dry and octaves together, as if
      // the pedal fed a Leslie cabinet or a doubling chorus).
      const float lm = Fade(leslie_mix_), dm = Fade(doubler_mix_);
      if (lm > 0.0f || dm > 0.0f) {
        const float m = 0.5f * (l + r);
        float el = 0.0f, er = 0.0f;
        if (lm > 0.0f) {
          float a, b;
          leslie_.Process(m, a, b);
          el += lm * (a - l);
          er += lm * (b - r);
        }
        if (dm > 0.0f) {
          float a, b;
          doubler_.Process(m, a, b);
          el += dm * (a - l);
          er += dm * (b - r);
        }
        l += el;
        r += er;
      }
      // Toggle 2: aging, last, as if the whole rig was recorded long ago.
      aging_.Process(l, r);
      out_l[i] = SoftLimit(l);
      out_r[i] = SoftLimit(r);
    }
  }

  // A fade's next value, finishing at exactly 0 so the faded-out effect
  // can stop running.
  static float Fade(Smoothed& s) {
    const float v = s.Next();
    if (s.Target() == 0.0f && v < 1e-4f) {
      s.Snap(0.0f);
      return 0.0f;
    }
    return v;
  }

  static float MainHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float MainSpacingHz(float hz) { return 0.027f * 0.69314718f * (hz + 420.0f); }
  static float MainBandwidthHz(int n) {
    const float a = MainHz(n + 1) - MainHz(n), b = MainHz(n) - MainHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }
  // The sub's pre-octave weight for an input band (Knob 6 high-pass, and
  // for Toggle 3 down the organ pre low-pass). For tests and the README.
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
    // Fast octave up (the v6 Terrarium port's "fast up"): the band's mean
    // frequency as an averaged one-sample turn, and the conjugate of the
    // filter's phase there, which is undone before doubling.
    Complex turn, unphase = {1.0f, 0.0f};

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
      s1 = s2 = y = prev_y = turn = {};
      unphase = {1.0f, 0.0f};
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
      if (kFastUp) {
        // FAST OCTAVE UP. A partial at frequency w reaches several
        // neighbouring bands, and each band shifts it by its own filter
        // phase. Doubling the angle doubles those shifts, so the bands'
        // octaves start out partly out of step and only settle once the
        // narrow filters have fully rung up (40-80 ms). Measuring w per
        // band (the averaged turn y[n] conj(y[n-1])) and rotating y back
        // by the filter's phase at w lines the bands up from the start.
        Band& bm = main_[n];
        bm.turn = bm.turn + kFastUpA * (Conj(bm.prev_y) * bm.y - bm.turn);
        // The average is slow (64 ms), so refreshing the correction at
        // 500 Hz loses nothing and costs a sixteenth of doing it per sample.
        if ((tick_ & 15) == 0) {
          const float t2 = Norm2(bm.turn);
          if (t2 > 1e-30f) bm.unphase = Conj(bm.Response(FastRsqrt(t2) * bm.turn));
        }
        const Complex yc = b.y * bm.unphase;
        up += (yc.re * yc.re - yc.im * yc.im) * inv;
      } else {
        up += (b.y.re * b.y.re - b.y.im * b.y.im) * inv;
      }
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

    // Toggle 3 up gives two down its own EQ; otherwise both subs share one.
    const float l0 = level_[0].Next(), l2 = level_[2].Next();
    const float sub = sub_eq_mode_ == 0 ? sub_eq_.Process(l0 * dn1) + dn2_eq_.Process(l2 * dn2)
                                        : sub_eq_.Process(l0 * dn1 + l2 * dn2);
    up2_out_ = FlushDenormal(up2_eq_.Process(level_[3].Next() * up2));
    return FlushDenormal(up_eq_.Process(level_[1].Next() * up) + sub);
  }

  // Pre-octave weights: Knob 6 high-pass, and the organ pre low-pass on
  // Toggle 3 down.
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
  // Fast octave up: on, frequency averaged over ~64 ms (at 8 kHz). Only
  // the turn's direction is used, so a slow average still points the right
  // way within a few ms of a new note, and it measured cleaner than 2-32 ms
  // averages (a steadier frequency gives a steadier correction).
  static constexpr bool kFastUp = true;
  static constexpr float kFastUpA = 0.00195f;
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
  EqChain up_eq_, up2_eq_, sub_eq_, dn2_eq_;
  Env env_;
  Amp amp_[2];
  float up2_out_ = 0.0f;
  bool want_dn2_ = false, want_up2_ = false;
  int up_eq_mode_ = -1, sub_eq_mode_ = -1, weights_mode_ = -1, up2_mode_ = -1;
  float weights_hp_ = -1.0f;
  unsigned weight_tick_ = 0, tick_ = 0;
  bool first_controls_ = true;
  // v16 effects stage.
  Leslie leslie_;
  Doubler doubler_;
  Aging aging_;
  Smoothed leslie_mix_, doubler_mix_;
  static constexpr int kUp2Range = 1;  // 600 Hz, fixed since v16
};

}  // namespace fx::octave

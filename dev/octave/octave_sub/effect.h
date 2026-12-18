// octave_sub: the Terrarium poly octave (our port, v6a) with a reworked
// octave down. Version 13 of the poly-octave comparison. Toggle 3 picks one
// of three sub versions, each adding to the one before:
//
//   up     = 13A "top 3": finer bass bands, sign-locked halving, band gate
//   middle = 13B "top 4": 13A + the sub's level follows the dry note
//   down   = 13C "all 5": 13B + light compression and tube-style warmth
//
// The octave up, the two-octaves-down voice, the sub's input band (Knob 6,
// Toggle 2) and the Octave EQ with its bass voicing (Toggle 1) are the same
// as in octave_terrarium, so a T3 flip compares sub engines only.
//
// HOW THE TERRARIUM MAKES A SUB (see dev/octave/octave_terrarium/effect.h)
// 80 narrow complex band-pass filters split the guitar into bands. Each
// band's output y is close to one partial: an arrow rotating at the
// partial's frequency. Halving its angle gives an arrow at half the
// frequency, i.e. that partial an octave down. The sum over bands is the
// sub. Halving an angle is ambiguous: sqrt(y) and -sqrt(y) are both valid,
// so each band keeps a sign that it flips whenever y's angle wraps (crosses
// -pi/+pi), which keeps its own sub continuous.
//
// WHAT 13A CHANGES (three ideas)
// 1. Finer bass bands for the sub. Below ~300 Hz the sub gets its own
//    bank, 1.5x as dense and 1.5x as narrow as the Terrarium's (whose
//    bands there are already only ~18-24 Hz wide). Two partials less than
//    a bandwidth apart share a band, and halving a sum of two arrows is
//    not the sum of the halves: it makes a smear of sidebands (roughness).
//    Narrower bands keep close low partials (chord notes, slightly detuned
//    strings, the 2nd harmonic of one note near the 3rd of another) apart.
//    The price is time: a filter 1.5x narrower takes ~1.5x longer to ring
//    up, so the sub of low notes speaks a few ms later. Bands above 300 Hz,
//    and the octave up everywhere, are unchanged.
// 2. Sign-locked halving. One partial lights up 3-4 neighbouring bands,
//    and each band picks its +/- sign on its own. When the signs disagree
//    the copies of that partial's sub cancel; when a sign flips mid-note
//    (it can, whenever two partials beat inside a band and the arrow swings
//    near zero) the sub jumps by 180 degrees: a click or a rough patch.
//    Here every band compares its sub arrow with its stronger neighbour's
//    (the one closer to the partial's peak) and, if they point opposite
//    ways and carry the same frequency, flips its sign to agree. This is
//    the band version of a phase vocoder's "phase locking to peaks"
//    (Laroche & Dolson 1999). The comparison allows for the filters' own
//    phase at that frequency, decides only for bands that are loud, steady
//    and not in a beat's dip, and the flip is a 10 ms crossfade, not a jump.
// 3. A per-band gate (downward expander). A band with no clear partial in
//    it (between notes, or under a louder neighbour's skirt) holds noise,
//    and the half-angle of noise is more noise: the sub's hiss and
//    "fizz". Each band's level is compared with the strongest band within
//    two places and with an absolute floor; below that it is turned down
//    steeply (gain (level/threshold)^2, a 1:3 expander). Knob 5 sets how
//    hard (0 = gate off, noon = default).
//
// 13B ADDS (idea 4): the sub follows the dry note's envelope. The narrow
// bands smear the note's envelope in time, so the sub swells in and hangs
// on after the note stops. Rather than measure the dry (which wobbles,
// see EnvelopeGain), B undoes the smear: it compares the sub's envelope
// with its own 20 ms average, boosts while the note rises (up to +8 dB)
// and cuts while it falls. On the test chords this brings the sub's
// attack in up to ~20 ms sooner and shortens its tail by 8-25 ms, with no
// added roughness.
//
// 13C ADDS (idea 5): what a bass amp does. A gentle compressor (3:1, 5 ms
// attack, 120 ms release) evens out notes, then an asymmetric tanh
// "tube" stage adds mostly 2nd and 3rd harmonics, so the sub's pitch can
// be heard on small speakers and it sits in a mix like a bass.
//
//   in -+---------------------------------------------------- x dry --> + -> limit -> out
//       |                                                               ^
//       +-> 48k -> 8k -+-> 80 Terrarium bands -> up, down2 (and the     |
//                      |   sub above 300 Hz)                            |
//                      +-> fine bass bank (sub below 300 Hz)            |
//                          sub: sign lock -> gate -> [B env] -> [C comp, tube]
//                          -> levels -> Octave EQ -> 48k ----------------+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/resample6.h"
#include "fx/smooth.h"
#include "fx/sub_band.h"

namespace fx::octave_sub {

constexpr int kMainBands = 80;  // the Terrarium's bank
constexpr int kMaxFine = 48;    // the sub's bass bank (about 30 are used)
constexpr int kMaxSub = kMaxFine + kMainBands;
constexpr float kFineTopHz = 300.0f;  // the fine bank hands over here
constexpr float kFineDensity = 1.5f;  // below 200 Hz, easing to 1 at 300 Hz

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_sub",
        "Polyphonic octaves: Terrarium port with reworked sub versions A/B/C (v13).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Sub band gate: 0 = off, noon = default, 1 = strong",
         "Sub high-pass: 0 = off, 1 = 250 Hz (by band frequency)"},
        {"Octave EQ: up=Terrarium (-11 dB highs, +5 dB lows) mid=half + bass voicing on the sub down=flat",
         "Sub low-pass: up=off mid=1 kHz down=600 Hz",
         "Sub version: up=A (fine bands, sign lock, gate) mid=B (A + follows dry envelope) down=C (B + compressor, tube)"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / Resample6::kFactor;
    rs_.Reset();
    for (int n = 0; n < kMainBands; ++n) main_[n].Design(MainHz(n), fs_, MainBandwidthHz(n));
    // The fine bank: step up from 60 Hz by the Terrarium's spacing divided
    // by the density, then stretch so the last step lands exactly on the
    // first Terrarium band at or above 300 Hz (where the sub hands over).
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
    // Stretch so that `count` steps reach `top`: the last natural step was
    // cut short, so scale every step a little.
    const float scale = (top - hz[0]) / (hz[count - 1] + MainSpacingHz(hz[count - 1]) - hz[0]);
    for (int i = 1; i < count; ++i) hz[i] = hz[0] + (hz[i] - hz[0]) * scale;
    hz[count] = top;
    fine_count_ = count;
    for (int i = 0; i < count; ++i) {
      const float a = hz[i + 1] - hz[i];
      const float b = i > 0 ? hz[i] - hz[i - 1] : a;
      fine_[i].Design(hz[i], fs_, 2.0f * a * b / (a + b));  // bandwidth = 2 x spacing
    }
    // One ordered list of the bands the sub is made from, low to high.
    sub_count_ = 0;
    for (int i = 0; i < fine_count_; ++i) sub_[sub_count_++].Attach(&fine_[i]);
    for (int n = first_main_; n < kMainBands; ++n) sub_[sub_count_++].Attach(&main_[n]);

    for (int i = 0; i < 3; ++i) level_[i].Init(fs_, 20.0f, 0.0f);
    high_pass_.Init(fs_, 20.0f, 0.0f);
    gate_amount_.Init(fs_, 20.0f, 0.5f);
    voicing_.Init(fs_);
    weights_hp_ = weights_lp_ = -1.0f;
    dry_.Init(sr_, 20.0f, 1.0f);
    eq_mode_ = -1;
    version_ = 0;
    for (auto& m : mix_) m.Init(fs_, 15.0f, 0.0f);
    env_ = {};
    comp_ = {};
    tube_dc_ = 0.0f;
    tick_ = 0;
    first_controls_ = true;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(2.0f * c.knob[0]);
    level_[0].SetTarget(2.0f * c.knob[1]);
    level_[1].SetTarget(2.0f * c.knob[2]);
    level_[2].SetTarget(2.0f * c.knob[3]);
    gate_amount_.SetTarget(c.knob[4]);
    const int eq = int(c.toggle[0]);
    if (eq != eq_mode_) {
      eq_mode_ = eq;
      voicing_.Reset();
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      high_shelf_.Set(-11.0f * kScale[eq], 140.0f, sr_, true);
      low_shelf_.Set(5.0f * kScale[eq], 160.0f, sr_, false);
    }
    high_pass_.SetTarget(c.knob[5]);
    low_pass_hz_ = kSubLowPassHz[int(c.toggle[1])];
    // Toggle 3: the B and C stages fade in and out (15 ms) rather than
    // switching, so a flip mid-note doesn't click.
    version_ = int(c.toggle[2]);
    mix_[0].SetTarget(version_ >= 1 ? 1.0f : 0.0f);  // B: envelope follow
    mix_[1].SetTarget(version_ >= 2 ? 1.0f : 0.0f);  // C: compressor + tube
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& l : level_) l.Snap(l.Target());
      high_pass_.Snap(high_pass_.Target());
      gate_amount_.Snap(gate_amount_.Target());
      for (auto& m : mix_) m.Snap(m.Target());
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      if (rs_.PushInput(x)) rs_.PushOutput(OctaveStep(rs_.Low()));
      const float wet = low_shelf_.Process(high_shelf_.Process(rs_.Output()));
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
    }
  }

  // The Terrarium's band layout: 60 Hz to ~1.7 kHz, nearly linear spacing
  // at the bottom (9 Hz apart at 60 Hz), each band twice its spacing wide.
  static float MainHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float MainSpacingHz(float hz) { return 0.027f * 0.69314718f * (hz + 420.0f); }
  static float MainBandwidthHz(int n) {
    const float a = MainHz(n + 1) - MainHz(n), b = MainHz(n) - MainHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }
  // For tests and the README.
  int FineBandCount() const { return fine_count_; }
  float FineHz(int i) const { return fine_[i].hz; }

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

  // Square root of v with the angle halved into (-pi/2, pi/2]: cos and sin
  // of half the angle from the half-angle formulas, no trig.
  static Complex HalfAngle(Complex v, float inv_mag) {
    const float x = 0.5f * v.re * inv_mag;  // cos(angle) / 2
    const float c = std::sqrt(std::fmax(0.5f + x, 0.0f));
    const float d = (v.im < 0.0f ? -1.0f : 1.0f) * std::sqrt(std::fmax(0.5f - x, 0.0f));
    return {v.re * c + v.im * d, v.im * c - v.re * d};  // v * conj(half)
  }

  // One band's octave-down voices.
  struct SubVoice {
    const Band* band = nullptr;
    float sign = 1.0f, sign2 = 1.0f;  // the Terrarium's unwrapped signs
    Complex down1;                    // sign * sqrt(y), length |y|
    float lock = 1.0f, lock_gain = 1.0f;  // [2] sign lock: target and crossfade
    float mag = 0.0f, level = 0.0f;       // |y| and its 2 ms average
    Complex turn;                         // [2] average of y[n] conj(y[n-1]): frequency
    float gate = 1.0f, gate_target = 1.0f;  // [3]
    float local = 0.0f;                     // strongest level within 2 bands
    float slow = 0.0f;                      // 20 ms level
    float weight = 1.0f;                    // sub input band (Knob 6, Toggle 2)

    void Attach(const Band* b) {
      *this = SubVoice{};
      band = b;
    }
  };

  float OctaveStep(float x) {
    UpdateWeights();
    for (int n = 0; n < kMainBands; ++n) main_[n].Update(x);
    for (int i = 0; i < fine_count_; ++i) fine_[i].Update(x);

    // The octave up: the Terrarium's, unchanged. Re(y^2 / |y|) per band.
    float up = 0.0f;
    for (int n = 0; n < kMainBands; ++n) {
      const Complex y = main_[n].y;
      const float m2 = Norm2(y);
      if (m2 > 1e-24f) up += (y.re * y.re - y.im * y.im) / std::sqrt(m2);
    }

    // Every 4th sample (2 kHz): decide gates and sign locks from the band
    // levels. Cheap, and 0.5 ms is far finer than any of their time scales.
    if ((++tick_ & 3) == 0) {
      UpdateGates();
      UpdateLocks();
    }

    // Two octaves down costs two more square roots per band: skip it
    // while its knob is (and has settled at) zero.
    const bool want_dn2 = level_[2].Target() > 0.0f || level_[2].Value() > 1e-6f;
    float dn1 = 0.0f, dn2 = 0.0f, sub_power = 0.0f;
    for (int i = 0; i < sub_count_; ++i) {
      SubVoice& v = sub_[i];
      const Complex y = v.band->y, prev = v.band->prev_y;
      // The Terrarium's unwrap: y crossed the negative real axis, so its
      // angle jumped by 2 pi and the half angle by pi; flip to stay smooth.
      if (y.re < 0.0f && std::signbit(y.im) != std::signbit(prev.im)) v.sign = -v.sign;
      const float m2 = Norm2(y);
      v.gate += (v.gate_target > v.gate ? kGateOpen : kGateClose) * (v.gate_target - v.gate);
      v.lock_gain += kLockFade * (v.lock - v.lock_gain);
      if (m2 < 1e-24f) {
        v.mag = 0.0f;
        v.level -= kLevelA * v.level;
        continue;
      }
      const float inv = 1.0f / std::sqrt(m2);
      v.mag = m2 * inv;
      v.level += kLevelA * (v.mag - v.level);
      v.turn = v.turn + kTurnA * (Conj(prev) * y - v.turn);
      const Complex prev_down1 = v.down1;
      v.down1 = v.sign * HalfAngle(y, inv);
      // The second unwrap must run every sample to stay right.
      if (v.down1.re < 0.0f && std::signbit(v.down1.im) != std::signbit(prev_down1.im))
        v.sign2 = -v.sign2;
      const float g = v.weight * v.gate;
      dn1 += g * v.lock_gain * v.down1.re;
      sub_power += (g * v.mag) * (g * v.mag);
      if (want_dn2) dn2 += g * v.sign2 * HalfAngle(v.down1, inv).re;  // |down1| = |y|
    }

    // [4] (B) Follow the dry envelope; [5] (C) compressor and tube.
    const float shape = EnvelopeGain(sub_power);
    dn1 *= shape;
    dn2 *= shape;
    dn1 = BassAmp(dn1, shape * std::sqrt(sub_power));

    float sub = level_[0].Next() * dn1 + level_[2].Next() * dn2;
    if (eq_mode_ == 1) sub = voicing_.Process(sub);  // bass voicing
    return FlushDenormal(level_[1].Next() * up + sub);
  }

  // Sub input band weights (Knob 6, Toggle 2), as in octave_terrarium.
  void UpdateWeights() {
    high_pass_.Next();
    gate_amount_.Next();
    if ((++weight_tick_ & 31) != 0) return;
    const float hp = kSubHighPassMaxHz * high_pass_.Value();
    if (std::fabs(hp - weights_hp_) <= 0.05f && low_pass_hz_ == weights_lp_) return;
    weights_hp_ = hp;
    weights_lp_ = low_pass_hz_;
    for (int i = 0; i < sub_count_; ++i)
      sub_[i].weight = SubBandWeight(sub_[i].band->hz, hp, low_pass_hz_);
  }

  // [3] The gate. A band is "clear" if its level is within `rel` of the
  // strongest band up to two places away, and above an absolute floor.
  // Below that, gain (level / threshold)^2. Knob 5: 0 = off, noon:
  // rel 0.2 (-14 dB) and floor 0.002 (a partial ~-48 dBFS), 1: 0.4 / 0.008.
  void UpdateGates() {
    const float k = gate_amount_.Value();
    const float rel = 0.4f * k;
    const float floor = 0.0005f * std::pow(16.0f, k);
    for (int i = 0; i < sub_count_; ++i) {
      float local = 0.0f;
      for (int j = i - 2; j <= i + 2; ++j)
        if (j >= 0 && j < sub_count_) local = std::fmax(local, sub_[j].level);
      sub_[i].local = local;  // the sign lock uses it too
      sub_[i].slow += 0.0247f * (sub_[i].level - sub_[i].slow);  // 20 ms (updated at 2 kHz)
      if (k < 0.01f) {
        sub_[i].gate_target = 1.0f;
        continue;
      }
      const float thr = std::fmax(rel * local, floor);
      const float r = sub_[i].level / thr;
      sub_[i].gate_target = r >= 1.0f ? 1.0f : r * r;
    }
  }

  // [2] Sign lock. Each band takes its stronger neighbour as reference
  // (towards the partial's peak; a band louder than both neighbours is a
  // peak and keeps its own sign). Two passes settle all references in
  // order: left-pointing ones low to high, right-pointing ones high to low.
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
  static void Lock(SubVoice& v, const SubVoice& ref) {
    // Only bands that carry a real share of the partial (within 20 dB of
    // the reference); far skirts are gated anyway, and their phase is
    // near +/-pi, where the comparison is fragile.
    if (v.level < 5e-4f || v.level < kLockRel * v.local) return;
    // Not in a dip: when two partials beat, the band's level dips and its
    // phase swings wildly there. Decide only on solid ground.
    if (v.level < kDip * v.slow || ref.level < kDip * ref.slow) return;
    // Same partial? Their average frequencies must agree within ~3 Hz.
    // (Im(a conj(b)) / |a||b| is the sine of the angle between them.)
    const Complex dt = v.turn * Conj(ref.turn);
    const float tt = std::sqrt(Norm2(v.turn) * Norm2(ref.turn));
    if (tt < 1e-30f || std::fabs(dt.im) > kSameFreq * tt) return;
    // Where should the two sub arrows point? A partial at frequency w
    // reaches band i turned by its filter's phase phi_i(w), so its sub, done
    // right, is turned by phi_i(w) / 2. (The 2-pole filter's phase stays
    // inside -pi..pi, so halving it is unambiguous.) Rotate that expected
    // difference out, and the arrows should agree within ~90 degrees; if
    // they point opposite ways, this band's sign is the wrong one.
    const float inv_t = 1.0f / std::sqrt(Norm2(ref.turn));
    const Complex u = inv_t * ref.turn;  // e^(iw)
    const Complex hv = v.band->Response(u), hr = ref.band->Response(u);
    const Complex expect = HalfAngle(hv, 1.0f) * Conj(HalfAngle(hr, 1.0f));
    const Complex rel = v.down1 * Conj(ref.down1) * Conj(expect);
    const float dot = v.lock * ref.lock * rel.re;
    if (dot < kFlipDot * v.mag * ref.mag) v.lock = -v.lock;
  }

  // [4] Envelope follow (B). The sub swells in and hangs on because the
  // narrow band filters smear the note's envelope in time: each band's
  // magnitude rises and falls like a low-passed copy of the dry note's.
  // So the dry envelope can be estimated from the sub's own band levels by
  // undoing that smear: E = the sub's envelope (from band magnitudes,
  // which have no waveform ripple), E_lag = E averaged over ~20 ms.
  // While the note rises, E > E_lag: boost; while it decays, E < E_lag:
  // cut; when it is steady, 1. gain = (E / E_lag)^k. (Measuring the dry
  // directly was tried first: any fast envelope of the dry carries ripple
  // from the waveform and from beats between chord notes, and the gain's
  // wobble added more roughness than it removed.)
  float EnvelopeGain(float sub_power) {
    Env& e = env_;
    e.sub += kEnvA * (std::sqrt(sub_power) - e.sub);
    e.lag += kLagA * (e.sub - e.lag);
    const float r = (e.sub + 1e-5f) / (e.lag + 1e-5f);
    float g = r * r;  // k = 2
    g = Clamp(g, 0.25f, 2.5f);  // -12 dB .. +8 dB
    e.gain += kGainA * (g - e.gain);
    const float m = mix_[0].Next();
    return 1.0f + m * (e.gain - 1.0f);
  }

  // [5] Compressor + tube (C), on the octave down only. The detector is
  // the band-magnitude envelope (no ripple), times the envelope gain.
  float BassAmp(float s, float level) {
    Comp& c = comp_;
    const float m = mix_[1].Next();
    if (m <= 0.0f) return s;
    // Gain computer: 3:1 above the threshold, then 5 ms attack and 120 ms
    // release on the gain itself.
    const float target = level > kCompThr ? std::pow(kCompThr / level, 1.0f - 1.0f / 3.0f) : 1.0f;
    c.gain += (target < c.gain ? kCompAtk : kCompRel) * (target - c.gain);
    float y = kCompMakeup * c.gain * s;
    // Tube: tanh with a bias, so the two half-waves clip differently and
    // make even harmonics, then the bias's offset removed. Scaled for unit
    // gain at small levels: drive 1/kTubeScale = the knee.
    const float z = (y + kTubeBias) / kTubeScale;
    y = kTubeScale * (FastTanh(z) - FastTanh(kTubeBias / kTubeScale)) / kTubeSlope;
    // The asymmetry leaves a little DC: a 10 Hz high-pass removes it.
    tube_dc_ += kDcA * (y - tube_dc_);
    y -= tube_dc_;
    return s + m * (y - s);
  }

  // Time constants at 8 kHz: a = 1 - exp(-1 / (ms * 8)).
  static constexpr float kLevelA = 0.0606f;    // 2 ms band level
  static constexpr float kTurnA = 0.0606f;     // 2 ms frequency average
  static constexpr float kGateOpen = 0.0606f;  // 2 ms
  static constexpr float kGateClose = 0.0083f; // 15 ms
  static constexpr float kLockFade = 0.0124f;  // 10 ms crossfade
  static constexpr float kLockRel = 0.1f;     // lock bands within 20 dB of their neighbourhood
  static constexpr float kDip = 0.7f;          // ... and not in a dip (below 70% of their 20 ms level)
  static constexpr float kFlipDot = -0.5f;     // flip only past 120 degrees (hysteresis)
  static constexpr float kSameFreq = 0.0024f;  // sin(2 pi * 3 Hz / 8 kHz)
  static constexpr float kLagA = 0.00623f;     // 20 ms
  static constexpr float kEnvA = 0.0606f;      // 2 ms
  static constexpr float kGainA = 0.0308f;     // 4 ms
  static constexpr float kCompThr = 0.06f;     // ~ a typical strummed sub level
  static constexpr float kCompMakeup = 1.4f;   // +3 dB
  static constexpr float kCompAtk = 0.0247f;   // 5 ms
  static constexpr float kCompRel = 0.00104f;  // 120 ms
  static constexpr float kTubeScale = 0.25f;   // where it starts to bend
  static constexpr float kTubeBias = 0.05f;    // asymmetry
  static constexpr float kDcA = 0.0078f;       // 10 Hz
  // The slope of tanh at bias / scale = 0.2, for unit small-signal gain.
  // (The offset subtracted is FastTanh(0.2) itself, not the true tanh: the
  // approximation differs by ~1e-4, which left a small DC step at start.)
  static constexpr float kTubeSlope = 0.96104f;     // 1 - tanh(0.2)^2

  struct Env {
    float sub = 0, lag = 0, gain = 1.0f;
  };
  struct Comp {
    float gain = 1.0f;
  };

  // Audio EQ Cookbook shelves (the Terrarium's octave EQ).
  struct Shelf {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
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

  float sr_ = 48000.0f, fs_ = 8000.0f;
  Resample6 rs_;
  Band main_[kMainBands];
  Band fine_[kMaxFine];
  SubVoice sub_[kMaxSub];
  int fine_count_ = 0, first_main_ = 0, sub_count_ = 0;
  Smoothed level_[3];  // down1, up1, down2
  Smoothed dry_;
  Smoothed high_pass_, gate_amount_;
  Smoothed mix_[2];  // B, C fade
  Shelf high_shelf_, low_shelf_;
  SubVoicing voicing_;
  Env env_;
  Comp comp_;
  float tube_dc_ = 0.0f;
  int eq_mode_ = -1, version_ = 0;
  float low_pass_hz_ = 0.0f, weights_hp_ = -1.0f, weights_lp_ = -1.0f;
  unsigned weight_tick_ = 0, tick_ = 0;
  bool first_controls_ = true;
};

}  // namespace fx::octave_sub

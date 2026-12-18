#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "effects/octave/effect.h"
#include "dev/octave/octave_sub/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;
using fx::octave::Effect;

float Level(const host::Audio& a, float hz, size_t from, size_t to) {
  double re = 0, im = 0, wsum = 0;
  for (size_t i = from; i < to; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - from) / (to - from));
    re += w * a.left[i] * std::cos(2 * M_PI * hz * i / kSr);
    im -= w * a.left[i] * std::sin(2 * M_PI * hz * i / kSr);
    wsum += w;
  }
  return float(2 * std::sqrt(re * re + im * im) / wsum);
}

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

// One voice alone at unity: 1 = down, 2 = up, 3 = down2, 4 = up2 (v16
// panel: knobs 1, 3, 4, 6). No Toggle 1 effect, no aging.
fx::Controls Voice(int voice, Toggle sub_eq = Toggle::Middle) {
  static constexpr int kKnob[5] = {-1, 0, 2, 3, 5};
  fx::Controls c;
  for (float& k : c.knob) k = 0.0f;
  c.knob[kKnob[voice]] = 0.5f;
  c.toggle[0] = Toggle::Middle;
  c.toggle[1] = Toggle::Middle;
  c.toggle[2] = sub_eq;
  return c;
}

// Dry only, at unity, with the given Toggle 1/2 settings and Knob 5.
fx::Controls DryOnly(Toggle t1, Toggle t2, float k5 = 0.5f) {
  fx::Controls c;
  for (float& k : c.knob) k = 0.0f;
  c.knob[1] = 0.5f;
  c.knob[4] = k5;
  c.toggle[0] = t1;
  c.toggle[1] = t2;
  c.toggle[2] = Toggle::Middle;
  return c;
}

float Rms(const std::vector<float>& x, size_t from, size_t to) {
  double e = 0;
  for (size_t i = from; i < to; ++i) e += double(x[i]) * x[i];
  return float(std::sqrt(e / double(to - from)));
}
}  // namespace

// Toggle 2 up is v13C's sound with v15's per-band harmonics in place of
// its tube: still close to octave_sub (T3 down, T1 middle) overall, but
// with no intermodulation. Two notes (G3, D4) make subs at 98 and 147 Hz;
// a tube on their sum adds 147 + 98 = 245 Hz (and 2*98 + 147 = 343 Hz),
// which neither sub note owns. Per-band harmonics only make each note's
// own multiples (196, 294, ...).
TEST(octave_sub_has_no_intermodulation) {
  host::Audio in = host::Silence(1.5f);
  for (size_t i = 0; i < in.frames(); ++i)
    in.left[i] = 0.1f * float(std::sin(2 * M_PI * 196 * i / kSr) + std::sin(2 * M_PI * 294 * i / kSr));
  in.right = in.left;
  fx::octave::Effect organ;
  organ.Init(kSr);
  const auto a = host::RunEffect(organ, in, Voice(1, Toggle::Middle));
  fx::octave_sub::Effect sub;
  sub.Init(kSr);
  fx::Controls c;
  c.knob[0] = c.knob[2] = c.knob[3] = c.knob[5] = 0.0f;
  c.knob[1] = 0.5f;
  c.knob[4] = 0.5f;
  c.toggle[0] = Toggle::Middle;
  c.toggle[2] = Toggle::Down;
  const auto b = host::RunEffect(sub, in, c);
  const size_t from = 24000, to = 72000;
  const float fa = Level(a, 98, from, to), fb = Level(b, 98, from, to);
  // Same harmonic character (the 2nd harmonic, 196 Hz, is a 4th above a
  // note the guitar played, so it is clearly audible): within 6 dB.
  const float h2a = Level(a, 196, from, to) / fa, h2b = Level(b, 196, from, to) / fb;
  CHECK(h2a > 0.25f * h2b);  // (different sub EQs: within 12 dB)
  // Intermodulation: v13C's tube is at about -28 dB; v15 must be < -50.
  const float ima = Level(a, 245, from, to) / fa, imb = Level(b, 245, from, to) / fb;
  CHECK(imb > 0.02f);
  CHECK_MSG(ima < 0.003f, "245 Hz at " + std::to_string(20 * std::log10(ima)) + " dB");
}

// The organ EQs take out the 80-130 Hz weight that v13's voicing added,
// relative to 250-320 Hz (where the organ notes have more).
TEST(octave_eq_lightens_the_low_mids) {
  // v13C's sub EQ (v12 voicing + half Terrarium shelves), for reference.
  static constexpr fx::EqStage kV13[] = {
      {fx::Biquad::kHighPass, 45.0f, 0.0f, 0.7071f}, {fx::Biquad::kPeak, 58.0f, -4.0f, 1.0f},
      {fx::Biquad::kPeak, 110.0f, 2.0f, 1.0f},       {fx::Biquad::kPeak, 500.0f, 6.0f, 0.8f},
      {fx::Biquad::kHighShelf, 140.0f, -5.5f, 0.7071f}, {fx::Biquad::kLowShelf, 160.0f, 2.5f, 0.7071f},
  };
  fx::EqChain v13;
  v13.Set(kV13, 6, 8000.0f);
  const float ref = float(v13.MagDb(110.0) - v13.MagDb(300.0));
  for (Toggle m : {Toggle::Middle, Toggle::Down}) {
    Effect fx;
    fx.Init(kSr);
    fx.SetControls(Voice(1, m));
    const float tilt = float(fx.SubEqDb(110.0) - fx.SubEqDb(300.0));
    CHECK_MSG(tilt < ref - 3.0f, std::to_string(tilt) + " vs v13C " + std::to_string(ref));
  }
}

// Toggle 3 up, "transposed guitar": the sub loses boom below 100 Hz and
// gains body around 400 Hz, like a baritone guitar rather than a bass.
TEST(octave_transposed_eq_shapes_the_sub) {
  Effect fx;
  fx.Init(kSr);
  fx.SetControls(Voice(1, Toggle::Up));
  CHECK(fx.SubEqDb(400.0) - fx.SubEqDb(60.0) > 8.0);
  CHECK(fx.SubEqDb(400.0) > 2.0);
}

// The organ pre filter: input above ~1.1 kHz makes little sub (by band
// weight; at the output the compressor and the post EQ make up some of it).
TEST(octave_pre_low_pass) {
  CHECK(Effect::PreWeight(400.0f, 0.0f, 2) > 0.95f);
  CHECK(Effect::PreWeight(1600.0f, 0.0f, 2) < 0.25f);
  CHECK(Effect::PreWeight(1600.0f, 0.0f, 1) > 0.99f);
}

// Each new voice lands on the right pitch, across the range it covers
// (two up: input to 600 Hz; two down: above the fixed 125 Hz sub
// high-pass, which by design thins the lowest notes' subs).
TEST(octave_two_octaves_up_and_down) {
  for (float hz : {110.0f, 165.0f, 220.0f, 440.0f}) {
    const auto in = host::Sine(hz, 0.2f, 1.5f);
    Effect fx;
    fx.Init(kSr);
    const auto up2 = host::RunEffect(fx, in, Voice(4));
    const float u = Level(up2, 4 * hz, 24000, 72000), stray = Level(up2, 2 * hz, 24000, 72000);
    const std::string tag = " at " + std::to_string(int(hz)) + " Hz";
    CHECK_MSG(u > 0.04f, "two up " + std::to_string(u) + tag);
    CHECK_MSG(stray < 0.1f * u, "two up stray octave " + std::to_string(stray) + tag);
    if (hz < 150.0f || hz > 300.0f) continue;
    fx.Init(kSr);
    const auto dn2 = host::RunEffect(fx, in, Voice(3));
    const float d = Level(dn2, hz / 4, 24000, 72000);
    CHECK_MSG(d > 0.04f, "two down " + std::to_string(d) + tag);
  }
}

// Two octaves up stays polyphonic: an A power chord gives both notes.
TEST(octave_two_up_is_polyphonic) {
  Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Chord({110.0f, 164.81f}, 0.12f, 2.0f), Voice(4));
  const float a = Level(out, 440.0f, 48000, 96000), e = Level(out, 659.26f, 48000, 96000);
  CHECK_MSG(a > 0.02f && e > 0.02f, std::to_string(a) + " " + std::to_string(e));
}

// Nothing aliases: a note above the two-up range (600 Hz, fixed since v16)
// makes nothing below 4 kHz in that voice, and a note inside it does.
TEST(octave_two_up_range) {
  Effect fx;
  fx.Init(kSr);
  auto out = host::RunEffect(fx, host::Sine(1300.0f, 0.3f, 1.0f), Voice(4));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.01f, "peak " + std::to_string(peak));
  fx.Init(kSr);
  out = host::RunEffect(fx, host::Sine(330.0f, 0.2f, 1.5f), Voice(4));
  CHECK(Level(out, 1320.0f, 24000, 72000) > 0.02f);
}

// Toggle 1 up: the Leslie. A steady tone comes out with a moving level
// (tremolo) that differs between left and right; Toggle 1 middle leaves
// it steady and identical.
TEST(octave_leslie_moves_the_sound) {
  const auto in = host::Sine(1000.0f, 0.3f, 2.0f);
  auto spread = [&](Toggle t1, float* lr_diff) {
    Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, in, DryOnly(t1, Toggle::Middle, 1.0f));
    float lo = 1e9f, hi = 0.0f;
    double d = 0, e = 0;
    for (size_t at = 48000; at + 480 <= 96000; at += 480) {
      const float r = Rms(out.left, at, at + 480);
      lo = std::fmin(lo, r);
      hi = std::fmax(hi, r);
    }
    for (size_t i = 48000; i < 96000; ++i) {
      d += (out.left[i] - out.right[i]) * (out.left[i] - out.right[i]);
      e += out.left[i] * out.left[i];
    }
    *lr_diff = float(d / e);
    return 20 * std::log10(hi / lo);
  };
  float diff_off, diff_on;
  const float swing_off = spread(Toggle::Middle, &diff_off);
  const float swing_on = spread(Toggle::Up, &diff_on);
  CHECK_MSG(swing_off < 0.5f, "level swing without Leslie " + std::to_string(swing_off) + " dB");
  CHECK_MSG(swing_on > 3.0f, "level swing with Leslie " + std::to_string(swing_on) + " dB");
  CHECK(diff_off < 1e-6f);
  CHECK(diff_on > 0.1f);
}

// Knob 5 at 0: the Leslie stands still (crossover only, which adds back
// up flat), so a steady tone stays steady.
TEST(octave_leslie_intensity_zero_is_still) {
  Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(1000.0f, 0.3f, 1.5f), DryOnly(Toggle::Up, Toggle::Middle, 0.0f));
  float lo = 1e9f, hi = 0.0f;
  for (size_t at = 24000; at + 480 <= 72000; at += 480) {
    lo = std::fmin(lo, Rms(out.left, at, at + 480));
    hi = std::fmax(hi, Rms(out.left, at, at + 480));
  }
  CHECK_MSG(20 * std::log10(hi / lo) < 0.5f, "swing " + std::to_string(20 * std::log10(hi / lo)));
}

// Toggle 1 down: the doubler. Left and right become different (two
// different copies), at about the same loudness as without it.
TEST(octave_doubler_widens_at_same_level) {
  const auto in = Chord({196.0f, 247.0f, 294.0f}, 0.1f, 2.0f);
  Effect a, b;
  a.Init(kSr);
  b.Init(kSr);
  const auto off = host::RunEffect(a, in, DryOnly(Toggle::Middle, Toggle::Middle, 1.0f));
  const auto on = host::RunEffect(b, in, DryOnly(Toggle::Down, Toggle::Middle, 1.0f));
  const float db = 20 * std::log10(Rms(on.left, 48000, 96000) / Rms(off.left, 48000, 96000));
  CHECK_MSG(std::fabs(db) < 2.0f, "level change " + std::to_string(db) + " dB");
  double d = 0, e = 0;
  for (size_t i = 48000; i < 96000; ++i) {
    d += (on.left[i] - on.right[i]) * (on.left[i] - on.right[i]);
    e += on.left[i] * on.left[i];
  }
  CHECK(d > 0.2 * e);
}

// Toggle 2 up: vintage EQ, a band-pass. 50 Hz and 8 kHz come out at least
// 12 dB below 1 kHz.
TEST(octave_vintage_eq_is_band_pass) {
  float lv[3];
  const float hz[3] = {50.0f, 1000.0f, 8000.0f};
  for (int i = 0; i < 3; ++i) {
    Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, host::Sine(hz[i], 0.2f, 1.0f), DryOnly(Toggle::Middle, Toggle::Up));
    lv[i] = Level(out, hz[i], 24000, 48000);
  }
  CHECK_MSG(lv[0] < 0.25f * lv[1], "50 Hz " + std::to_string(20 * std::log10(lv[0] / lv[1])) + " dB");
  CHECK_MSG(lv[2] < 0.25f * lv[1], "8 kHz " + std::to_string(20 * std::log10(lv[2] / lv[1])) + " dB");
}

// Toggle 2 down: mild hiss, about -60 dBFS RMS even with no input; the
// middle position adds none.
TEST(octave_hiss_is_mild) {
  Effect a, b;
  a.Init(kSr);
  b.Init(kSr);
  const auto hiss = host::RunEffect(a, host::Silence(1.0f), DryOnly(Toggle::Middle, Toggle::Down));
  const auto none = host::RunEffect(b, host::Silence(1.0f), DryOnly(Toggle::Middle, Toggle::Middle));
  const float db = 20 * std::log10(Rms(hiss.left, 12000, 48000));
  CHECK_MSG(db > -64.0f && db < -56.0f, "hiss at " + std::to_string(db) + " dBFS");
  CHECK(Rms(none.left, 0, 48000) == 0.0f);
}

// FastRsqrt (core/fx/dsp.h), used for every band's 1/|y| and half angle:
// within 1e-5 of 1/sqrt(x) across the range the bands use.
TEST(octave_fast_rsqrt_is_accurate) {
  float worst = 0.0f;
  for (float x = 1e-24f; x < 1e6f; x *= 1.37f) {
    const float exact = 1.0f / std::sqrt(x);
    worst = std::fmax(worst, std::fabs(fx::FastRsqrt(x) / exact - 1.0f));
  }
  CHECK_MSG(worst < 1e-5f, "relative error " + std::to_string(worst));
}

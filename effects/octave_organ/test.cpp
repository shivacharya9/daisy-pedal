#include <cmath>
#include <string>

#include "check.h"
#include "effects/octave_organ/effect.h"
#include "effects/octave_sub/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;
using fx::octave_organ::Effect;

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

// One voice alone at unity: 1 = down, 2 = up, 3 = down2, 4 = up2.
fx::Controls Voice(int knob, Toggle sub_eq = Toggle::Middle, Toggle up2_range = Toggle::Up) {
  fx::Controls c;
  for (float& k : c.knob) k = 0.0f;
  c.knob[knob] = 0.5f;
  c.toggle[0] = Toggle::Down;  // flat up EQ
  c.toggle[1] = sub_eq;
  c.toggle[2] = up2_range;
  return c;
}
}  // namespace

// Toggle 2 up is v13C's sound with v15's per-band harmonics in place of
// its tube: still close to octave_sub (T3 down, T1 middle) overall, but
// with no intermodulation. Two notes (G3, D4) make subs at 98 and 147 Hz;
// a tube on their sum adds 147 + 98 = 245 Hz (and 2*98 + 147 = 343 Hz),
// which neither sub note owns. Per-band harmonics only make each note's
// own multiples (196, 294, ...).
TEST(octave_organ_sub_has_no_intermodulation) {
  host::Audio in = host::Silence(1.5f);
  for (size_t i = 0; i < in.frames(); ++i)
    in.left[i] = 0.1f * float(std::sin(2 * M_PI * 196 * i / kSr) + std::sin(2 * M_PI * 294 * i / kSr));
  in.right = in.left;
  fx::octave_organ::Effect organ;
  organ.Init(kSr);
  const auto a = host::RunEffect(organ, in, Voice(1, Toggle::Up));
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
  CHECK(std::fabs(20 * std::log10(fa / fb)) < 1.0f);  // same sub level
  // Same harmonic character (the 2nd harmonic, 196 Hz, is a 4th above a
  // note the guitar played, so it is clearly audible): within 6 dB.
  const float h2a = Level(a, 196, from, to) / fa, h2b = Level(b, 196, from, to) / fb;
  CHECK(h2a > 0.5f * h2b);
  // Intermodulation: v13C's tube is at about -28 dB; v15 must be < -50.
  const float ima = Level(a, 245, from, to) / fa, imb = Level(b, 245, from, to) / fb;
  CHECK(imb > 0.02f);
  CHECK_MSG(ima < 0.003f, "245 Hz at " + std::to_string(20 * std::log10(ima)) + " dB");
}

// The organ EQs take out the 80-130 Hz weight that v13's voicing added,
// relative to 250-320 Hz (where the organ notes have more).
TEST(octave_organ_eq_lightens_the_low_mids) {
  float tilt[3];
  for (int m = 0; m < 3; ++m) {
    Effect fx;
    fx.Init(kSr);
    fx.SetControls(Voice(1, Toggle(m)));
    tilt[m] = float(fx.SubEqDb(110.0) - fx.SubEqDb(300.0));
  }
  CHECK_MSG(tilt[1] < tilt[0] - 3.0f, std::to_string(tilt[1]) + " vs v13C " + std::to_string(tilt[0]));
  CHECK_MSG(tilt[2] < tilt[0] - 3.0f, std::to_string(tilt[2]) + " vs v13C " + std::to_string(tilt[0]));
}

// The organ pre filter: input above ~1.1 kHz makes little sub (by band
// weight; at the output the compressor and the post EQ make up some of it).
TEST(octave_organ_pre_low_pass) {
  CHECK(Effect::PreWeight(400.0f, 0.0f, 2) > 0.95f);
  CHECK(Effect::PreWeight(1600.0f, 0.0f, 2) < 0.25f);
  CHECK(Effect::PreWeight(1600.0f, 0.0f, 1) > 0.99f);
}

// Each new voice lands on the right pitch, across the range it covers.
TEST(octave_organ_two_octaves_up_and_down) {
  for (float hz : {110.0f, 220.0f, 440.0f, 700.0f}) {
    const auto in = host::Sine(hz, 0.2f, 1.5f);
    Effect fx;
    fx.Init(kSr);
    const auto up2 = host::RunEffect(fx, in, Voice(4));
    const float u = Level(up2, 4 * hz, 24000, 72000), stray = Level(up2, 2 * hz, 24000, 72000);
    const std::string tag = " at " + std::to_string(int(hz)) + " Hz";
    CHECK_MSG(u > 0.04f, "two up " + std::to_string(u) + tag);
    CHECK_MSG(stray < 0.1f * u, "two up stray octave " + std::to_string(stray) + tag);
    if (hz > 300.0f) continue;  // down2 of the low notes is what matters
    fx.Init(kSr);
    const auto dn2 = host::RunEffect(fx, in, Voice(3));
    const float d = Level(dn2, hz / 4, 24000, 72000);
    CHECK_MSG(d > 0.04f, "two down " + std::to_string(d) + tag);
  }
}

// Two octaves up stays polyphonic: an A power chord gives both notes.
TEST(octave_organ_two_up_is_polyphonic) {
  Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Chord({110.0f, 164.81f}, 0.12f, 2.0f), Voice(4));
  const float a = Level(out, 440.0f, 48000, 96000), e = Level(out, 659.26f, 48000, 96000);
  CHECK_MSG(a > 0.02f && e > 0.02f, std::to_string(a) + " " + std::to_string(e));
}

// Nothing aliases: a note above the two-up range makes nothing below 4 kHz
// in that voice. And Toggle 3 down (to 400 Hz) leaves out a 600 Hz note.
TEST(octave_organ_two_up_range) {
  Effect fx;
  fx.Init(kSr);
  auto out = host::RunEffect(fx, host::Sine(1300.0f, 0.3f, 1.0f), Voice(4));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.01f, "peak " + std::to_string(peak));
  float lv[2];
  for (int r = 0; r < 2; ++r) {
    fx.Init(kSr);
    out = host::RunEffect(fx, host::Sine(600.0f, 0.2f, 1.5f), Voice(4, Toggle::Middle, r ? Toggle::Down : Toggle::Up));
    lv[r] = Level(out, 2400.0f, 24000, 72000);
  }
  CHECK_MSG(lv[1] < 0.1f * lv[0], std::to_string(lv[1]) + " vs " + std::to_string(lv[0]));
}

// FastRsqrt (core/fx/dsp.h), used for every band's 1/|y| and half angle:
// within 1e-5 of 1/sqrt(x) across the range the bands use.
TEST(octave_organ_fast_rsqrt_is_accurate) {
  float worst = 0.0f;
  for (float x = 1e-24f; x < 1e6f; x *= 1.37f) {
    const float exact = 1.0f / std::sqrt(x);
    worst = std::fmax(worst, std::fabs(fx::FastRsqrt(x) / exact - 1.0f));
  }
  CHECK_MSG(worst < 1e-5f, "relative error " + std::to_string(worst));
}

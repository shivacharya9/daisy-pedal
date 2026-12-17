#include <cmath>

#include "check.h"
#include "dev/octave/octave_fb/effect.h"
#include "dev/octave/octave_terrarium/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
constexpr fx::Toggle kFlat = fx::Toggle::Down, kTerrariumEq = fx::Toggle::Up;

// Amplitude of the `hz` component of a.left over [from, to) (Hann-windowed
// single DFT bin: a pure sine of amplitude A reads as ~A).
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

// Knob 0.5 is unity on every level, as on the Terrarium.
fx::Controls Wet(float down, float up, float down2, fx::Toggle eq = kFlat) {
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = down2;
  c.knob[5] = 0.0f;  // sub high-pass off
  c.toggle[0] = eq;
  return c;
}
}  // namespace

// A sine comes out an octave down and up across the guitar range. The
// Terrarium's raw band sum is not level-corrected, so allow a wide range.
TEST(octave_terrarium_shifts_sines_down_and_up) {
  for (float hz : {82.41f, 110.0f, 220.0f, 440.0f, 800.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    fx::octave_terrarium::Effect fx;
    fx.Init(kSr);
    const auto down = host::RunEffect(fx, in, Wet(0.5f, 0.0f, 0.0f));
    fx.Init(kSr);
    const auto up = host::RunEffect(fx, in, Wet(0.0f, 0.5f, 0.0f));
    const std::string tag = " at " + std::to_string(int(hz)) + " Hz";
    const float d = Level(down, hz / 2, 24000, 72000), u = Level(up, hz * 2, 24000, 72000);
    CHECK_MSG(d > 0.15f && d < 0.45f, "sub level " + std::to_string(d) + tag);
    CHECK_MSG(u > 0.15f && u < 0.45f, "up level " + std::to_string(u) + tag);
  }
}

// Knob 4: two octaves down.
TEST(octave_terrarium_two_octaves_down) {
  fx::octave_terrarium::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(440.0f, 0.4f, 1.5f), Wet(0.0f, 0.0f, 0.5f));
  CHECK(Level(out, 110.0f, 24000, 72000) > 0.15f);
  CHECK(Level(out, 220.0f, 24000, 72000) < 0.01f);
}

// Nothing above ~2 kHz is octaved (the 8 kHz processing rate and its
// 1.8 kHz input filter).
TEST(octave_terrarium_ignores_content_above_2khz) {
  fx::octave_terrarium::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(2200.0f, 0.4f, 1.0f), Wet(0.5f, 0.5f, 0.5f));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.01f, "peak " + std::to_string(peak));
}

// The narrow low bands keep a low E power chord polyphonic.
TEST(octave_terrarium_power_chord_is_polyphonic) {
  fx::octave_terrarium::Effect fx;
  fx.Init(kSr);
  const auto out =
      host::RunEffect(fx, Chord({82.41f, 123.47f, 164.81f}, 0.15f, 2.0f), Wet(0.5f, 0.0f, 0.0f));
  const float e1 = Level(out, 41.2f, 48000, 96000), b1 = Level(out, 61.74f, 48000, 96000);
  CHECK_MSG(e1 > 0.04f && b1 > 0.04f, "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
}

// E2 + B2 in the octave up: far less of the stray sum tone (205.9 Hz) than
// our v2, whose low bands are much wider.
TEST(octave_terrarium_less_intermodulation_than_v2) {
  const auto in = Chord({82.41f, 123.47f}, 0.2f, 2.0f);
  fx::octave_fb::Effect v2;
  v2.Init(kSr);
  fx::Controls c2;
  c2.knob[0] = c2.knob[1] = 0.0f;
  c2.knob[2] = 1.0f;
  const float v2_sum = Level(host::RunEffect(v2, in, c2), 205.88f, 48000, 96000);
  fx::octave_terrarium::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, Wet(0.0f, 0.5f, 0.0f));
  const float sum = Level(out, 205.88f, 48000, 96000);
  const float wanted = std::fmin(Level(out, 164.82f, 48000, 96000), Level(out, 246.94f, 48000, 96000));
  CHECK_MSG(sum < 0.5f * v2_sum, std::to_string(sum) + " vs v2 " + std::to_string(v2_sum));
  CHECK_MSG(sum < 0.25f * wanted, std::to_string(sum) + " vs octaves " + std::to_string(wanted));
}

// Toggle 1: the Terrarium EQ makes the octave up darker than flat.
TEST(octave_terrarium_eq_darkens_the_octaves) {
  float level[2];
  for (int flat = 0; flat < 2; ++flat) {
    fx::octave_terrarium::Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, host::Sine(600.0f, 0.4f, 1.5f),
                                     Wet(0.0f, 0.5f, 0.0f, flat ? kFlat : kTerrariumEq));
    level[flat] = Level(out, 1200.0f, 24000, 72000);
  }
  CHECK_MSG(level[0] < 0.4f * level[1], std::to_string(level[0]) + " vs " + std::to_string(level[1]));
}

// Knob 1 at noon is unity: dry only passes the input unchanged.
TEST(octave_terrarium_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_terrarium::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Wet(0.0f, 0.0f, 0.0f);
  c.knob[0] = 0.5f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

// Toggle 3 [F]: the phase-corrected octave up reaches half level on an A4
// at least twice as fast as the original (on a pure A4 sine: over 32 ms -> 16 ms).
TEST(octave_terrarium_fast_up_speaks_sooner) {
  float ms[2];
  for (int fast = 0; fast < 2; ++fast) {
    host::Audio in = host::Silence(1.0f);
    const size_t onset = 24000;
    for (size_t i = onset; i < in.frames(); ++i)
      in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 440.0 * (i - onset) / kSr);
    fx::octave_terrarium::Effect fx;
    fx.Init(kSr);
    fx::Controls c = Wet(0.0f, 0.5f, 0.0f);
    c.toggle[2] = fast ? fx::Toggle::Middle : fx::Toggle::Up;
    const auto out = host::RunEffect(fx, in, c);
    const float final_level = Level(out, 880.0f, onset + 9600, onset + 19200);
    size_t i = onset;
    while (i + 96 < out.frames()) {
      float p = 0;
      for (size_t j = i; j < i + 96; ++j) p = std::fmax(p, std::fabs(out.left[j]));
      if (p > 0.5f * final_level) break;
      i += 48;
    }
    ms[fast] = (i - onset) / 48.0f;
  }
  CHECK_MSG(ms[1] < 0.5f * ms[0], std::to_string(ms[1]) + " vs " + std::to_string(ms[0]) + " ms");
  CHECK_MSG(ms[1] < 20.0f, std::to_string(ms[1]) + " ms");
}

// Knob 6 (sub high-pass) and Toggle 2 (sub low-pass): which input notes
// make a sub. Full high-pass (250 Hz) drops low E's sub and keeps E4's;
// the 600 Hz low-pass drops a 1.2 kHz note's sub and keeps A3's.
TEST(octave_terrarium_sub_band_pass) {
  struct Case { float hz, k6; fx::Toggle t2; bool kept; };
  for (const Case& k : {Case{82.41f, 1.0f, fx::Toggle::Up, false},
                        Case{329.6f, 1.0f, fx::Toggle::Up, true},
                        Case{1200.0f, 0.0f, fx::Toggle::Down, false},
                        Case{220.0f, 0.0f, fx::Toggle::Down, true}}) {
    const auto in = host::Sine(k.hz, 0.4f, 1.5f);
    float lv[2];
    for (int on = 0; on < 2; ++on) {
      fx::octave_terrarium::Effect fx;
      fx.Init(kSr);
      fx::Controls c = Wet(0.5f, 0.0f, 0.0f);
      if (on) c.knob[5] = k.k6, c.toggle[1] = k.t2;
      lv[on] = Level(host::RunEffect(fx, in, c), k.hz / 2, 24000, 72000);
    }
    const std::string tag = std::to_string(int(k.hz)) + " Hz: " + std::to_string(lv[1]) +
                            " vs " + std::to_string(lv[0]);
    if (k.kept)
      CHECK_MSG(lv[1] > 0.75f * lv[0], tag);
    else
      CHECK_MSG(lv[1] < 0.2f * lv[0], tag);
  }
}

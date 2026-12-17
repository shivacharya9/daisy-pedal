#include <cmath>

#include "check.h"
#include "dev/octave/octave_hybrid/effect.h"
#include "runner.h"
#include "signals.h"

// Tests for octave_hybrid (v10): v9b octave down + Terrarium octave up.
namespace {
constexpr float kSr = 48000.0f;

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

float Rms(const host::Audio& a, size_t from) {
  double s = 0;
  for (size_t i = from; i < a.frames(); ++i) s += a.left[i] * a.left[i];
  return float(std::sqrt(s / double(a.frames() - from)));
}

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

// Octaves only, fastest setting, K5 off.
fx::Controls Wet(float down, float up, float down2, float k5 = 0.0f) {
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = down2;
  c.knob[4] = k5;
  c.knob[5] = 0.0f;                // sub high-pass off
  c.toggle[0] = fx::Toggle::Up;    // 8 ms sub latency
  c.toggle[1] = fx::Toggle::Up;    // all harmonics
  c.toggle[2] = fx::Toggle::Up;    // Terrarium octave up
  return c;
}

using Fx = fx::octave_hybrid::Effect;
// A fresh effect with a flat octave EQ, so levels are easy to check.
void Fresh(Fx& fx) {
  fx.Init(kSr);
  fx.SetFixedEq(2);
}
}  // namespace


// A sine comes out an octave down and up, near unity, across the range,
// with each octave-up engine (Toggle 3).
TEST(octave_hybrid_shifts_sines_down_and_up) {
  for (auto t3 : {fx::Toggle::Up, fx::Toggle::Middle, fx::Toggle::Down})
    for (float hz : {82.41f, 110.0f, 220.0f, 440.0f, 800.0f}) {
      const auto in = host::Sine(hz, 0.4f, 1.5f);
      Fx fx;
      Fresh(fx);
      fx::Controls c = Wet(0.5f, 0.0f, 0.0f);
      c.toggle[2] = t3;
      const auto down = host::RunEffect(fx, in, c);
      Fresh(fx);
      c = Wet(0.0f, 0.5f, 0.0f);
      c.toggle[2] = t3;
      const auto up = host::RunEffect(fx, in, c);
      const std::string tag = " at " + std::to_string(int(hz)) + " Hz, T3 " + std::to_string(int(t3));
      const float d = Level(down, hz / 2, 24000, 72000), u = Level(up, hz * 2, 24000, 72000);
      CHECK_MSG(d > 0.25f && d < 0.55f, "sub level " + std::to_string(d) + tag);
      CHECK_MSG(u > 0.15f && u < 0.55f, "up level " + std::to_string(u) + tag);
    }
}

TEST(octave_hybrid_two_octaves_down) {
  Fx fx;
  Fresh(fx);
  const auto out = host::RunEffect(fx, host::Sine(440.0f, 0.4f, 1.5f), Wet(0.0f, 0.0f, 0.5f));
  CHECK(Level(out, 110.0f, 24000, 72000) > 0.25f);
  CHECK(Level(out, 220.0f, 24000, 72000) < 0.01f);
}

TEST(octave_hybrid_ignores_content_above_2khz) {
  Fx fx;
  Fresh(fx);
  const auto out = host::RunEffect(fx, host::Sine(2200.0f, 0.4f, 1.0f), Wet(0.5f, 0.5f, 0.5f));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.03f, "peak " + std::to_string(peak));
}

TEST(octave_hybrid_power_chord_is_polyphonic) {
  const auto in = Chord({82.41f, 123.47f}, 0.2f, 2.0f);
  Fx fx;
  Fresh(fx);
  const auto sub = host::RunEffect(fx, in, Wet(0.5f, 0.0f, 0.0f));
  const float e1 = Level(sub, 41.2f, 48000, 96000), b1 = Level(sub, 61.74f, 48000, 96000);
  CHECK_MSG(e1 > 0.08f && b1 > 0.08f, "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  Fresh(fx);
  const auto up = host::RunEffect(fx, in, Wet(0.0f, 0.5f, 0.0f));
  const float e3 = Level(up, 164.82f, 48000, 96000), b3 = Level(up, 246.94f, 48000, 96000);
  CHECK_MSG(e3 > 0.08f && b3 > 0.08f, "E3 " + std::to_string(e3) + " B3 " + std::to_string(b3));
}

// Time for a voice to reach half its final level after a note starts.
static float HalfLevelMs(float hz, bool up, fx::Toggle t3) {
  host::Audio in = host::Silence(1.0f);
  const size_t onset = 24000;
  for (size_t i = onset; i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * hz * (i - onset) / kSr);
  Fx fx;
  Fresh(fx);
  fx::Controls c = Wet(up ? 0.0f : 0.5f, up ? 0.5f : 0.0f, 0.0f);
  c.toggle[2] = t3;
  const auto out = host::RunEffect(fx, in, c);
  const float target = up ? 2 * hz : hz / 2;
  const float final_level = Level(out, target, onset + 9600, onset + 19200);
  const size_t win = size_t(kSr / target);
  size_t i = onset;
  while (i + win < out.frames()) {
    float p = 0;
    for (size_t j = i; j < i + win; ++j) p = std::fmax(p, std::fabs(out.left[j]));
    if (p > 0.5f * final_level) break;
    i += 48;
  }
  return float(i - onset) / 48.0f;
}

// The sub (8 ms setting) is fast on low notes; the fast Terrarium up
// (Toggle 3 middle) reaches half level within 30 ms even on low E.
TEST(octave_hybrid_onset_times) {
  for (float hz : {82.41f, 440.0f}) {
    const float sub = HalfLevelMs(hz, false, fx::Toggle::Up);
    CHECK_MSG(sub < 15.0f, std::to_string(int(hz)) + " Hz sub " + std::to_string(sub) + " ms");
    const float up = HalfLevelMs(hz, true, fx::Toggle::Middle);
    CHECK_MSG(up < 30.0f, std::to_string(int(hz)) + " Hz fast up " + std::to_string(up) + " ms");
  }
}

// Toggle 2 down: the octave down of an upper harmonic is dropped, the
// fundamental's is kept. Input: E2 with its 2nd and 3rd harmonics.
TEST(octave_hybrid_fundamentals_only_sub) {
  const auto in = Chord({82.41f, 164.82f, 247.23f}, 0.15f, 2.0f);
  float f0[2], h2[2], h3[2];
  for (int only = 0; only < 2; ++only) {
    Fx fx;
    Fresh(fx);
    fx::Controls c = Wet(0.5f, 0.0f, 0.0f);
    c.toggle[1] = only ? fx::Toggle::Down : fx::Toggle::Up;
    const auto out = host::RunEffect(fx, in, c);
    f0[only] = Level(out, 41.2f, 48000, 96000);
    h2[only] = Level(out, 82.41f, 48000, 96000);
    h3[only] = Level(out, 123.6f, 48000, 96000);
  }
  CHECK_MSG(f0[1] > 0.7f * f0[0], "fundamental's sub " + std::to_string(f0[1]));
  CHECK_MSG(h2[1] < 0.15f * h2[0] && h3[1] < 0.15f * h3[0],  // at least -16 dB
            "harmonics' subs " + std::to_string(h2[1]) + " (was " + std::to_string(h2[0]) + "), " +
                std::to_string(h3[1]) + " (was " + std::to_string(h3[0]) + ")");
}

// Knob 6 full (200 Hz): the sub high-pass removes low E's sub, keeps E4's.
TEST(octave_hybrid_sub_high_pass) {
  for (float hz : {82.41f, 329.6f}) {
    float lv[2];
    for (int on = 0; on < 2; ++on) {
      Fx fx;
      Fresh(fx);
      fx::Controls c = Wet(0.5f, 0.0f, 0.0f);
      c.knob[5] = on ? 1.0f : 0.0f;
      lv[on] = Level(host::RunEffect(fx, host::Sine(hz, 0.4f, 1.5f), c), hz / 2, 24000, 72000);
    }
    if (hz < 100.0f)
      CHECK_MSG(lv[1] < 0.3f * lv[0], "low E sub " + std::to_string(lv[1]));
    else
      CHECK_MSG(lv[1] > 0.8f * lv[0], "E4 sub " + std::to_string(lv[1]));
  }
}

// Knob 5 (tonal filter): noise is octaved down much less at full strength.
TEST(octave_hybrid_tonal_filter_rejects_noise) {
  const auto in = host::Noise(0.3f, 1.5f);
  float rms[2];
  for (int full = 0; full < 2; ++full) {
    Fx fx;
    Fresh(fx);
    rms[full] = Rms(host::RunEffect(fx, in, Wet(0.5f, 0.0f, 0.0f, full ? 1.0f : 0.0f)), 24000);
  }
  CHECK_MSG(rms[1] < 0.5f * rms[0], std::to_string(rms[1]) + " vs " + std::to_string(rms[0]));
}

TEST(octave_hybrid_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  Fx fx;
  Fresh(fx);
  fx::Controls c = Wet(0.0f, 0.0f, 0.0f);
  c.knob[0] = 0.5f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

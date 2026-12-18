#include <cmath>

#include "check.h"
#include "dev/octave/octave_pghi/effect.h"
#include "runner.h"
#include "signals.h"

// Tests for octave_pghi (v8a). Shared shape with the other v8/v9 octaves.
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

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

// Octaves only, flat EQ, fastest setting. K5 (where used) off.
fx::Controls Wet(float down, float up, float down2, float k5 = 0.0f) {
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = down2;
  c.knob[4] = k5;
  c.toggle[0] = fx::Toggle::Up;
  c.toggle[2] = fx::Toggle::Down;
  return c;
}
}  // namespace

// A sine comes out an octave down and up, near unity, across the range.
TEST(octave_pghi_shifts_sines_down_and_up) {
  for (auto t1 : {fx::Toggle::Up, fx::Toggle::Middle, fx::Toggle::Down})
    for (float hz : {82.41f, 110.0f, 220.0f, 440.0f, 800.0f}) {
      const auto in = host::Sine(hz, 0.4f, 1.5f);
      fx::octave_pghi::Effect fx;
      fx::Controls c = Wet(0.5f, 0.0f, 0.0f);
      c.toggle[0] = t1;
      fx.Init(kSr);
      const auto down = host::RunEffect(fx, in, c);
      c = Wet(0.0f, 0.5f, 0.0f);
      c.toggle[0] = t1;
      fx.Init(kSr);
      const auto up = host::RunEffect(fx, in, c);
      const std::string tag = " at " + std::to_string(int(hz)) + " Hz";
      const float d = Level(down, hz / 2, 24000, 72000), u = Level(up, hz * 2, 24000, 72000);
      CHECK_MSG(d > 0.25f && d < 0.55f, "sub level " + std::to_string(d) + tag);
      CHECK_MSG(u > 0.25f && u < 0.55f, "up level " + std::to_string(u) + tag);
    }
}

TEST(octave_pghi_two_octaves_down) {
  fx::octave_pghi::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(440.0f, 0.4f, 1.5f), Wet(0.0f, 0.0f, 0.5f));
  CHECK(Level(out, 110.0f, 24000, 72000) > 0.25f);
  CHECK(Level(out, 220.0f, 24000, 72000) < 0.01f);
}

// Nothing well above ~1.8 kHz is octaved (a faint wash is allowed; see
// the octave_lpv README).
TEST(octave_pghi_ignores_content_above_2khz) {
  fx::octave_pghi::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(2200.0f, 0.4f, 1.0f), Wet(0.5f, 0.5f, 0.5f));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.03f, "peak " + std::to_string(peak));
}

// A low E power chord stays polyphonic in both octaves. The octave up is
// weaker here than in the other versions (see the README: the doubled
// frequency error from a neighbour's leakage), so the bar is lower.
TEST(octave_pghi_power_chord_is_polyphonic) {
  const auto in = Chord({82.41f, 123.47f}, 0.2f, 2.0f);
  fx::octave_pghi::Effect fx;
  fx.Init(kSr);
  const auto sub = host::RunEffect(fx, in, Wet(0.5f, 0.0f, 0.0f));
  const float e1 = Level(sub, 41.2f, 48000, 96000), b1 = Level(sub, 61.74f, 48000, 96000);
  CHECK_MSG(e1 > 0.08f && b1 > 0.08f, "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  fx.Init(kSr);
  const auto up = host::RunEffect(fx, in, Wet(0.0f, 0.5f, 0.0f));
  const float e3 = Level(up, 164.82f, 48000, 96000), b3 = Level(up, 246.94f, 48000, 96000);
  CHECK_MSG(e3 > 0.05f && b3 > 0.05f, "E3 " + std::to_string(e3) + " B3 " + std::to_string(b3));
}

// The fastest setting reaches half level within 15 ms, on low E too.
TEST(octave_pghi_fast_on_low_notes) {
  for (float hz : {82.41f, 440.0f})
    for (int up = 0; up < 2; ++up) {
      host::Audio in = host::Silence(1.0f);
      const size_t onset = 24000;
      for (size_t i = onset; i < in.frames(); ++i)
        in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * hz * (i - onset) / kSr);
      fx::octave_pghi::Effect fx;
      fx.Init(kSr);
      const auto out = host::RunEffect(fx, in, Wet(up ? 0.0f : 0.5f, up ? 0.5f : 0.0f, 0.0f));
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
      const float ms = float(i - onset) / 48.0f;
      CHECK_MSG(ms < 15.0f, std::to_string(int(hz)) + (up ? " Hz up " : " Hz sub ") +
                                std::to_string(ms) + " ms");
    }
}

// Knob 1 at noon is unity: dry only passes the input unchanged.
TEST(octave_pghi_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_pghi::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Wet(0.0f, 0.0f, 0.0f);
  c.knob[0] = 0.5f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

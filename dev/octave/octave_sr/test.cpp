#include <cmath>

#include "check.h"
#include "dev/octave/octave_sr/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;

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

// Knob 0.5 is unity on every level; Toggle 3 down = flat octave EQ.
fx::Controls Wet(float down, float up, fx::Toggle speed = fx::Toggle::Up) {
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 0.0f;
  c.toggle[0] = speed;
  c.toggle[2] = fx::Toggle::Down;
  return c;
}
}  // namespace

// Sines come out an octave down and up at about half the input level
// (unity at noon), at every speed.
TEST(octave_sr_shifts_sines_down_and_up) {
  for (fx::Toggle speed : {fx::Toggle::Up, fx::Toggle::Middle, fx::Toggle::Down}) {
    for (float hz : {82.41f, 220.0f, 500.0f, 1200.0f}) {
      const auto in = host::Sine(hz, 0.4f, 1.5f);
      fx::octave_sr::Effect fx;
      fx.Init(kSr);
      const auto down = host::RunEffect(fx, in, Wet(0.5f, 0.0f, speed));
      fx.Init(kSr);
      const auto up = host::RunEffect(fx, in, Wet(0.0f, 0.5f, speed));
      const std::string tag = " at " + std::to_string(int(hz)) + " Hz, speed " +
                              std::to_string(int(speed));
      const float d = Level(down, hz / 2, 24000, 72000), u = Level(up, hz * 2, 24000, 72000);
      CHECK_MSG(d > 0.3f && d < 0.5f, "sub " + std::to_string(d) + tag);
      CHECK_MSG(u > 0.3f && u < 0.5f, "up " + std::to_string(u) + tag);
    }
  }
}

// The point of super-resolution: E2 + B2 (41 Hz apart, often in the same
// band) come out as two separate octaves, with little sum tone (206 Hz).
TEST(octave_sr_separates_close_notes) {
  fx::octave_sr::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Chord({82.41f, 123.47f}, 0.2f, 2.0f), Wet(0.0f, 0.5f));
  const float sum = Level(out, 205.88f, 48000, 96000);
  const float e = Level(out, 164.82f, 48000, 96000), b = Level(out, 246.94f, 48000, 96000);
  CHECK_MSG(e > 0.12f && b > 0.12f, std::to_string(e) + " " + std::to_string(b));
  CHECK_MSG(sum < 0.2f * std::fmin(e, b), "sum tone " + std::to_string(sum));
}

// E2 B2 E3 puts three partials 41 Hz apart: at the narrowest speed each
// band holds at most two, so the sub keeps E1 and B1. (At the fastest speed
// a band holds three, the two-arrow model fails and B1 drops out: the same
// weakness that shows on real chords.)
TEST(octave_sr_power_chord_is_polyphonic_at_down_speed) {
  fx::octave_sr::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Chord({82.41f, 123.47f, 164.81f}, 0.15f, 2.0f),
                                   Wet(0.5f, 0.0f, fx::Toggle::Down));
  const float e1 = Level(out, 41.2f, 48000, 96000), b1 = Level(out, 61.74f, 48000, 96000);
  CHECK_MSG(e1 > 0.06f && b1 > 0.06f, "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
}

TEST(octave_sr_ignores_content_above_2khz) {
  fx::octave_sr::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, host::Sine(2200.0f, 0.4f, 1.0f), Wet(0.5f, 0.5f));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.01f, "peak " + std::to_string(peak));
}

TEST(octave_sr_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_sr::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Wet(0.0f, 0.0f);
  c.knob[0] = 0.5f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

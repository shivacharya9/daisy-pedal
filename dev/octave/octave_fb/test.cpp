#include <cmath>

#include "check.h"
#include "dev/octave/octave_fb/effect.h"
#include "runner.h"
#include "signals.h"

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

fx::Controls OctavesOnly(float down, float up) {
  fx::Controls c;
  c.knob[0] = 0.0f;  // no dry
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 0.0f;  // no envelope match: measure the filterbank itself
  return c;
}
}  // namespace

// Sines across the guitar range come out an octave down and up at roughly
// the input level (the filterbank's ripple is ~2 dB), with little of the
// original left.
TEST(octave_fb_shifts_sines_down_and_up) {
  for (float hz : {98.0f, 220.0f, 440.0f, 1000.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    fx::octave_fb::Effect fx;
    fx.Init(kSr);
    const auto down = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f));
    fx.Init(kSr);
    const auto up = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f));
    const size_t a = 24000, b = 72000;
    const std::string tag = " at " + std::to_string(int(hz)) + " Hz";
    const float d = Level(down, hz / 2, a, b), u = Level(up, hz * 2, a, b);
    CHECK_MSG(d > 0.25f && d < 0.6f, "sub level " + std::to_string(d) + tag);
    CHECK_MSG(u > 0.25f && u < 0.6f, "up level " + std::to_string(u) + tag);
    CHECK_MSG(Level(down, hz, a, b) < 0.03f, "original left in sub" + tag);
    CHECK_MSG(Level(up, hz, a, b) < 0.03f, "original left in up" + tag);
  }
}

// Polyphony: E power chord (E2 B2 E3) -> the sub contains E1 and B1.
TEST(octave_fb_is_polyphonic_on_a_power_chord) {
  const auto in = Chord({82.41f, 123.47f, 164.81f}, 0.15f, 2.0f);
  fx::octave_fb::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f));
  const size_t a = 48000, b = 96000;
  const float e1 = Level(out, 41.2f, a, b), b1 = Level(out, 61.7f, a, b);
  CHECK_MSG(e1 > 0.06f && b1 > 0.06f,
            "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  CHECK(Level(out, 51.0f, a, b) < 0.3f * std::fmin(e1, b1));
}

// Much lower latency than the phase vocoder: a 440 Hz note's octave up
// reaches half its final level within 10 ms of the note starting.
TEST(octave_fb_latency_is_a_few_ms) {
  host::Audio in = host::Silence(1.0f);
  const size_t onset = 24000;
  for (size_t i = onset; i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 440.0 * i / kSr);
  fx::octave_fb::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f));
  const float final_level = Level(out, 880, onset + 9600, onset + 19200);
  size_t half = onset;
  // Running peak over 2 ms windows until it passes half the final level.
  while (half < out.frames()) {
    float p = 0;
    for (size_t i = half; i < half + 96; ++i) p = std::fmax(p, std::fabs(out.left[i]));
    if (p > 0.5f * final_level) break;
    half += 48;
  }
  const float ms = (half - onset) / 48.0f;
  CHECK_MSG(ms < 10.0f, "octave up took " + std::to_string(ms) + " ms");
}

// Sub low cut: a low E (82 Hz) loses most of its 41 Hz sub, an A3 (220 Hz)
// keeps its 110 Hz sub.
TEST(octave_fb_sub_low_cut_removes_the_lowest_subs) {
  for (float hz : {82.41f, 220.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    float level[2];
    for (int cut = 0; cut < 2; ++cut) {
      fx::octave_fb::Effect fx;
      fx.Init(kSr);
      fx::Controls c = OctavesOnly(1.0f, 0.0f);
      c.toggle[1] = cut ? fx::Toggle::Middle : fx::Toggle::Up;
      level[cut] = Level(host::RunEffect(fx, in, c), hz / 2, 24000, 72000);
    }
    if (hz < 100) CHECK_MSG(level[1] < 0.35f * level[0], "41 Hz sub not cut");
    else CHECK_MSG(level[1] > 0.8f * level[0], "110 Hz sub cut too much");
  }
}

// Envelope match shortens the octave's ring-out after a note stops.
TEST(octave_fb_envelope_match_tightens_the_release) {
  host::Audio in = host::Silence(1.0f);
  for (size_t i = 0; i < 24000; ++i)
    in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 98.0 * i / kSr);
  float tail[2];
  for (int m = 0; m < 2; ++m) {
    fx::octave_fb::Effect fx;
    fx.Init(kSr);
    fx::Controls c = OctavesOnly(1.0f, 0.0f);
    c.knob[3] = float(m);
    const auto out = host::RunEffect(fx, in, c);
    tail[m] = 0;
    for (size_t i = 24000 + 960; i < 24000 + 2880; ++i)  // 20-60 ms after
      tail[m] = std::fmax(tail[m], std::fabs(out.left[i]));
  }
  CHECK_MSG(tail[1] < 0.7f * tail[0],
            "tail " + std::to_string(tail[1]) + " vs " + std::to_string(tail[0]));
}

TEST(octave_fb_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_fb::Effect fx;
  fx.Init(kSr);
  fx::Controls c;
  c.knob[0] = 1.0f;
  c.knob[1] = c.knob[2] = 0.0f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

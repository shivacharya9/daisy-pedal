#include <cmath>

#include "check.h"
#include "dev/octave/octave_resynth/effect.h"
#include "dev/octave/octave_track/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
constexpr fx::Toggle kFast = fx::Toggle::Up, kMid = fx::Toggle::Middle,
                     kClean = fx::Toggle::Down;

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

// Notes with a guitar-like 2nd and 3rd harmonic, starting at `onset`.
host::Audio Notes(std::initializer_list<float> hz, float amp, float seconds,
                  size_t onset = 0) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = onset; i < a.frames(); ++i) {
    const double t = (i - onset) / double(kSr);
    for (float f : hz)
      a.left[i] += amp * (std::sin(2 * M_PI * f * t) + 0.5 * std::sin(4 * M_PI * f * t + 1) +
                          0.3 * std::sin(6 * M_PI * f * t + 2));
  }
  a.right = a.left;
  return a;
}

fx::Controls OctavesOnly(float down, float up, fx::Toggle mode = kFast) {
  fx::Controls c;
  c.knob[0] = 0.0f;  // no dry
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 0.0f;  // pure sine sub
  c.toggle[0] = mode;
  return c;
}

float HalfLevelMs(const host::Audio& out, size_t onset, float final_level, size_t win) {
  size_t i = onset;
  while (i + win < out.frames()) {
    float p = 0;
    for (size_t j = i; j < i + win; ++j) p = std::fmax(p, std::fabs(out.left[j]));
    if (p > 0.5f * final_level) break;
    i += 48;
  }
  return (i - onset) / 48.0f;
}
}  // namespace

// A single note comes out an octave down and up at about its own level, in
// every mode, with little of the original left.
TEST(octave_resynth_shifts_sines_down_and_up) {
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    for (float hz : {82.41f, 220.0f, 440.0f, 1000.0f, 1318.5f}) {
      const auto in = host::Sine(hz, 0.4f, 1.5f);
      fx::octave_resynth::Effect fx;
      fx.Init(kSr);
      const auto down = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, mode));
      fx.Init(kSr);
      const auto up = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f, mode));
      const size_t a = 24000, b = 72000;
      const std::string tag =
          " at " + std::to_string(int(hz)) + " Hz, mode " + std::to_string(int(mode));
      const float d = Level(down, hz / 2, a, b), u = Level(up, hz * 2, a, b);
      CHECK_MSG(d > 0.28f && d < 0.5f, "sub level " + std::to_string(d) + tag);
      CHECK_MSG(u > 0.28f && u < 0.5f, "up level " + std::to_string(u) + tag);
      CHECK_MSG(Level(down, hz, a, b) < 0.02f, "original left in sub" + tag);
      CHECK_MSG(Level(up, hz, a, b) < 0.02f, "original left in up" + tag);
    }
  }
}

// The sub follows the lowest note only: on an E power chord (E2 B2 E3) it
// plays E1, not B1.
TEST(octave_resynth_sub_plays_the_lowest_note) {
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    const auto in = Notes({82.41f, 123.47f, 164.81f}, 0.08f, 2.0f);
    fx::octave_resynth::Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, mode));
    const size_t a = 48000, b = 96000;
    const float e1 = Level(out, 41.2f, a, b), b1 = Level(out, 61.7f, a, b);
    CHECK_MSG(e1 > 0.06f && b1 < 0.1f * e1,
              "mode " + std::to_string(int(mode)) + ": E1 " + std::to_string(e1) + " B1 " +
                  std::to_string(b1));
  }
}

// G2 and B2 are only 25 Hz apart: wide bands can read them as one "ghost"
// note in between, whose sub would be out of key. In clean mode the sub
// must land on G1 (49 Hz), not on a ghost.
TEST(octave_resynth_sub_finds_g2_under_b2_in_clean_mode) {
  const auto in = Notes({98.0f, 123.47f, 146.83f}, 0.08f, 2.0f);
  fx::octave_resynth::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, kClean));
  const size_t a = 48000, b = 96000;
  const float g1 = Level(out, 49.0f, a, b);
  float ghost = 0;
  for (float hz = 52.0f; hz < 62.0f; hz += 1.0f) ghost = std::fmax(ghost, Level(out, hz, a, b));
  CHECK_MSG(g1 > 0.04f && ghost < 0.3f * g1,
            "G1 " + std::to_string(g1) + " ghost " + std::to_string(ghost));
}

// The octave up's point: E2 + B2 (41 Hz apart) make far less of the stray
// sum tone (82.41 + 123.47 = 205.9 Hz) than v3's squaring, in the fast and
// clean modes (balanced is about even).
TEST(octave_resynth_up_has_less_intermodulation_than_v3) {
  host::Audio in = host::Silence(2.0f);
  for (size_t i = 0; i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.2f * (std::sin(2 * M_PI * 82.41 * i / kSr) +
                                       std::sin(2 * M_PI * 123.47 * i / kSr));
  const size_t a = 48000, b = 96000;
  for (fx::Toggle mode : {kFast, kClean}) {
    fx::octave_track::Effect v3;
    v3.Init(kSr);
    const float v3_sum = Level(host::RunEffect(v3, in, OctavesOnly(0.0f, 1.0f, mode)), 205.88f, a, b);
    fx::octave_resynth::Effect v4;
    v4.Init(kSr);
    const auto out = host::RunEffect(v4, in, OctavesOnly(0.0f, 1.0f, mode));
    const float v4_sum = Level(out, 205.88f, a, b);
    CHECK_MSG(v4_sum < 0.7f * v3_sum, "mode " + std::to_string(int(mode)) + ": v4a " +
                                          std::to_string(v4_sum) + " v3 " + std::to_string(v3_sum));
    CHECK(Level(out, 164.82f, a, b) > 0.1f && Level(out, 246.94f, a, b) > 0.1f);
  }
}

// Latency (to half level) of notes with harmonics, per mode: low E and A4,
// sub and up. All well under the 75 ms budget; fast mode near v3's.
TEST(octave_resynth_latency_per_mode) {
  const float low_limit[3] = {25.0f, 32.0f, 42.0f}, high_limit[3] = {15.0f, 16.0f, 22.0f};
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    for (float hz : {82.41f, 440.0f}) {
      for (int up = 0; up < 2; ++up) {
        const size_t onset = 24000;
        const auto in = Notes({hz}, 0.25f, 1.0f, onset);
        fx::octave_resynth::Effect fx;
        fx.Init(kSr);
        const auto out = host::RunEffect(fx, in, OctavesOnly(up ? 0.0f : 1.0f, up ? 1.0f : 0.0f, mode));
        const float target = up ? 2 * hz : hz / 2;
        const float ms = HalfLevelMs(out, onset, Level(out, target, onset + 9600, onset + 19200),
                                     up ? 96 : 192);
        const float limit = (hz < 100 ? low_limit : high_limit)[int(mode)];
        CHECK_MSG(ms < limit, "mode " + std::to_string(int(mode)) + " " + std::to_string(int(hz)) +
                                  (up ? " Hz up: " : " Hz sub: ") + std::to_string(ms) + " ms");
      }
    }
  }
}

// Knob 4 rounds the sub: a pure sine at 0, odd harmonics at 1.
TEST(octave_resynth_sub_tone_adds_odd_harmonics) {
  const auto in = host::Sine(220.0f, 0.4f, 1.5f);
  float third[2], fund[2];
  for (int t = 0; t < 2; ++t) {
    fx::octave_resynth::Effect fx;
    fx.Init(kSr);
    fx::Controls c = OctavesOnly(1.0f, 0.0f);
    c.knob[3] = float(t);
    const auto out = host::RunEffect(fx, in, c);
    fund[t] = Level(out, 110.0f, 24000, 72000);
    third[t] = Level(out, 330.0f, 24000, 72000);
  }
  CHECK_MSG(third[0] < 0.01f * fund[0], "tone 0: 3rd " + std::to_string(third[0]));
  CHECK_MSG(third[1] > 0.1f * fund[1], "tone 1: 3rd " + std::to_string(third[1]));
}

// Sub low cut: a low E (82 Hz) loses most of its 41 Hz sub, an A3 (220 Hz)
// keeps its 110 Hz sub.
TEST(octave_resynth_sub_low_cut_removes_the_lowest_subs) {
  for (float hz : {82.41f, 220.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    float level[2];
    for (int cut = 0; cut < 2; ++cut) {
      fx::octave_resynth::Effect fx;
      fx.Init(kSr);
      fx::Controls c = OctavesOnly(1.0f, 0.0f);
      c.toggle[1] = cut ? fx::Toggle::Middle : fx::Toggle::Up;
      level[cut] = Level(host::RunEffect(fx, in, c), hz / 2, 24000, 72000);
    }
    if (hz < 100) CHECK_MSG(level[1] < 0.35f * level[0], "41 Hz sub not cut");
    else CHECK_MSG(level[1] > 0.8f * level[0], "110 Hz sub cut too much");
  }
}

// Flipping the tracking toggle mid-note fades out, restarts and comes back.
TEST(octave_resynth_mode_switch_recovers) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_resynth::Effect fx;
  fx.Init(kSr);
  host::Audio out = host::Silence(1.0f);
  fx::Controls c = OctavesOnly(1.0f, 1.0f, kFast);
  const size_t block = 48;
  for (size_t i = 0; i < in.frames(); i += block) {
    if (i == 24000) c.toggle[0] = kClean;
    fx.SetControls(c);
    fx.Process(&in.left[i], &in.right[i], &out.left[i], &out.right[i], block);
  }
  CHECK(fx.ModeIndex() == 2);
  for (float hz : {110.0f, 440.0f}) {
    const float before = Level(out, hz, 9600, 24000);
    const float after = Level(out, hz, 33600, 48000);  // 200 ms after the flip
    CHECK_MSG(std::fabs(after - before) < 0.1f * before,
              std::to_string(before) + " -> " + std::to_string(after));
  }
}

TEST(octave_resynth_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_resynth::Effect fx;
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

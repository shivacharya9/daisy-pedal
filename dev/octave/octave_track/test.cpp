#include <cmath>

#include "check.h"
#include "dev/octave/octave_fb/effect.h"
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

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

fx::Controls OctavesOnly(float down, float up, fx::Toggle mode = kFast) {
  fx::Controls c;
  c.knob[0] = 0.0f;  // no dry
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 0.0f;  // no attack duck: measure the filterbank itself
  c.toggle[0] = mode;
  return c;
}

// Milliseconds from `onset` until the output's 2 ms running peak passes half
// of `final_level`.
float HalfLevelMs(const host::Audio& out, size_t onset, float final_level) {
  size_t i = onset;
  while (i + 96 < out.frames()) {
    float p = 0;
    for (size_t j = i; j < i + 96; ++j) p = std::fmax(p, std::fabs(out.left[j]));
    if (p > 0.5f * final_level) break;
    i += 48;
  }
  return (i - onset) / 48.0f;
}
}  // namespace

// Across the guitar range and in every tracking mode, a sine comes out an
// octave down and up at about the input level, with little else.
TEST(octave_track_shifts_sines_down_and_up) {
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    for (float hz : {82.41f, 220.0f, 440.0f, 1000.0f, 1318.5f}) {
      const auto in = host::Sine(hz, 0.4f, 1.5f);
      fx::octave_track::Effect fx;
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

// Above the guitar range nothing is octaved: that is left to the dry signal.
TEST(octave_track_ignores_content_above_the_guitar_range) {
  const auto in = host::Sine(2500.0f, 0.4f, 1.0f);
  fx::octave_track::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 1.0f));
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK_MSG(peak < 0.02f, "peak " + std::to_string(peak));
}

// Polyphony: E power chord (E2 B2 E3) -> the sub holds E1 and B1, in every
// mode.
TEST(octave_track_is_polyphonic_on_a_power_chord) {
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    const auto in = Chord({82.41f, 123.47f, 164.81f}, 0.15f, 2.0f);
    fx::octave_track::Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, mode));
    const size_t a = 48000, b = 96000;
    const float e1 = Level(out, 41.2f, a, b), b1 = Level(out, 61.7f, a, b);
    CHECK_MSG(e1 > 0.08f && b1 > 0.08f,
              "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  }
}

// The point of v3: in clean mode, two close notes (E2 + B2, 41 Hz apart)
// make far less of the out-of-place sum tone (82.41 + 123.47 = 205.9 Hz) in
// the octave up than v2 does.
TEST(octave_track_clean_mode_has_less_intermodulation_than_v2) {
  const auto in = Chord({82.41f, 123.47f}, 0.2f, 2.0f);
  const size_t a = 48000, b = 96000;
  fx::octave_fb::Effect v2;
  v2.Init(kSr);
  fx::Controls c2 = OctavesOnly(0.0f, 1.0f);
  const float v2_sum = Level(host::RunEffect(v2, in, c2), 205.88f, a, b);
  fx::octave_track::Effect v3;
  v3.Init(kSr);
  const auto out = host::RunEffect(v3, in, OctavesOnly(0.0f, 1.0f, kClean));
  const float v3_sum = Level(out, 205.88f, a, b);
  const float wanted = std::fmin(Level(out, 164.82f, a, b), Level(out, 246.94f, a, b));
  CHECK_MSG(v3_sum < 0.5f * v2_sum,
            "sum tone v3 " + std::to_string(v3_sum) + " v2 " + std::to_string(v2_sum));
  CHECK_MSG(v3_sum < 0.1f * wanted, "sum tone " + std::to_string(v3_sum) +
                                        " vs octaves " + std::to_string(wanted));
}

// Latency (to half level) for a 440 Hz note: fast < clean, all well under
// a phase vocoder's ~60 ms.
TEST(octave_track_latency_per_mode) {
  const float limit_ms[3] = {8.0f, 12.0f, 16.0f};
  for (fx::Toggle mode : {kFast, kMid, kClean}) {
    host::Audio in = host::Silence(1.0f);
    const size_t onset = 24000;
    for (size_t i = onset; i < in.frames(); ++i)
      in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 440.0 * i / kSr);
    fx::octave_track::Effect fx;
    fx.Init(kSr);
    // Let the mode switch happen during the silence.
    const auto out = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f, mode));
    const float ms = HalfLevelMs(out, onset, Level(out, 880, onset + 9600, onset + 19200));
    CHECK_MSG(ms < limit_ms[int(mode)],
              "mode " + std::to_string(int(mode)) + ": " + std::to_string(ms) + " ms");
  }
}

// Sub low cut: a low E (82 Hz) loses most of its 41 Hz sub, an A3 (220 Hz)
// keeps its 110 Hz sub.
TEST(octave_track_sub_low_cut_removes_the_lowest_subs) {
  for (float hz : {82.41f, 220.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    float level[2];
    for (int cut = 0; cut < 2; ++cut) {
      fx::octave_track::Effect fx;
      fx.Init(kSr);
      fx::Controls c = OctavesOnly(1.0f, 0.0f);
      c.toggle[1] = cut ? fx::Toggle::Middle : fx::Toggle::Up;
      level[cut] = Level(host::RunEffect(fx, in, c), hz / 2, 24000, 72000);
    }
    if (hz < 100) CHECK_MSG(level[1] < 0.35f * level[0], "41 Hz sub not cut");
    else CHECK_MSG(level[1] > 0.8f * level[0], "110 Hz sub cut too much");
  }
}

// Attack duck: right after a sudden note the octaves are quieter with the
// duck on, and back to full level 100 ms later.
TEST(octave_track_attack_duck_dips_then_recovers) {
  host::Audio in = host::Silence(1.0f);
  const size_t onset = 24000;
  for (size_t i = onset; i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 440.0 * i / kSr);
  float early[2], late[2];
  for (int duck = 0; duck < 2; ++duck) {
    fx::octave_track::Effect fx;
    fx.Init(kSr);
    fx::Controls c = OctavesOnly(0.0f, 1.0f);
    c.knob[3] = float(duck);
    const auto out = host::RunEffect(fx, in, c);
    early[duck] = Level(out, 880, onset, onset + 960);  // first 20 ms
    late[duck] = Level(out, 880, onset + 4800, onset + 9600);
  }
  CHECK_MSG(early[1] < 0.7f * early[0],
            "early " + std::to_string(early[1]) + " vs " + std::to_string(early[0]));
  CHECK_MSG(late[1] > 0.95f * late[0], "late " + std::to_string(late[1]));
}

// Flipping the tracking toggle mid-note fades out, restarts the bands and
// comes back to the same level.
TEST(octave_track_mode_switch_recovers) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_track::Effect fx;
  fx.Init(kSr);
  host::Audio out = host::Silence(1.0f);
  fx::Controls c = OctavesOnly(1.0f, 0.0f, kFast);
  const size_t block = 48;
  for (size_t i = 0; i < in.frames(); i += block) {
    if (i == 24000) c.toggle[0] = kClean;
    fx.SetControls(c);
    fx.Process(&in.left[i], &in.right[i], &out.left[i], &out.right[i], block);
  }
  CHECK(fx.ModeIndex() == 2);
  const float before = Level(out, 110, 9600, 24000);
  const float after = Level(out, 110, 33600, 48000);  // 200 ms after the flip
  CHECK_MSG(std::fabs(after - before) < 0.1f * before,
            std::to_string(before) + " -> " + std::to_string(after));
}

TEST(octave_track_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_track::Effect fx;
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

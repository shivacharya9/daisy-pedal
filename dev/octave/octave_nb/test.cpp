#include <cmath>

#include "check.h"
#include "dev/octave/octave_fb/effect.h"
#include "dev/octave/octave_nb/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
constexpr fx::Toggle kModes[3] = {fx::Toggle::Up, fx::Toggle::Middle, fx::Toggle::Down};
// Toggle 3: how the bands become octaves.
constexpr fx::Toggle kSum = fx::Toggle::Up, kOwn = fx::Toggle::Middle,
                     kResynth = fx::Toggle::Down;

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

// Share of a.left's power over [from, to) that is NOT the `hz` sine, in dB
// below the sine (higher = purer).
float PurityDb(const host::Audio& a, float hz, size_t from, size_t to) {
  double total = 0;
  for (size_t i = from; i < to; ++i) total += double(a.left[i]) * a.left[i];
  total /= double(to - from);
  const double l = Level(a, hz, from, to), sine = l * l / 2;
  return float(10 * std::log10(sine / std::fmax(total - sine, 1e-20)));
}

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

fx::Controls OctavesOnly(float down, float up, fx::Toggle speed, fx::Toggle bands) {
  fx::Controls c;
  c.knob[0] = 0.0f;  // no dry
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 1.0f;  // up tone open
  c.toggle[0] = speed;
  c.toggle[2] = bands;
  return c;
}

std::string Tag(fx::Toggle speed, fx::Toggle bands) {
  return " (speed " + std::to_string(int(speed)) + ", bands " + std::to_string(int(bands)) + ")";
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

// Across the guitar range, at every speed and in every combine mode, a sine
// comes out an octave down and up at about the input level, and pure. The
// purity check is what the image cancellation [I] is for: without it the
// wide low bands make stray tones ~25 dB down on low notes.
TEST(octave_nb_shifts_sines_down_and_up_cleanly) {
  for (fx::Toggle speed : kModes) {
    for (fx::Toggle bands : {kSum, kOwn, kResynth}) {
      for (float hz : {82.41f, 110.0f, 330.0f, 800.0f, 1800.0f}) {
        const auto in = host::Sine(hz, 0.4f, 1.5f);
        fx::octave_nb::Effect fx;
        fx.Init(kSr);
        const auto down = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, speed, bands));
        fx.Init(kSr);
        const auto up = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f, speed, bands));
        const size_t a = 24000, b = 72000;
        const std::string tag = " at " + std::to_string(int(hz)) + " Hz" + Tag(speed, bands);
        const float d = Level(down, hz / 2, a, b), u = Level(up, hz * 2, a, b);
        CHECK_MSG(d > 0.28f && d < 0.5f, "sub level " + std::to_string(d) + tag);
        CHECK_MSG(u > 0.28f && u < 0.5f, "up level " + std::to_string(u) + tag);
        CHECK_MSG(PurityDb(down, hz / 2, a, b) > 40.0f, "sub not pure" + tag);
        CHECK_MSG(PurityDb(up, hz * 2, a, b) > 40.0f, "up not pure" + tag);
      }
    }
  }
}

// [A] Nothing above 2 kHz is octaved, in any combine mode.
TEST(octave_nb_ignores_content_above_2khz) {
  for (fx::Toggle bands : {kSum, kOwn, kResynth}) {
    const auto in = host::Sine(2500.0f, 0.4f, 1.0f);
    fx::octave_nb::Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 1.0f, kModes[0], bands));
    float peak = 0;
    for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
    CHECK_MSG(peak < 0.02f, "peak " + std::to_string(peak) + Tag(kModes[0], bands));
  }
}

// The point of v5: a 440 Hz note's octaves reach half level within ~7 ms
// at every setting (v4b took 39-67 ms).
TEST(octave_nb_is_nearly_immediate) {
  for (fx::Toggle speed : kModes) {
    for (fx::Toggle bands : {kSum, kOwn, kResynth}) {
      for (int up = 0; up < 2; ++up) {
        host::Audio in = host::Silence(1.0f);
        const size_t onset = 24000;
        for (size_t i = onset; i < in.frames(); ++i)
          in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 440.0 * (i - onset) / kSr);
        fx::octave_nb::Effect fx;
        fx.Init(kSr);
        const auto out =
            host::RunEffect(fx, in, OctavesOnly(up ? 0.0f : 1.0f, up ? 1.0f : 0.0f, speed, bands));
        const float hz = up ? 880.0f : 220.0f;
        const float ms = HalfLevelMs(out, onset, Level(out, hz, onset + 9600, onset + 19200));
        CHECK_MSG(ms <= 8.0f, std::string(up ? "up " : "sub ") + std::to_string(ms) + " ms" +
                                  Tag(speed, bands));
      }
    }
  }
}

// [P] At the mid and down speeds the low bands take 3 cycles, which keeps
// a low E power chord (E2 B2 E3) polyphonic: the sub holds both E1 and B1.
TEST(octave_nb_power_chord_is_polyphonic_at_mid_and_down_speeds) {
  for (fx::Toggle speed : {kModes[1], kModes[2]}) {
    for (fx::Toggle bands : {kSum, kOwn, kResynth}) {
      const auto in = Chord({82.41f, 123.47f, 164.81f}, 0.15f, 2.0f);
      fx::octave_nb::Effect fx;
      fx.Init(kSr);
      const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, speed, bands));
      const size_t a = 48000, b = 96000;
      const float e1 = Level(out, 41.2f, a, b), b1 = Level(out, 61.74f, a, b);
      CHECK_MSG(e1 > 0.06f && b1 > 0.06f,
                "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1) + Tag(speed, bands));
    }
  }
}

// E2 + B2 (41 Hz apart) in the octave up: at the down speed, the SUM mode
// makes far less of the out-of-place sum tone (205.9 Hz) than v2 does.
TEST(octave_nb_down_speed_has_less_intermodulation_than_v2) {
  const auto in = Chord({82.41f, 123.47f}, 0.2f, 2.0f);
  const size_t a = 48000, b = 96000;
  fx::octave_fb::Effect v2;
  v2.Init(kSr);
  fx::Controls c2;
  c2.knob[0] = c2.knob[1] = 0.0f;
  c2.knob[2] = 1.0f;
  const float v2_sum = Level(host::RunEffect(v2, in, c2), 205.88f, a, b);
  fx::octave_nb::Effect v5;
  v5.Init(kSr);
  const auto out = host::RunEffect(v5, in, OctavesOnly(0.0f, 1.0f, kModes[2], kSum));
  const float v5_sum = Level(out, 205.88f, a, b);
  const float wanted = std::fmin(Level(out, 164.82f, a, b), Level(out, 246.94f, a, b));
  CHECK_MSG(v5_sum < 0.5f * v2_sum,
            "sum tone v5 " + std::to_string(v5_sum) + " v2 " + std::to_string(v2_sum));
  CHECK_MSG(v5_sum < 0.2f * wanted, "sum tone " + std::to_string(v5_sum) + " vs octaves " +
                                        std::to_string(wanted));
}

// Sub low cut: a low E (82 Hz) loses most of its 41 Hz sub, an A3 (220 Hz)
// keeps its 110 Hz sub.
TEST(octave_nb_sub_low_cut_removes_the_lowest_subs) {
  for (float hz : {82.41f, 220.0f}) {
    const auto in = host::Sine(hz, 0.4f, 1.5f);
    float level[2];
    for (int cut = 0; cut < 2; ++cut) {
      fx::octave_nb::Effect fx;
      fx.Init(kSr);
      fx::Controls c = OctavesOnly(1.0f, 0.0f, kModes[0], kSum);
      c.toggle[1] = cut ? fx::Toggle::Middle : fx::Toggle::Up;
      level[cut] = Level(host::RunEffect(fx, in, c), hz / 2, 24000, 72000);
    }
    if (hz < 100) CHECK_MSG(level[1] < 0.35f * level[0], "41 Hz sub not cut");
    else CHECK_MSG(level[1] > 0.8f * level[0], "110 Hz sub cut too much");
  }
}

// Knob 4 darkens the octave up: at 0, a 1.8 kHz note's 3.6 kHz octave is
// well below its level with the tone open.
TEST(octave_nb_up_tone_darkens) {
  const auto in = host::Sine(1800.0f, 0.4f, 1.0f);
  float level[2];
  for (int open = 0; open < 2; ++open) {
    fx::octave_nb::Effect fx;
    fx.Init(kSr);
    fx::Controls c = OctavesOnly(0.0f, 1.0f, kModes[0], kSum);
    c.knob[3] = float(open);
    level[open] = Level(host::RunEffect(fx, in, c), 3600.0f, 24000, 48000);
  }
  CHECK_MSG(level[0] < 0.6f * level[1],
            std::to_string(level[0]) + " vs " + std::to_string(level[1]));
}

// Flipping the speed or the combine toggle mid-note fades out, restarts the
// bands and comes back to the same level.
TEST(octave_nb_toggle_switch_recovers) {
  for (int which : {0, 2}) {
    const auto in = host::Sine(220.0f, 0.4f, 1.0f);
    fx::octave_nb::Effect fx;
    fx.Init(kSr);
    host::Audio out = host::Silence(1.0f);
    fx::Controls c = OctavesOnly(1.0f, 0.0f, kModes[0], kSum);
    const size_t block = 48;
    for (size_t i = 0; i < in.frames(); i += block) {
      if (i == 24000) c.toggle[which] = fx::Toggle::Down;
      fx.SetControls(c);
      fx.Process(&in.left[i], &in.right[i], &out.left[i], &out.right[i], block);
    }
    CHECK(which == 0 ? fx.ModeIndex() == 2 : fx.CombineIndex() == 2);
    const float before = Level(out, 110, 9600, 24000);
    const float after = Level(out, 110, 33600, 48000);  // 200 ms after the flip
    CHECK_MSG(std::fabs(after - before) < 0.1f * before,
              std::to_string(before) + " -> " + std::to_string(after));
  }
}

TEST(octave_nb_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_nb::Effect fx;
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

// Tests for the shimmer reverb. The generic safety tests (clipping, NaN,
// silence, clicks, CPU) run on it automatically.
#include <cmath>
#include <vector>

#include "check.h"
#include "effects/shimmer/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;

fx::Controls Panel(Toggle voices, Toggle mode, Toggle shifter, float amount = 1.0f) {
  fx::Controls c;
  c.knob[0] = 1.0f;  // wet only
  c.knob[2] = amount;
  c.knob[5] = 0.2f;
  c.toggle[0] = voices;
  c.toggle[1] = mode;
  c.toggle[2] = shifter;
  return c;
}

host::Audio Run(const host::Audio& in, const fx::Controls& c, host::ControlFn fn = nullptr) {
  fx::shimmer::Effect e;
  e.Init(kSr);
  return host::RunEffect(e, in, c, 48, fn);
}

// Level in dB of everything within +-1.5% of hz (a tail's partials are
// spread by the modulation), by a Hann-windowed DFT over [from, from + 1 s].
double Level(const host::Audio& a, double hz, float from) {
  double power = 0;
  const size_t start = size_t(from * kSr), n = size_t(kSr);
  for (double f = hz * 0.985; f <= hz * 1.015; f += 1.0) {
    double re = 0, im = 0;
    const double w = 6.283185307 * f / kSr;
    for (size_t i = 0; i < n; ++i) {
      const double h = 0.5 - 0.5 * std::cos(6.283185307 * double(i) / double(n));
      re += h * a.left[start + i] * std::cos(w * double(i));
      im += h * a.left[start + i] * std::sin(w * double(i));
    }
    power += re * re + im * im;
  }
  return 10 * std::log10(power + 1e-20);
}
// 1 s of a steady 220 Hz tone, then silence.
host::Audio Tone(float seconds) {
  auto in = host::Sine(220.0f, 0.2f, seconds);
  for (size_t i = size_t(kSr); i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.0f;
  for (size_t i = 0; i < 2400; ++i) {  // fades, so the edges don't click
    const float f = float(i) / 2400.0f;
    in.left[i] *= f, in.right[i] *= f;
    in.left[size_t(kSr) - 1 - i] *= f, in.right[size_t(kSr) - 1 - i] *= f;
  }
  return in;
}
}  // namespace

TEST(shimmer_fits_the_reverb_memory) {
  fx::shimmer::Effect e;
  e.Init(kSr);
  CHECK(e.Tank().Used() <= fx::kReverbMemory);
  CHECK(e.Tank().ModalDensity() > 1.5f);
}

TEST(shimmer_voices_are_the_labelled_intervals) {
  const auto in = Tone(2.5f);
  const struct { Toggle t; bool has[3]; } cases[] = {
      {Toggle::Up, {true, false, false}},
      {Toggle::Middle, {true, true, false}},
      {Toggle::Down, {true, false, true}}};
  const double hz[3] = {440, 660, 880};
  for (Toggle shifter : {Toggle::Up, Toggle::Down})
    for (const auto& k : cases) {
      const auto out = Run(in, Panel(k.t, Toggle::Up, shifter));
      const double root = Level(out, 220, 1.0f);
      for (int i = 0; i < 3; ++i) {
        const double rel = Level(out, hz[i], 1.0f) - root;
        if (k.has[i]) CHECK_MSG(rel > -14.0, "voice missing, " + std::to_string(rel) + " dB");
        else CHECK_MSG(rel < -30.0, "unexpected voice, " + std::to_string(rel) + " dB");
      }
    }
}

TEST(shimmer_amount_zero_is_a_plain_reverb) {
  for (Toggle mode : {Toggle::Up, Toggle::Middle, Toggle::Down}) {
    const auto out = Run(Tone(2.5f), Panel(Toggle::Up, mode, Toggle::Middle, 0.0f));
    CHECK(Level(out, 440, 1.0f) < Level(out, 220, 1.0f) - 50.0);
  }
}

TEST(shimmer_regenerate_climbs_more_than_one_octave) {
  // 880 Hz (two octaves up) only exists if the octave went round again.
  const auto in = Tone(4.0f);
  const auto once = Run(in, Panel(Toggle::Up, Toggle::Up, Toggle::Up));
  const auto regen = Run(in, Panel(Toggle::Up, Toggle::Down, Toggle::Up));
  CHECK(Level(once, 880, 2.0f) < Level(once, 220, 2.0f) - 30.0);
  CHECK(Level(regen, 880, 2.0f) > Level(regen, 220, 2.0f) - 20.0);
}

TEST(shimmer_never_runs_away) {
  // Everything at maximum: after the playing stops, the tail must shrink.
  auto in = host::Noise(0.5f, 24.0f);
  for (size_t i = size_t(4 * kSr); i < in.frames(); ++i) in.left[i] = in.right[i] = 0.0f;
  for (Toggle shifter : {Toggle::Up, Toggle::Middle, Toggle::Down}) {
    auto c = Panel(Toggle::Down, Toggle::Middle, shifter);
    for (float& k : c.knob) k = 1.0f;
    const auto out = Run(in, c);
    auto rms = [&](float t) {
      double s = 0;
      for (size_t i = size_t(t * kSr); i < size_t((t + 1) * kSr); ++i) s += double(out.left[i]) * out.left[i];
      return 10 * std::log10(s / kSr);
    };
    CHECK_MSG(rms(22.0f) < rms(5.0f) - 6.0, std::to_string(rms(5.0f)) + " -> " + std::to_string(rms(22.0f)));
  }
}

TEST(shimmer_clean_shifter_keeps_a_chord_clearer_than_grains) {
  // Two notes a whole tone apart. Between and around their octaves there
  // should be nothing; grains fill that space with a haze.
  auto in = host::Sine(220.0f, 0.15f, 3.0f);
  const auto b = host::Sine(329.6f, 0.15f, 3.0f);
  for (size_t i = 0; i < in.frames(); ++i) in.left[i] = in.right[i] = in.left[i] + b.left[i];
  double haze[2];
  int n = 0;
  for (Toggle shifter : {Toggle::Up, Toggle::Down}) {
    auto c = Panel(Toggle::Up, Toggle::Up, shifter);
    c.knob[5] = 0.0f;
    const auto out = Run(in, c);
    haze[n++] = Level(out, 480, 1.9f) - Level(out, 440, 1.9f);
  }
  CHECK_MSG(haze[0] < haze[1] - 6.0, std::to_string(haze[0]) + " vs " + std::to_string(haze[1]));
}

TEST(shimmer_hold_sustains) {
  host::Audio in = host::Pluck(0.5f);
  in.left.resize(size_t(12 * kSr), 0.0f);
  in.right.resize(in.left.size(), 0.0f);
  auto c = Panel(Toggle::Up, Toggle::Up, Toggle::Up);
  c.knob[1] = 0.2f;
  c.knob[5] = 0.0f;
  const auto out = Run(in, c, [](double t, fx::Controls& k) { k.fs1_held = t > 2.0; });
  double a = 0, b = 0;
  for (size_t i = 0; i < size_t(kSr); ++i) {
    a += std::pow(out.left[size_t(3 * kSr) + i], 2);
    b += std::pow(out.left[size_t(11 * kSr) + i], 2);
  }
  CHECK_NEAR(10 * std::log10(b / a), 0.0, 1.0);
}

// Tests specific to glitch. The generic safety tests (clipping, NaN,
// silence, clicks, CPU) already run on every effect automatically.
#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "effects/glitch/effect.h"
#include "runner.h"
#include "signals.h"

using fx::Toggle;
using fx::glitch::Blooper;

namespace {
constexpr float kSr = 48000.0f;

// Level of one frequency in a stretch of audio (Goertzel), as the amplitude
// of a sine that would give the same reading. A Hann window keeps
// neighbouring frequencies from leaking in.
float Tone(const std::vector<float>& x, float hz, double from_s, double to_s) {
  const size_t a = size_t(from_s * kSr), b = std::min(x.size(), size_t(to_s * kSr));
  double re = 0, im = 0, sum = 0;
  for (size_t i = a; i < b; ++i) {
    const double w = 0.5 - 0.5 * std::cos(6.283185307 * double(i - a) / double(b - a));
    const double p = 6.283185307 * hz * double(i) / kSr;
    re += w * x[i] * std::cos(p);
    im += w * x[i] * std::sin(p);
    sum += w;
  }
  return float(2 * std::sqrt(re * re + im * im) / sum);
}
float RmsOf(const std::vector<float>& x, double from_s, double to_s) {
  const size_t a = size_t(from_s * kSr), b = std::min(x.size(), size_t(to_s * kSr));
  double s = 0;
  for (size_t i = a; i < b; ++i) s += double(x[i]) * x[i];
  return float(std::sqrt(s / double(std::max<size_t>(1, b - a))));
}

fx::Controls Panel(Toggle family, Toggle bank, Toggle mode) {
  fx::Controls c;
  c.toggle[0] = family;
  c.toggle[1] = bank;
  c.toggle[2] = mode;
  return c;
}
// Looper, everything clean: unity volume, layers never fade, no modifiers.
fx::Controls Loop(Toggle mod1 = Toggle::Up, Toggle mod2 = Toggle::Up) {
  fx::Controls c = Panel(Toggle::Middle, mod1, mod2);
  c.knob[1] = 1.0f;
  c.knob[2] = 0.0f;
  return c;
}
// Run with footswitch presses at the given times, plus free automation.
template <typename Fn>
host::Audio Play(fx::glitch::Effect& fx, const host::Audio& in, const fx::Controls& c,
                 std::vector<double> presses, Fn more) {
  size_t next = 0;
  return host::RunEffect(fx, in, c, 48, [&](double t, fx::Controls& k) {
    k.fs1_pressed = next < presses.size() && t >= presses[next];
    if (k.fs1_pressed) ++next;
    more(t, k);
  });
}
// A sine that plays for `on` seconds, then silence up to `total`.
host::Audio Burst(float hz, float on, float total) {
  host::Audio a = host::Sine(hz, 0.3f, total);
  for (size_t i = size_t(on * kSr); i < a.frames(); ++i) a.left[i] = a.right[i] = 0.0f;
  return a;
}
const auto kNothing = [](double, fx::Controls&) {};
}  // namespace

// The wet path is resampled to 24 kHz and back: it must not colour the sound.
TEST(glitch_tape_is_flat_in_the_guitar_range) {
  for (float hz : {100.0f, 1000.0f, 5000.0f, 9000.0f}) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    // Loop one second of a sine that fits it exactly, then listen to it alone.
    const auto out = Play(fx, Burst(hz, 1.3f, 4.0f), Loop(), {0.2, 1.2}, kNothing);
    CHECK_NEAR(Tone(out.left, hz, 2.0, 3.8), 0.3f, 0.012f);
  }
}

TEST(glitch_mix_at_zero_is_the_dry_signal) {
  for (Toggle f : {Toggle::Up, Toggle::Down})
    for (Toggle b : {Toggle::Up, Toggle::Middle, Toggle::Down}) {
      fx::glitch::Effect fx;
      fx.Init(kSr);
      auto c = Panel(f, b, Toggle::Middle);
      c.knob[0] = 0.0f;
      const auto in = host::Pluck(0.5f);
      const auto out = host::RunEffect(fx, in, c);
      float worst = 0;
      for (size_t i = 12000; i < in.frames(); ++i)
        worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
      CHECK(worst < 1e-3f);
    }
}

// All 18 sampler modes make a sound of their own from an ordinary riff, in
// all four variations.
TEST(glitch_every_sampler_mode_sounds) {
  const auto in = host::Pluck(0.5f);
  for (int m = 0; m < 18; ++m)
    for (float v : {0.1f, 0.3f, 0.5f, 0.9f}) {
      fx::glitch::Effect fx;
      fx.Init(kSr);
      auto c = Panel(m < 9 ? Toggle::Up : Toggle::Down, Toggle(m / 3 % 3), Toggle(m % 3));
      c.knob[0] = 1.0f;  // wet only
      c.knob[4] = v;
      const auto out = host::RunEffect(fx, in, c);
      const float level = RmsOf(out.left, 1.0, 5.0) + RmsOf(out.right, 1.0, 5.0);
      CHECK_MSG(level > 0.01f, "mode " + std::to_string(m) + " variation " +
                                   std::to_string(v) + " level " + std::to_string(level));
    }
}

TEST(glitch_mosaic_variations_shift_octaves) {
  auto levels = [](float k5, float hz) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    auto c = Panel(Toggle::Up, Toggle::Up, Toggle::Up);
    c.knob[0] = 1.0f;
    c.knob[4] = k5;
    const auto out = host::RunEffect(fx, host::Sine(220.0f, 0.3f, 8.0f), c);
    // Average over short windows: every loop pass has its own phase, so
    // over a long window they would cancel.
    float sum = 0;
    for (int i = 0; i < 40; ++i)
      sum += Tone(out.left, hz, 3 + 0.1 * i, 3.1 + 0.1 * i) / 40;
    return sum;
  };
  CHECK(levels(0.12f, 440.0f) > 0.02f);  // A: octave up ...
  CHECK(levels(0.12f, 110.0f) < 0.01f);
  CHECK(levels(0.32f, 110.0f) > 0.02f);  // B: octave down
  CHECK(levels(0.32f, 440.0f) < 0.01f);
  CHECK(levels(0.52f, 440.0f) > 0.02f);  // C: everything an octave up
  CHECK(levels(0.52f, 220.0f) < 0.01f);
}

TEST(glitch_interrupt_replaces_the_dry_signal) {
  fx::glitch::Effect fx;
  fx.Init(kSr);
  auto c = Panel(Toggle::Up, Toggle::Down, Toggle::Middle);
  c.knob[1] = 1.0f;  // very often
  c.knob[4] = 0.3f;  // B: pitch-shifted bursts
  const auto out = host::RunEffect(fx, host::Sine(220.0f, 0.3f, 10.0f), c);
  // The 220 Hz input is missing for a good part of the time.
  int gone = 0;
  for (int i = 0; i < 80; ++i) gone += Tone(out.left, 220.0f, 1 + 0.1 * i, 1.1 + 0.1 * i) < 0.1f;
  CHECK(gone > 20);
  CHECK(gone < 80);
}

// Freeze: the guitar stops, the texture doesn't, for as long as you hold.
TEST(glitch_hold_freezes_the_moment) {
  for (int m : {0, 1, 2, 3, 4, 5, 12, 13, 15, 16}) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    auto c = Panel(m < 9 ? Toggle::Up : Toggle::Down, Toggle(m / 3 % 3), Toggle(m % 3));
    c.knob[0] = 1.0f;
    host::Audio in = host::Pluck(0.5f);
    in.left.resize(size_t(12 * kSr), 0.0f);
    in.right.resize(in.left.size(), 0.0f);
    const auto out = Play(fx, in, c, {}, [](double t, fx::Controls& k) {
      k.fs1_held = t > 3.0;
    });
    const float level = RmsOf(out.left, 9.0, 12.0) + RmsOf(out.right, 9.0, 12.0);
    CHECK_MSG(level > 0.005f, "mode " + std::to_string(m) + " froze to " + std::to_string(level));
  }
}

TEST(glitch_looper_repeats_what_was_recorded) {
  fx::glitch::Effect fx;
  fx.Init(kSr);
  host::Audio in = host::Pluck(0.5f);
  for (size_t i = size_t(2.0 * kSr); i < in.frames(); ++i) in.left[i] = in.right[i] = 0.0f;
  in.left.resize(size_t(9 * kSr), 0.0f);
  in.right.resize(in.left.size(), 0.0f);
  const auto out = Play(fx, in, Loop(), {0.5, 2.0}, kNothing);
  CHECK(fx.Looper().state() == Blooper::State::kPlaying);
  CHECK_NEAR(fx.Looper().LoopSeconds(), 1.5f, 0.003f);
  // Two passes of the loop, a loop length apart, are identical.
  const size_t len = 2 * size_t(std::lround(fx.Looper().LoopSeconds() * 24000));
  float diff = 0;
  for (size_t i = size_t(3.0 * kSr); i < size_t(6.0 * kSr); ++i)
    diff = std::fmax(diff, std::fabs(out.left[i] - out.left[i + len]));
  CHECK(RmsOf(out.left, 3.0, 6.0) > 0.03f);
  CHECK(diff < 1e-4f);
}

TEST(glitch_looper_closes_itself_when_the_tape_is_full) {
  fx::glitch::Effect fx;
  fx.Init(kSr);
  Play(fx, host::Sine(220.0f, 0.3f, 7.0f), Loop(), {0.1}, kNothing);
  CHECK(fx.Looper().state() == Blooper::State::kPlaying);
  CHECK(fx.Looper().LoopSeconds() > 4.9f);
}

TEST(glitch_looper_stepped_speed_changes_octaves) {
  auto run = [](float k4) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    return Play(fx, Burst(440.0f, 1.3f, 5.0f), Loop(), {0.2, 1.2},
                [k4](double t, fx::Controls& k) { if (t > 1.5) k.knob[3] = k4; });
  };
  const auto fast = run(0.7f), slow = run(0.33f), back = run(0.0f);
  CHECK(Tone(fast.left, 880.0f, 2.0, 4.5) > 0.2f);
  CHECK(Tone(fast.left, 440.0f, 2.0, 4.5) < 0.01f);
  CHECK(Tone(slow.left, 220.0f, 2.0, 4.5) > 0.2f);
  CHECK(Tone(back.left, 440.0f, 2.0, 4.5) > 0.2f);  // reversed: same pitch
}

// The Blooper trick: overdubbing with a modifier on makes it permanent.
TEST(glitch_looper_overdub_imprints_the_modifier) {
  fx::glitch::Effect fx;
  fx.Init(kSr);
  // Loop 1 s; half speed on at 2 s; overdub (playing nothing) for exactly
  // one pass from 3 s to 4 s; modifier off again at 4.5 s.
  const auto out = Play(fx, Burst(440.0f, 1.3f, 8.0f), Loop(), {0.2, 1.2, 3.0, 4.05},
                        [](double t, fx::Controls& k) {
                          if (t > 2.0 && t < 4.5) k.knob[3] = 0.33f;
                        });
  CHECK(fx.Looper().state() == Blooper::State::kPlaying);
  CHECK(Tone(out.left, 220.0f, 5.0, 7.8) > 0.2f);
  CHECK(Tone(out.left, 440.0f, 5.0, 7.8) < 0.05f);
}

TEST(glitch_looper_layers_fade_only_while_overdubbing) {
  auto run = [](bool overdub) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    auto c = Loop();
    c.knob[1] = 0.3f;
    std::vector<double> presses = {0.2, 1.2};
    if (overdub) presses.push_back(2.0);
    const auto out = Play(fx, Burst(440.0f, 1.3f, 9.0f), c, presses, kNothing);
    return Tone(out.left, 440.0f, 7.0, 8.8);
  };
  CHECK_NEAR(run(false), 0.3f, 0.01f);
  CHECK(run(true) < 0.03f);
}

// Second modifiers: the trimmer shortens the period, the dropper leaves
// holes, the stutter repeats a slice.
TEST(glitch_looper_second_modifiers) {
  auto run = [](Toggle mod, float k5) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    host::Audio in = host::Pluck(0.5f);
    for (size_t i = size_t(2.1 * kSr); i < in.frames(); ++i) in.left[i] = in.right[i] = 0.0f;
    in.left.resize(size_t(8 * kSr), 0.0f);
    in.right.resize(in.left.size(), 0.0f);
    return Play(fx, in, Loop(Toggle::Up, mod), {0.0, 2.0},
                [k5](double t, fx::Controls& k) { if (t > 3.0) k.knob[4] = k5; });
  };
  // How different is the sound from itself, `lag` seconds later?
  auto period_error = [](const host::Audio& a, double lag) {
    double d = 0, e = 0;
    const size_t n = size_t(std::lround(lag * 24000)) * 2;
    for (size_t i = size_t(5.0 * kSr); i < size_t(7.0 * kSr); ++i) {
      d += std::pow(a.left[i] - a.left[i + n], 2);
      e += std::pow(a.left[i], 2);
    }
    return d / e;
  };
  CHECK(period_error(run(Toggle::Down, 0.5f), 0.5) > 0.5);   // off
  CHECK(period_error(run(Toggle::Down, 0.75f), 0.5) < 0.01);  // trimmed to a quarter
  CHECK(period_error(run(Toggle::Up, 0.75f), 0.25) < 0.02);  // stutters 1/8
  const auto drops = run(Toggle::Middle, 0.8f);
  int holes = 0;
  for (int i = 0; i < 80; ++i) holes += RmsOf(drops.left, 4 + i * 0.025, 4.025 + i * 0.025) < 1e-3f;
  CHECK(holes > 10);
  CHECK(holes < 75);
}

TEST(glitch_looper_hold_erases) {
  fx::glitch::Effect fx;
  fx.Init(kSr);
  const auto out = Play(fx, Burst(440.0f, 1.3f, 5.0f), Loop(), {0.2, 1.2, 2.0},
                        [](double t, fx::Controls& k) { k.fs1_held = t > 2.0 && t < 3.0; });
  CHECK(fx.Looper().state() == Blooper::State::kEmpty);
  CHECK(RmsOf(out.left, 3.0, 5.0) < 1e-5f);
}

// Splices are crossfaded: with a low sine as input, any click would show up
// as energy where there is none otherwise. Third differences are a crude
// but effective high-pass.
TEST(glitch_splices_do_not_click) {
  auto worst = [](const host::Audio& a, double from) {
    float m = 0;
    for (size_t i = size_t(from * kSr) + 3; i < a.frames(); ++i)
      m = std::fmax(m, std::fabs(a.left[i] - 3 * a.left[i - 1] + 3 * a.left[i - 2] - a.left[i - 3]));
    return m;
  };
  const auto in = host::Sine(110.0f, 0.3f, 6.0f);
  for (int m = 0; m < 18; ++m) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    auto c = Panel(m < 9 ? Toggle::Up : Toggle::Down, Toggle(m / 3 % 3), Toggle(m % 3));
    c.knob[0] = 1.0f;
    const auto out = Play(fx, in, c, {}, [](double t, fx::Controls& k) {
      k.fs1_held = t > 3.0 && t < 4.5;  // freeze and thaw as well
    });
    CHECK_MSG(worst(out, 0.2) < 0.004f, "mode " + std::to_string(m) + " " +
                                            std::to_string(worst(out, 0.2)));
  }
  // The looper, with every modifier moved around during an overdub.
  for (int m = 0; m < 9; ++m) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    const auto out = Play(fx, in, Loop(Toggle(m / 3), Toggle(m % 3)), {0.3, 1.9, 3.0, 4.2},
                          [](double t, fx::Controls& k) {
                            if (t > 2.2) k.knob[3] = 0.3f;
                            if (t > 2.6) k.knob[4] = 0.7f;
                            if (t > 5.0) k.knob[3] = k.knob[4] = 0.5f;
                          });
    CHECK_MSG(worst(out, 0.2) < 0.008f, "looper " + std::to_string(m) + " " +
                                            std::to_string(worst(out, 0.2)));
  }
}

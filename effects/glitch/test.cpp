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
const auto kNothing = [](double, fx::Controls&) {};
}  // namespace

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

// Where short bursts start in a recording, in seconds.
static std::vector<double> Bursts(const std::vector<float>& x, double from_s) {
  std::vector<double> at;
  float env = 0;
  double last = -1;
  for (size_t i = size_t(from_s * kSr); i < x.size(); ++i) {
    env = std::fmax(std::fabs(x[i]), env * 0.998f);
    const double t = double(i) / kSr;
    if (env > 0.02f && t - last > 0.05) at.push_back(t);
    if (env > 0.02f) last = t;
  }
  return at;
}
// One short beep in, one sampler running: it must come back exactly once
// per beat. (The loops used to be a crossfade too short and drifted.)
TEST(glitch_mosaic_loops_stay_on_the_beat) {
  struct Case { float knob3; double want; };
  // Tap 0.6 s, then choose a division with Knob 3 (or leave it alone).
  for (const Case k : {Case{0.5f, 0.6}, Case{0.25f, 1.2}, Case{0.58f, 0.3}, Case{0.75f, 0.15}}) {
    fx::glitch::Effect fx;
    fx.Init(kSr);
    auto c = Panel(Toggle::Up, Toggle::Up, Toggle::Up);
    c.knob[0] = 1.0f;
    c.knob[1] = 0.8f;
    c.knob[3] = 0.0f;  // one sampler, normal speed
    c.knob[4] = 0.08f;
    c.knob[2] = 0.42f;
    host::Audio in = host::Silence(8.0f);
    for (int i = 0; i < 1440; ++i)
      in.left[96000 + i] = in.right[96000 + i] =
          0.4f * std::sin(0.13f * float(i)) * std::sin(3.14159265f * float(i) / 1440.0f);
    const auto out = Play(fx, in, c, {0.2, 0.8}, [&](double t, fx::Controls& p) {
      if (t > 1.0 && k.want != 0.6) p.knob[2] = k.knob3;
    });
    const auto at = Bursts(out.left, 1.0);
    CHECK_MSG(at.size() >= 3, "beat " + std::to_string(k.want) + ": " +
                                  std::to_string(at.size()) + " repeats");
    for (size_t i = 1; i < std::min<size_t>(at.size(), 4); ++i)
      CHECK_NEAR(at[i] - at[i - 1], k.want, 0.004);
  }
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
}

// Crackle: splices in a ringing chord. A pure sine with long fades hides
// them, so use a chord of low partials and look above it: 3 kHz up, where
// this input has nothing. Glide passes smoothly through 1x here, which
// used to tick.
TEST(glitch_chords_do_not_crackle) {
  host::Audio in = host::Silence(6.0f);
  for (float hz : {82.4f, 123.5f, 164.8f, 246.9f, 329.6f})
    for (size_t i = 0; i < in.frames(); ++i)
      in.left[i] = in.right[i] += 0.09f * std::sin(6.2831853f * hz * float(i) / kSr);
  for (size_t i = 0; i < 2400; ++i) in.left[i] = in.right[i] *= float(i) / 2400.0f;
  for (int m = 0; m < 18; ++m)
    for (float v : {0.1f, 0.3f, 0.5f}) {
      if (m == 13 || m == 16 || m == 17) continue;  // feed back shifted copies
      fx::glitch::Effect fx;
      fx.Init(kSr);
      auto c = Panel(m < 9 ? Toggle::Up : Toggle::Down, Toggle(m / 3 % 3), Toggle(m % 3));
      c.knob[0] = 1.0f;
      c.knob[4] = v;
      const auto out = host::RunEffect(fx, in, c);
      // Four one-pole high-passes at 3 kHz.
      fx::OnePoleLowpass lp[4];
      for (auto& f : lp) f.SetCutoff(3000.0f, kSr);
      float worst = 0;
      for (size_t i = 0; i < out.frames(); ++i) {
        float x = out.left[i];
        for (auto& f : lp) x -= f.Process(x);
        if (i > 12000) worst = std::fmax(worst, std::fabs(x));
      }
      CHECK_MSG(worst < 0.008f, "mode " + std::to_string(m) + " variation " +
                                    std::to_string(v) + ": " + std::to_string(worst));
    }
}

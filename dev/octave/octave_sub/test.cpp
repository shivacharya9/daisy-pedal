#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "dev/octave/octave_sub/effect.h"
#include "dev/octave/octave_terrarium/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;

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

// Octaves only, flat EQ, no sub high-pass.
fx::Controls Wet(float down, float up, Toggle version, float gate = 0.5f) {
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = down;
  c.knob[2] = up;
  c.knob[3] = 0.0f;
  c.knob[4] = gate;
  c.knob[5] = 0.0f;
  c.toggle[0] = Toggle::Down;
  c.toggle[2] = version;
  return c;
}
}  // namespace

// A sine of a guitar-like level comes out an octave down and up in every
// version (C compresses, so its sub is a little quieter).
TEST(octave_sub_shifts_sines_down_and_up) {
  for (Toggle v : {Toggle::Up, Toggle::Middle, Toggle::Down})
    for (float hz : {82.41f, 110.0f, 220.0f, 440.0f, 800.0f}) {
      const auto in = host::Sine(hz, 0.2f, 1.5f);
      fx::octave_sub::Effect fx;
      fx.Init(kSr);
      const auto down = host::RunEffect(fx, in, Wet(0.5f, 0.0f, v));
      fx.Init(kSr);
      const auto up = host::RunEffect(fx, in, Wet(0.0f, 0.5f, v));
      const std::string tag = " at " + std::to_string(int(hz)) + " Hz, T3 " + std::to_string(int(v));
      const float d = Level(down, hz / 2, 24000, 72000), u = Level(up, hz * 2, 24000, 72000);
      CHECK_MSG(d > 0.06f && d < 0.2f, "sub level " + std::to_string(d) + tag);
      CHECK_MSG(u > 0.07f && u < 0.22f, "up level " + std::to_string(u) + tag);
    }
}

// [1] The fine bass bank: 1.5x the Terrarium's band density below 200 Hz,
// handing over below 300 Hz.
TEST(octave_sub_fine_bass_bank) {
  fx::octave_sub::Effect fx;
  fx.Init(kSr);
  const int n = fx.FineBandCount();
  CHECK_MSG(n >= 28 && n <= 36, std::to_string(n) + " fine bands");
  CHECK(fx.FineHz(n - 1) < 300.0f);
  for (int i = 1; i < n && fx.FineHz(i) < 200.0f; ++i) {
    const float spacing = fx.FineHz(i) - fx.FineHz(i - 1);
    CHECK_MSG(spacing < 0.72f * fx::octave_sub::Effect::MainSpacingHz(fx.FineHz(i)),
              std::to_string(spacing) + " Hz at " + std::to_string(fx.FineHz(i)));
  }
}

// A low E power chord stays polyphonic: both E1 and B1 come out.
TEST(octave_sub_power_chord_is_polyphonic) {
  for (Toggle v : {Toggle::Up, Toggle::Middle, Toggle::Down}) {
    fx::octave_sub::Effect fx;
    fx.Init(kSr);
    const auto out =
        host::RunEffect(fx, Chord({82.41f, 123.47f, 164.81f}, 0.1f, 2.0f), Wet(0.5f, 0.0f, v));
    const float e1 = Level(out, 41.2f, 48000, 96000), b1 = Level(out, 61.74f, 48000, 96000);
    CHECK_MSG(e1 > 0.03f && b1 > 0.03f, "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  }
}

// [1] Two partials 20 Hz apart (G2's 2nd harmonic and a flat B2's
// fundamental region): less of the stray tone between their subs than
// the Terrarium makes, thanks to the narrower bands.
TEST(octave_sub_separates_close_low_partials) {
  const auto in = Chord({196.0f, 216.0f}, 0.15f, 2.0f);
  fx::octave_terrarium::Effect ref;
  ref.Init(kSr);
  fx::Controls rc;
  rc.knob[0] = rc.knob[2] = rc.knob[3] = rc.knob[5] = 0.0f;
  rc.knob[1] = 0.5f;
  rc.toggle[0] = Toggle::Down;
  const auto r = host::RunEffect(ref, in, rc);
  fx::octave_sub::Effect fx;
  fx.Init(kSr);
  const auto o = host::RunEffect(fx, in, Wet(0.5f, 0.0f, Toggle::Up, 0.0f));
  // Intermodulation lands at 98 +/- k * 10 Hz; the wanted subs are 98 and 108.
  auto stray = [](const host::Audio& a) {
    return Level(a, 88.0f, 48000, 96000) + Level(a, 118.0f, 48000, 96000);
  };
  CHECK_MSG(stray(o) < 0.8f * stray(r), std::to_string(stray(o)) + " vs " + std::to_string(stray(r)));
}

// [3] The band gate: on quiet noise (a hum- and hiss-like floor at
// -60 dBFS) the sub is far quieter with the gate at noon than off.
TEST(octave_sub_gate_removes_sub_hiss) {
  const auto in = host::Noise(0.001f, 1.5f);
  float rms[2];
  for (int gate = 0; gate < 2; ++gate) {
    fx::octave_sub::Effect fx;
    fx.Init(kSr);
    const auto o = host::RunEffect(fx, in, Wet(0.5f, 0.0f, Toggle::Up, gate ? 0.5f : 0.0f));
    double e = 0;
    for (size_t i = 24000; i < o.frames(); ++i) e += o.left[i] * o.left[i];
    rms[gate] = float(std::sqrt(e / (o.frames() - 24000)));
  }
  CHECK_MSG(rms[1] < 0.1f * rms[0], std::to_string(rms[1]) + " vs " + std::to_string(rms[0]));
}

// [4] B: on a plucked A2 (110 Hz with harmonics, sharp attack, cut after
// 1 s) the sub speaks sooner and stops sooner than in A.
TEST(octave_sub_b_follows_the_note) {
  host::Audio in = host::Silence(2.0f);
  const size_t on = 24000, off = 72000;
  for (size_t i = on; i < off; ++i) {
    const double t = double(i - on) / kSr;
    float s = 0;
    for (int k = 1; k <= 6; ++k) s += float(std::sin(2 * M_PI * 110.0 * k * t) / k * std::exp(-t * k));
    in.left[i] = in.right[i] = 0.15f * s;
  }
  float on_ms[2], tail_ms[2];
  for (int b = 0; b < 2; ++b) {
    fx::octave_sub::Effect fx;
    fx.Init(kSr);
    const auto o = host::RunEffect(fx, in, Wet(0.5f, 0.0f, b ? Toggle::Middle : Toggle::Up));
    // 10 ms RMS envelope.
    std::vector<float> env(o.frames(), 0.0f);
    double acc = 0;
    for (size_t i = 0; i < o.frames(); ++i) {
      acc += o.left[i] * o.left[i];
      if (i >= 480) acc -= o.left[i - 480] * o.left[i - 480];
      env[i] = float(std::sqrt(std::fmax(acc, 0.0) / 480));
    }
    float peak = 0;
    for (size_t i = on; i < off; ++i) peak = std::fmax(peak, env[i]);
    size_t i = on;
    while (env[i] < 0.5f * peak) ++i;
    on_ms[b] = (i - on) / 48.0f;
    const float ref = env[off - 1];
    i = off;
    while (i + 1 < o.frames() && env[i] > 0.1f * ref) ++i;
    tail_ms[b] = (i - off) / 48.0f;
  }
  CHECK_MSG(on_ms[1] < on_ms[0] - 5.0f, std::to_string(on_ms[1]) + " vs " + std::to_string(on_ms[0]) + " ms");
  CHECK_MSG(tail_ms[1] < tail_ms[0] - 5.0f, std::to_string(tail_ms[1]) + " vs " + std::to_string(tail_ms[0]) + " ms");
}

// [5] C: notes 12 dB apart in level come out closer together than in B.
TEST(octave_sub_c_compresses) {
  float spread[2];
  for (int c = 0; c < 2; ++c) {
    float lv[2];
    for (int loud = 0; loud < 2; ++loud) {
      fx::octave_sub::Effect fx;
      fx.Init(kSr);
      const auto o = host::RunEffect(fx, host::Sine(196.0f, loud ? 0.4f : 0.1f, 1.5f),
                                     Wet(0.5f, 0.0f, c ? Toggle::Down : Toggle::Middle));
      lv[loud] = Level(o, 98.0f, 24000, 72000);
    }
    spread[c] = 20.0f * std::log10(lv[1] / lv[0]);
  }
  CHECK_MSG(spread[0] > 11.0f, "B spread " + std::to_string(spread[0]) + " dB");
  CHECK_MSG(spread[1] < spread[0] - 4.0f, "C spread " + std::to_string(spread[1]) + " dB");
}

// [5] C's tube adds a 2nd harmonic (even: from the asymmetry) to a loud sub.
TEST(octave_sub_c_tube_adds_even_harmonics) {
  float h2[2];
  for (int c = 0; c < 2; ++c) {
    fx::octave_sub::Effect fx;
    fx.Init(kSr);
    const auto o = host::RunEffect(fx, host::Sine(330.0f, 0.4f, 1.5f),
                                   Wet(0.5f, 0.0f, c ? Toggle::Down : Toggle::Middle));
    h2[c] = Level(o, 330.0f, 24000, 72000) / Level(o, 165.0f, 24000, 72000);
  }
  CHECK_MSG(h2[1] > 2.0f * h2[0] && h2[1] > 0.01f, std::to_string(h2[1]) + " vs " + std::to_string(h2[0]));
}

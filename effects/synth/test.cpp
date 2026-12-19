// Tests for the synth. The generic safety tests (clipping, NaN, silence,
// clicks, CPU) run on it automatically; these check that it is a synth.
#include <cmath>

#include "check.h"
#include "effects/synth/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;

// Level of one frequency (Hann-windowed DFT bin) in left[from, to).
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

host::Audio Tones(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

// Synth only, filter wide open and flat, no envelope, no swell.
fx::Controls Open(Toggle wave = Toggle::Up, Toggle octave = Toggle::Middle) {
  fx::Controls c;
  c.knob[0] = 0.0f;   // no dry
  c.knob[1] = 0.5f;   // synth at unity
  c.knob[2] = 1.0f;   // cutoff 6 kHz
  c.knob[3] = 0.25f;  // Q ~0.9
  c.knob[4] = 0.0f;
  c.knob[5] = 0.0f;
  c.toggle[0] = wave;
  c.toggle[1] = octave;
  c.toggle[2] = Toggle::Up;
  return c;
}

float Db(float a, float b) { return 20.0f * std::log10((a + 1e-12f) / (b + 1e-12f)); }
}  // namespace

TEST(synth_sine_becomes_a_sawtooth) {
  // A pure 220 Hz sine has no harmonics; the saw adds 2x, 3x, 4x at about
  // 1/k of the fundamental (-6, -9.5, -12 dB).
  fx::synth::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Tones({220.0f}, 0.3f, 1.5f), Open());
  const size_t a = 24000, b = 72000;
  const float f1 = Level(out, 220, a, b);
  CHECK(f1 > 0.02f);
  CHECK(std::fabs(Db(Level(out, 440, a, b), f1) + 6.0f) < 2.5f);
  CHECK(std::fabs(Db(Level(out, 660, a, b), f1) + 9.5f) < 2.5f);
  CHECK(std::fabs(Db(Level(out, 880, a, b), f1) + 12.0f) < 3.0f);
}

TEST(synth_square_has_odd_harmonics_only) {
  fx::synth::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Tones({220.0f}, 0.3f, 1.5f), Open(Toggle::Middle));
  const size_t a = 24000, b = 72000;
  const float f1 = Level(out, 220, a, b);
  CHECK(std::fabs(Db(Level(out, 660, a, b), f1) + 9.5f) < 2.5f);
  CHECK(Db(Level(out, 440, a, b), f1) < -30.0f);
}

TEST(synth_octave_toggle_moves_the_pitch) {
  for (Toggle t : {Toggle::Up, Toggle::Down}) {
    fx::synth::Effect fx;
    fx.Init(kSr);
    const auto out = host::RunEffect(fx, Tones({220.0f}, 0.3f, 1.5f), Open(Toggle::Middle, t));
    const size_t a = 24000, b = 72000;
    const float target = t == Toggle::Up ? 440.0f : 110.0f;
    CHECK(Level(out, target, a, b) > 0.02f);
    if (t == Toggle::Up) CHECK(Db(Level(out, 220, a, b), Level(out, 440, a, b)) < -30.0f);
  }
}

TEST(synth_chord_makes_no_intermodulation) {
  // A major third (220 + 277.2 Hz). A distortion would make the difference
  // tone at 57.2 Hz and sum tones; per-band synthesis makes only each
  // note's own harmonics.
  fx::synth::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, Tones({220.0f, 277.2f}, 0.2f, 1.5f), Open());
  const size_t a = 24000, b = 72000;
  const float note = std::fmin(Level(out, 220, a, b), Level(out, 277.2f, a, b));
  CHECK(note > 0.01f);
  CHECK(Db(Level(out, 57.2f, a, b), note) < -30.0f);
  CHECK(Db(Level(out, 497.2f, a, b), note) < -25.0f);
}

TEST(synth_freeze_holds_the_chord_after_the_input_stops) {
  fx::synth::Effect fx;
  fx.Init(kSr);
  host::Audio in = Tones({220.0f}, 0.3f, 2.0f);
  for (size_t i = 48000; i < in.frames(); ++i) in.left[i] = in.right[i] = 0.0f;
  auto automate = [](double t, fx::Controls& c) { c.fs1_held = t > 0.6; };
  const auto out = host::RunEffect(fx, in, Open(), 48, automate);
  // One second after the input stopped, the pad still sounds at 220 Hz.
  CHECK(Level(out, 220, 72000, 96000) > 0.3f * Level(out, 220, 24000, 48000));
  // Without freeze it's silent.
  fx::synth::Effect fx2;
  fx2.Init(kSr);
  const auto out2 = host::RunEffect(fx2, in, Open());
  CHECK(Level(out2, 220, 72000, 96000) < 1e-3f);
}

TEST(synth_envelope_opens_the_filter) {
  // Low cutoff, full envelope: a loud note is brighter than a quiet one
  // (after the sustain compressor evens out their levels).
  auto brightness = [](float amp) {
    fx::synth::Effect fx;
    fx.Init(kSr);
    fx::Controls c = Open();
    c.knob[2] = 0.2f;  // ~190 Hz
    c.knob[4] = 1.0f;
    const auto out = host::RunEffect(fx, Tones({110.0f}, amp, 1.0f), c);
    return Db(Level(out, 880, 24000, 48000), Level(out, 110, 24000, 48000));
  };
  CHECK(brightness(0.4f) > brightness(0.02f) + 12.0f);
}

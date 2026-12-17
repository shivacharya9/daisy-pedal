#include <cmath>
#include <cstdio>

#include "check.h"
#include "effects/harmtrem_modern/effect.h"
#include "harmtrem_check.h"
#include "runner.h"

using namespace harmtrem_check;

namespace {
float ToneLevelDb(float hz, fx::Controls c) {
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  const auto out = host::RunEffect(fx, host::Sine(hz, 0.1f, 1.0f), c);
  return 20.0f * std::log10(Envelope(out.left, hz, 24000)[0] / 0.1f);
}
}  // namespace

TEST(harmtrem_modern_flat_at_zero_depth) {
  // Linkwitz-Riley: low + high adds back to the input level everywhere,
  // including right at the crossover (474 Hz at noon).
  fx::Controls c;
  c.knob[1] = 0.0f;
  c.knob[5] = 0.0f;
  for (float hz : {80.0f, 300.0f, 474.0f, 800.0f, 3000.0f})
    CHECK_NEAR(ToneLevelDb(hz, c), 0.0f, 0.2f);
}

TEST(harmtrem_modern_bands_move_in_opposite_phase) {
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 1.0f;
  c.knob[5] = 0.0f;
  const auto out = host::RunEffect(fx, TwoTones(3.0f), c);
  const auto lo = Envelope(out.left, kLowHz, 24000);
  const auto hi = Envelope(out.left, kHighHz, 24000);
  CHECK(Correlation(lo, hi) < -0.9f);
  CHECK(SwingDb(lo) > 20.0f);
  // Equal power: lo^2 + hi^2 stays put (within 0.5 dB) while each swings.
  std::vector<float> power(lo.size());
  for (size_t i = 0; i < lo.size(); ++i) power[i] = std::sqrt(lo[i] * lo[i] + hi[i] * hi[i]);
  CHECK(SwingDb(power) < 0.5f);
}

TEST(harmtrem_modern_character_adds_moving_notch) {
  // A tone at the crossover: with Character at 0 the two bands add in
  // phase and its level barely moves; at 1 the treble band is phase-
  // rotated there, so they partly cancel each time the gains cross. The
  // vintage model measures 1.8 dB of swing at its 304 Hz centre here.
  auto swing = [](float character) {
    fx::harmtrem_modern::Effect fx;
    fx.Init(48000.0f);
    fx::Controls c;
    c.knob[0] = 0.3f;
    c.knob[1] = 0.6f;
    c.knob[5] = character;
    const auto out = host::RunEffect(fx, host::Sine(474.0f, 0.2f, 3.0f), c);
    return SwingDb(Envelope(out.left, 474.0f, 24000));
  };
  CHECK(swing(0.0f) < 3.0f);
  std::printf("    notch swing %.1f dB vs %.1f dB\n", swing(1.0f), swing(0.0f));
  CHECK(swing(1.0f) > swing(0.0f) + 1.0f);
}

TEST(harmtrem_modern_character_scoops_low_mids) {
  // Depth 0, Character 1: a -5.5 dB bell at the crossover, deepened by the
  // treble band's phase rotation there (the vintage circuit's 300 Hz dip
  // is about -8 dB). Two octaves up it is nearly gone.
  fx::Controls c;
  c.knob[1] = 0.0f;
  c.knob[5] = 1.0f;
  const float at_xover = ToneLevelDb(474.0f, c);
  std::printf("    scoop at crossover %.1f dB\n", at_xover);
  CHECK(at_xover < -6.0f && at_xover > -14.0f);
  CHECK(ToneLevelDb(3000.0f, c) > -1.0f);
}

TEST(harmtrem_modern_character_bass_swings_deeper) {
  // Like the brownface (imperfect LFO inverter): at Character 1 the
  // treble's dips are shallower than the bass's.
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 0.7f;
  c.knob[5] = 1.0f;
  const auto out = host::RunEffect(fx, TwoTones(3.0f), c);
  CHECK(SwingDb(Envelope(out.left, kLowHz, 24000)) >
        SwingDb(Envelope(out.left, kHighHz, 24000)) + 3.0f);
}

TEST(harmtrem_modern_three_bands_rotate) {
  // Low (100 Hz), mid (474 Hz) and high (3 kHz) tones, 3-band mode: each
  // pair of envelopes is 120 degrees apart, so correlation cos(120) = -0.5.
  host::Audio in = TwoTones(4.0f, 0.15f);
  for (size_t i = 0; i < in.frames(); ++i)
    in.left[i] += 0.15f * std::sin(fx::kTwoPi * 474.0f * float(i) / 48000.0f);
  in.right = in.left;
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 0.5f;
  c.knob[5] = 0.0f;
  c.toggle[2] = fx::Toggle::Middle;
  const auto out = host::RunEffect(fx, in, c);
  const auto lo = Envelope(out.left, kLowHz, 48000);
  const auto mid = Envelope(out.left, 474.0f, 48000);
  const auto hi = Envelope(out.left, kHighHz, 48000);
  CHECK_NEAR(Correlation(lo, mid), -0.5f, 0.2f);
  CHECK_NEAR(Correlation(mid, hi), -0.5f, 0.2f);
  CHECK_NEAR(Correlation(lo, hi), -0.5f, 0.2f);
}

TEST(harmtrem_modern_three_band_flat_at_zero_depth) {
  fx::Controls c;
  c.knob[1] = 0.0f;
  c.knob[5] = 0.0f;
  c.toggle[2] = fx::Toggle::Middle;
  for (float hz : {80.0f, 237.0f, 474.0f, 948.0f, 3000.0f})
    CHECK_NEAR(ToneLevelDb(hz, c), 0.0f, 0.2f);
}

TEST(harmtrem_modern_tap_division_triplet) {
  // Taps every 0.6 s, triplet division -> 5 Hz.
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.0f;
  c.knob[1] = 1.0f;
  c.knob[4] = 0.5f;
  c.toggle[0] = fx::Toggle::Down;
  const auto out = host::RunEffect(fx, TwoTones(5.0f), c, 48, [](double t, fx::Controls& cb) {
    cb.fs1_pressed = (t < 2.0 && std::fmod(t, 0.6) < 0.001);
  });
  const auto lo = Envelope(out.left, kLowHz, 48000 * 3);  // last 2 s
  float mn = 1e9f, mx = 0;
  for (float v : lo) mn = std::fmin(mn, v), mx = std::fmax(mx, v);
  int peaks = 0;
  bool high = false;
  for (float v : lo) {
    if (!high && v > mn + 0.8f * (mx - mn)) ++peaks, high = true;
    if (high && v < mn + 0.3f * (mx - mn)) high = false;
  }
  CHECK_NEAR(peaks, 10, 1);
}

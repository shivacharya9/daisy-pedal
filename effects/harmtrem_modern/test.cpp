#include <cmath>
#include <cstdio>

#include "check.h"
#include "effects/harmtrem_modern/effect.h"
#include "harmtrem_check.h"
#include "runner.h"

using namespace harmtrem_check;
using fx::Toggle;

namespace {
// Modern voicing (Toggle 1 middle), Softness 0: the plain design.
fx::Controls Plain() {
  fx::Controls c;
  c.toggle[0] = Toggle::Middle;
  c.toggle[1] = Toggle::Middle;  // our style
  c.toggle[2] = Toggle::Up;      // 2 bands, mono
  c.knob[0] = 0.5f;  // level 0 dB
  c.knob[2] = 0.0f;  // sine
  c.knob[3] = 0.0f;  // bass and treble 180 degrees apart
  c.knob[5] = 0.0f;
  return c;
}

float ToneLevelDb(float hz, fx::Controls c) {
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx.SetSteadyAmount(0.0f);  // look at the bands without the loudness correction
  const auto out = host::RunEffect(fx, host::Sine(hz, 0.1f, 1.0f), c);
  return 20.0f * std::log10(Envelope(out.left, hz, 24000)[0] / 0.1f);
}

host::Audio RunTwoTones(fx::Controls c, float seconds = 3.0f, float steady = 0.0f) {
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx.SetSteadyAmount(steady);  // 0: look at the bands without the loudness correction
  return host::RunEffect(fx, TwoTones(seconds), c);
}

float MinDb(const std::vector<float>& e) {
  float m = 1e9f;
  for (float v : e) m = std::fmin(m, v);
  return 20.0f * std::log10(std::fmax(m, 1e-6f));
}
float MaxDb(const std::vector<float>& e) {
  float m = 0.0f;
  for (float v : e) m = std::fmax(m, v);
  return 20.0f * std::log10(m);
}
}  // namespace

TEST(harmtrem_modern_flat_at_zero_depth) {
  // Linkwitz-Riley: low + high adds back to the input level everywhere,
  // including right at the crossover (474 Hz at noon).
  fx::Controls c = Plain();
  c.knob[1] = 0.0f;
  for (float hz : {80.0f, 300.0f, 474.0f, 800.0f, 3000.0f})
    CHECK_NEAR(ToneLevelDb(hz, c), 0.0f, 0.2f);
}

TEST(harmtrem_modern_bands_move_in_opposite_phase) {
  fx::Controls c = Plain();
  c.knob[4] = 0.3f;
  c.knob[1] = 1.0f;
  const auto out = RunTwoTones(c);
  const auto lo = Envelope(out.left, kLowHz, 24000);
  const auto hi = Envelope(out.left, kHighHz, 24000);
  CHECK(Correlation(lo, hi) < -0.9f);
  CHECK(SwingDb(lo) > 20.0f);
  // Equal power: lo^2 + hi^2 stays put (within 0.5 dB) while each swings.
  std::vector<float> power(lo.size());
  for (size_t i = 0; i < lo.size(); ++i) power[i] = std::sqrt(lo[i] * lo[i] + hi[i] * hi[i]);
  CHECK(SwingDb(power) < 0.5f);
}

TEST(harmtrem_modern_warm_voicing_adds_moving_notch) {
  // A tone at the crossover: in the modern voicing the two bands add in
  // phase and its level barely moves; in the warm voicing the treble band
  // is phase-rotated there, so they partly cancel each time the gains
  // cross. The vintage model measures 1.8 dB of swing at its 304 Hz
  // centre with these settings. (The warm voicing's Character of 0.8
  // rotates less, so its notch is small; the warmer one has the full
  // rotation.)
  auto swing = [](Toggle voicing) {
    fx::harmtrem_modern::Effect fx;
    fx.Init(48000.0f);
  fx.SetSteadyAmount(0.0f);  // look at the bands without the loudness correction
    fx::Controls c = Plain();
    c.knob[4] = 0.3f;
    c.knob[1] = 0.6f;
    c.toggle[0] = voicing;
    // At each voicing's crossover: 474 Hz modern, 300 Hz warm/warmer.
    const float hz = voicing == Toggle::Middle ? 474.0f : 300.0f;
    const auto out = host::RunEffect(fx, host::Sine(hz, 0.2f, 3.0f), c);
    return SwingDb(Envelope(out.left, hz, 24000));
  };
  const float modern = swing(Toggle::Middle), warm = swing(Toggle::Up),
              warmer = swing(Toggle::Down);
  std::printf("    notch swing: warmer %.1f, warm %.1f, modern %.1f dB\n", warmer, warm, modern);
  CHECK(modern < 3.0f);
  CHECK(warmer > modern + 1.0f);
}

TEST(harmtrem_modern_warm_voicing_scoops_low_mids) {
  // Depth 0, warm voicing: a wide bell at the crossover, deepened by the
  // treble band's phase rotation there (the vintage circuit's 300 Hz dip
  // is about -8 dB). Two octaves up it is nearly gone.
  fx::Controls c = Plain();
  c.knob[1] = 0.0f;
  c.toggle[0] = Toggle::Up;
  const float at_xover = ToneLevelDb(300.0f, c);  // the warm crossover
  std::printf("    scoop at crossover %.1f dB\n", at_xover);
  CHECK(at_xover < -6.0f && at_xover > -14.0f);
  CHECK(ToneLevelDb(3000.0f, c) > -1.0f);
}

TEST(harmtrem_modern_warmer_voicings_tilt_the_swing_to_the_bass) {
  // Bass dips deeper than treble: a little in the warm voicing (like the
  // brownface's imperfect LFO inverter), more in the warmer one.
  auto bias = [](Toggle voicing) {
    fx::Controls c = Plain();
    c.knob[4] = 0.3f;
    c.knob[1] = 0.55f;  // short of cut-off, where dB swings saturate
    c.toggle[0] = voicing;
    const auto out = RunTwoTones(c);
    return SwingDb(Envelope(out.left, kLowHz, 24000)) -
           SwingDb(Envelope(out.left, kHighHz, 24000));
  };
  const float modern = bias(Toggle::Middle), warm = bias(Toggle::Up), warmer = bias(Toggle::Down);
  std::printf("    bass minus treble swing: modern %.1f, warm %.1f, warmer %.1f dB\n",
              modern, warm, warmer);
  CHECK(std::fabs(modern) < 1.0f);
  CHECK(warm > modern + 1.5f);
  CHECK(warmer > warm + 2.0f);
}

TEST(harmtrem_modern_softness_rounds_the_dips) {
  // Softness raises the bottom of each dip but leaves the peaks alone.
  auto run = [](float softness) {
    fx::Controls c = Plain();
    c.knob[4] = 0.3f;
    c.knob[1] = 1.0f;
    c.knob[5] = softness;
    return Envelope(RunTwoTones(c).left, kLowHz, 24000);
  };
  const auto hard = run(0.0f), soft = run(1.0f);
  std::printf("    low band dip: %.1f dB hard, %.1f dB soft\n", MinDb(hard), MinDb(soft));
  CHECK(MinDb(soft) > MinDb(hard) + 10.0f);
  CHECK_NEAR(MaxDb(soft), MaxDb(hard), 0.5f);
}

TEST(harmtrem_modern_half_steady_loudness_tames_perceived_wobble) {
  // Loudness proxy for the two tones, as the ear weights them at 70 phon
  // (100 Hz counts 12 dB less than 1 kHz, 3 kHz 3.5 dB more) with
  // Zwicker's power^0.3 per band. The pedal's always-on half-steady
  // correction should land between none and full.
  auto wobble = [](float steady) {
    fx::Controls c = Plain();
    c.knob[4] = 0.3f;
    c.knob[1] = 0.8f;
    const auto out = RunTwoTones(c, 4.0f, steady);
    const auto lo = Envelope(out.left, kLowHz, 48000);
    const auto hi = Envelope(out.left, kHighHz, 48000);
    std::vector<float> n(lo.size());
    const float wl = std::pow(10.0f, -1.2f), wh = std::pow(10.0f, 0.35f);
    for (size_t i = 0; i < lo.size(); ++i)
      n[i] = std::pow(wl * lo[i] * lo[i], 0.3f) + std::pow(wh * hi[i] * hi[i], 0.3f);
    return SwingDb(n);
  };
  const float none = wobble(0.0f), half = wobble(0.5f), full = wobble(1.0f);
  std::printf("    loudness wobble: none %.2f, half (the pedal) %.2f, full %.2f (proxy dB)\n",
              none, half, full);
  CHECK(full < none / 3.0f);
  CHECK(half < 0.7f * none && half > full);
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
  fx.SetSteadyAmount(0.0f);  // look at the bands without the loudness correction
  fx::Controls c = Plain();
  c.knob[4] = 0.3f;
  c.knob[1] = 0.5f;
  c.toggle[2] = Toggle::Down;
  const auto out = host::RunEffect(fx, in, c);
  const auto lo = Envelope(out.left, kLowHz, 48000);
  const auto mid = Envelope(out.left, 474.0f, 48000);
  const auto hi = Envelope(out.left, kHighHz, 48000);
  CHECK_NEAR(Correlation(lo, mid), -0.5f, 0.2f);
  CHECK_NEAR(Correlation(mid, hi), -0.5f, 0.2f);
  CHECK_NEAR(Correlation(lo, hi), -0.5f, 0.2f);
}

TEST(harmtrem_modern_three_band_flat_at_zero_depth) {
  fx::Controls c = Plain();
  c.knob[1] = 0.0f;
  c.toggle[2] = Toggle::Down;
  for (float hz : {80.0f, 237.0f, 474.0f, 948.0f, 3000.0f})
    CHECK_NEAR(ToneLevelDb(hz, c), 0.0f, 0.2f);
}

TEST(harmtrem_modern_stereo_swap_mirrors_the_sides) {
  fx::Controls c = Plain();
  c.knob[4] = 0.3f;
  c.knob[1] = 1.0f;
  c.toggle[2] = Toggle::Middle;
  const auto out = RunTwoTones(c);
  CHECK(Correlation(Envelope(out.left, kLowHz, 24000),
                    Envelope(out.right, kLowHz, 24000)) < -0.8f);
}

TEST(harmtrem_modern_hold_footswitch_for_triplet_taps) {
  // Taps every 0.6 s, then two 1.2 s holds: 1/4 -> 1/8 -> triplet, so the
  // rate becomes 3 x 1/0.6 = 5 Hz. The holds must not disturb the tempo.
  fx::harmtrem_modern::Effect fx;
  fx.Init(48000.0f);
  fx.SetSteadyAmount(0.0f);  // look at the bands without the loudness correction
  fx::Controls c = Plain();
  c.knob[4] = 0.0f;
  c.knob[1] = 1.0f;
  bool was_down = false;
  const auto out = host::RunEffect(fx, TwoTones(7.0f), c, 48, [&](double t, fx::Controls& cb) {
    bool down = (t < 2.0 && std::fmod(t, 0.6) < 0.05) || (t >= 2.2 && t < 3.4) ||
                (t >= 3.6 && t < 4.8);
    cb.fs1_held = down;
    cb.fs1_pressed = down && !was_down;
    was_down = down;
  });
  const auto lo = Envelope(out.left, kLowHz, 48000 * 5);  // last 2 s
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

TEST(harmtrem_modern_phase_knob_turns_into_plain_tremolo) {
  // Knob 4 fully right: both bands move together (an ordinary tremolo).
  // Halfway: 90 degrees apart, so the envelopes are uncorrelated.
  auto corr = [](float k4) {
    fx::Controls c = Plain();
    c.knob[4] = 0.3f;
    c.knob[1] = 0.8f;
    c.knob[3] = k4;
    const auto out = RunTwoTones(c);
    return Correlation(Envelope(out.left, kLowHz, 24000), Envelope(out.left, kHighHz, 24000));
  };
  const float plain = corr(1.0f), quarter = corr(0.5f);
  std::printf("    band correlation: 0 deg %.2f, 90 deg %.2f\n", plain, quarter);
  CHECK(plain > 0.9f);
  CHECK(std::fabs(quarter) < 0.3f);
}

TEST(harmtrem_modern_warm_treble_lfo_is_more_triangular) {
  // Warm voicing, Shape 0: the bass follows a sine, the treble leans a
  // quarter of the way to a triangle. A triangle spends less time near
  // its extremes, so the treble envelope spends less time in the top 10%
  // of its range than the same swing driven by a pure sine (the modern
  // voicing at Shape 0, with Depth set so the treble swing is equal:
  // warm treble swing = Depth x 1.4 x 0.85).
  auto near_top = [](Toggle voicing, float depth, float shape) {
    fx::Controls c = Plain();
    c.toggle[0] = voicing;
    c.knob[4] = 0.3f;
    c.knob[1] = depth;
    c.knob[2] = shape;
    const auto e = Envelope(RunTwoTones(c, 4.0f).left, kHighHz, 48000);
    float mn = 1e9f, mx = 0;
    for (float v : e) mn = std::fmin(mn, v), mx = std::fmax(mx, v);
    int n = 0;
    for (float v : e) n += v > mx - 0.1f * (mx - mn);
    return float(n) / float(e.size());
  };
  const float warm = near_top(Toggle::Up, 0.4f, 0.0f);
  const float sine = near_top(Toggle::Middle, 0.476f, 0.0f);
  const float quarter = near_top(Toggle::Middle, 0.476f, 0.25f);
  std::printf("    treble time in top 10%%: warm %.3f, sine %.3f, 1/4 triangle %.3f\n",
              warm, sine, quarter);
  CHECK(warm < sine);
  CHECK_NEAR(warm, quarter, 0.02f);
}

TEST(harmtrem_modern_styles_measured_traits) {
  // Toggle 2: Flint-like style swings the treble harder than the bass
  // (swing ratio 2.2), Monument-like less (0.45), ours (modern
  // voicing) evenly. Depth 0.5; the Flint-like treble reaches cut-off (very deep dips).
  auto swings = [](Toggle style, float& lo_db, float& hi_db) {
    fx::Controls c = Plain();
    c.toggle[1] = style;
    c.knob[4] = 0.3f;
    c.knob[1] = 0.5f;
    const auto out = RunTwoTones(c);
    lo_db = SwingDb(Envelope(out.left, kLowHz, 24000));
    hi_db = SwingDb(Envelope(out.left, kHighHz, 24000));
  };
  float ml, mh, fl, fh;
  swings(Toggle::Up, ml, mh);
  swings(Toggle::Down, fl, fh);
  std::printf("    swing bass/treble: Monument-like %.1f/%.1f, Flint-like %.1f/%.1f dB\n", ml, mh, fl, fh);
  CHECK(fh > fl + 4.0f);
  CHECK(ml > mh + 3.0f && ml - mh < 8.0f);
}

TEST(harmtrem_modern_linear_style_has_rounder_dips) {
  // Same peak-to-peak swing in dB, but the linear law (Monument-like)
  // spends more of the cycle in the lower half of its dB range than our
  // equal-power law, i.e. its dips are wider and rounder, not sharp Vs.
  auto lower_half = [](Toggle style, float depth, float& pp) {
    fx::Controls c = Plain();
    c.toggle[1] = style;
    c.knob[4] = 0.3f;
    c.knob[1] = depth;
    const auto e = Envelope(RunTwoTones(c, 4.0f).left, kLowHz, 48000);
    std::vector<float> db;
    for (float v : e) db.push_back(20.0f * std::log10(std::fmax(v, 1e-6f)));
    float mn = 1e9f, mx = -1e9f;
    for (float v : db) mn = std::fmin(mn, v), mx = std::fmax(mx, v);
    pp = mx - mn;
    int n = 0;
    for (float v : db) n += v < 0.5f * (mn + mx);
    return float(n) / float(db.size());
  };
  float pp_lin, pp_eq;
  const float lin = lower_half(Toggle::Up, 0.65f, pp_lin);
  const float eq = lower_half(Toggle::Middle, 0.9f, pp_eq);
  std::printf("    lower-half time: linear %.2f (%.1f dB), equal-power %.2f (%.1f dB)\n", lin, pp_lin, eq, pp_eq);
  CHECK(std::fabs(pp_lin - pp_eq) < 3.0f);
  CHECK(lin > eq + 0.05f);
}

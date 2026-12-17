#include <cmath>

#include "check.h"
#include "effects/harmtrem_vintage/effect.h"
#include "harmtrem_check.h"
#include "runner.h"

using namespace harmtrem_check;

TEST(harmtrem_vintage_bands_move_in_opposite_phase) {
  fx::harmtrem_vintage::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;  // ~2 Hz
  c.knob[1] = 1.0f;
  const auto out = host::RunEffect(fx, TwoTones(3.0f), c);
  const auto lo = Envelope(out.left, kLowHz, 24000);
  const auto hi = Envelope(out.left, kHighHz, 24000);
  CHECK(Correlation(lo, hi) < -0.8f);
  CHECK(SwingDb(lo) > 12.0f);  // the bands really swing...
  CHECK(SwingDb(hi) > 12.0f);
}

TEST(harmtrem_vintage_zero_intensity_is_steady) {
  fx::harmtrem_vintage::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[1] = 0.0f;
  const auto out = host::RunEffect(fx, TwoTones(2.0f), c);
  CHECK(SwingDb(Envelope(out.left, kLowHz, 24000)) < 0.2f);
  CHECK(SwingDb(Envelope(out.left, kHighHz, 24000)) < 0.2f);
}

TEST(harmtrem_vintage_has_brownface_mid_scoop) {
  // With the LFO stopped (intensity 0), 300 Hz falls in the gap between
  // the 145 Hz low-pass and 637 Hz high-pass: it should come out well
  // below 100 Hz and 3 kHz. 20*log10(0.38) = -8.4 dB in theory.
  auto level = [](float hz) {
    fx::harmtrem_vintage::Effect fx;
    fx.Init(48000.0f);
    fx::Controls c;
    c.knob[1] = 0.0f;
    const auto out = host::RunEffect(fx, host::Sine(hz, 0.1f, 1.0f), c);
    return Envelope(out.left, hz, 24000)[0];
  };
  const float scoop = 20.0f * std::log10(level(300.0f) / level(3000.0f));
  CHECK_NEAR(scoop, -8.0f, 1.5f);
}

TEST(harmtrem_vintage_triode_dips_are_sharper_than_peaks) {
  // Square-root gain law: a band spends longer near its peak than near its
  // trough. With full intensity, the low band's envelope is above its
  // mid-level for more than half the time.
  fx::harmtrem_vintage::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 1.0f;
  c.toggle[0] = fx::Toggle::Middle;  // pure sine LFO, so only the law shapes it
  const auto out = host::RunEffect(fx, TwoTones(4.0f), c);
  const auto lo = Envelope(out.left, kLowHz, 24000);
  float mn = 1e9f, mx = 0;
  for (float v : lo) mn = std::fmin(mn, v), mx = std::fmax(mx, v);
  int above = 0;
  for (float v : lo) above += v > 0.5f * (mn + mx);
  CHECK(above > int(0.55f * lo.size()));
}

TEST(harmtrem_vintage_swap_mode_mirrors_the_sides) {
  fx::harmtrem_vintage::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 1.0f;
  c.toggle[1] = fx::Toggle::Down;
  const auto out = host::RunEffect(fx, TwoTones(3.0f), c);
  CHECK(Correlation(Envelope(out.left, kLowHz, 24000),
                    Envelope(out.right, kLowHz, 24000)) < -0.8f);
}

TEST(harmtrem_vintage_tap_tempo_sets_rate) {
  // Taps every 0.5 s -> 2 Hz. Count low-band peaks over 4 s.
  fx::harmtrem_vintage::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 1.0f;  // knob says 10 Hz; the taps must win
  c.knob[1] = 1.0f;
  c.toggle[0] = fx::Toggle::Middle;
  const auto out = host::RunEffect(fx, TwoTones(6.0f), c, 48, [](double t, fx::Controls& cb) {
    cb.fs1_pressed = (t < 1.6 && std::fmod(t, 0.5) < 0.001);
  });
  const auto lo = Envelope(out.left, kLowHz, 48000 * 2);  // 4 s
  float mn = 1e9f, mx = 0;
  for (float v : lo) mn = std::fmin(mn, v), mx = std::fmax(mx, v);
  int peaks = 0;
  bool high = false;
  for (float v : lo) {
    if (!high && v > mn + 0.8f * (mx - mn)) ++peaks, high = true;
    if (high && v < mn + 0.3f * (mx - mn)) high = false;
  }
  CHECK_NEAR(peaks, 8, 1);
}

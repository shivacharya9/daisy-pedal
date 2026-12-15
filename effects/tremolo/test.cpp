#include <cmath>

#include "check.h"
#include "effects/tremolo/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
// Feed a constant 0.5 so the output *is* the gain curve times 0.5.
host::Audio Dc(float seconds) {
  host::Audio a = host::Silence(seconds);
  for (auto& v : a.left) v = 0.5f;
  a.right = a.left;
  return a;
}
}  // namespace

TEST(tremolo_zero_depth_is_transparent) {
  fx::tremolo::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[1] = 0.0f;
  const auto out = host::RunEffect(fx, Dc(2.0f), c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - 0.5f));
  CHECK(worst < 1e-4f);
}

TEST(tremolo_rate_matches_knob) {
  // Rate knob at 0.5 maps to 0.5 * (15/0.5)^0.5 = 2.74 Hz. Count the dips.
  fx::tremolo::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.5f;
  c.knob[1] = 1.0f;
  const auto out = host::RunEffect(fx, Dc(10.0f), c);
  int dips = 0;
  bool low = false;
  for (size_t i = 48000; i < out.frames(); ++i) {  // skip 1 s of settling
    if (!low && out.left[i] < 0.05f) { ++dips; low = true; }
    if (low && out.left[i] > 0.25f) low = false;
  }
  const float expected = 9.0f * 0.5f * std::sqrt(30.0f);  // 9 s * rate
  CHECK_NEAR(dips, expected, 1.5);
}

TEST(tremolo_pan_mode_is_opposite_phase) {
  fx::tremolo::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[1] = 1.0f;
  c.toggle[1] = fx::Toggle::Down;
  const auto out = host::RunEffect(fx, Dc(3.0f), c);
  // In pan mode the two sides add up to a steady level (sine shape).
  for (size_t i = 48000; i < out.frames(); i += 997)
    CHECK_NEAR(out.left[i] + out.right[i], 0.5f, 0.02f);
}

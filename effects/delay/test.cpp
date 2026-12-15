#include <cmath>

#include "check.h"
#include "effects/delay/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
// Index of the largest sample after `from` (ignores the dry impulse).
size_t FirstEcho(const host::Audio& a, size_t from) {
  size_t best = from;
  for (size_t i = from; i < a.frames(); ++i)
    if (std::fabs(a.left[i]) > std::fabs(a.left[best])) best = i;
  return best;
}
host::Audio ImpulseAt(float t, float seconds) {
  host::Audio a = host::Silence(seconds);
  a.left[size_t(t * 48000)] = a.right[size_t(t * 48000)] = 0.5f;
  return a;
}
}  // namespace

TEST(delay_echo_arrives_at_knob_time) {
  // Time knob 0.5 -> 0.04 * (1.5/0.04)^0.5 = 0.2449 s. The time glides from
  // its 0.3 s start value, so send the impulse after it has settled.
  fx::delay::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[1] = 0.0f;  // no feedback: a single echo
  c.knob[2] = 1.0f;
  c.knob[3] = 1.0f;  // brightest tone, sharpest echo
  const auto out = host::RunEffect(fx, ImpulseAt(1.0f, 2.0f), c);
  const float echo_s = (FirstEcho(out, 48000 + 100) - 48000) / 48000.0f;
  CHECK_NEAR(echo_s, 0.04 * std::sqrt(1.5 / 0.04), 0.002);
}

TEST(delay_tap_tempo_sets_time) {
  fx::delay::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[1] = 0.0f;
  c.knob[2] = 1.0f;
  c.knob[3] = 1.0f;
  // Taps at 0.2 s and 0.8 s -> 0.6 s delay. Impulse at 3 s, after the glide.
  auto out = host::RunEffect(fx, ImpulseAt(3.0f, 4.5f), c, 48,
                             [](double t, fx::Controls& cc) {
                               cc.fs1_pressed = (t >= 0.2 && t < 0.201) ||
                                                (t >= 0.8 && t < 0.801);
                             });
  const float echo_s = (FirstEcho(out, 3 * 48000 + 100) - 3 * 48000) / 48000.0f;
  CHECK_NEAR(echo_s, 0.6, 0.002);
}

TEST(delay_feedback_repeats_decay) {
  fx::delay::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.0f;  // 40 ms
  c.knob[1] = 0.5f;  // ~47% feedback
  c.knob[2] = 1.0f;
  c.knob[3] = 1.0f;
  const auto out = host::RunEffect(fx, ImpulseAt(2.0f, 3.0f), c);
  // Compare echo 1 and echo 2 (40 ms apart).
  auto peak_near = [&](float t) {
    float p = 0;
    for (size_t i = size_t((t - 0.01f) * 48000); i < size_t((t + 0.01f) * 48000); ++i)
      p = std::fmax(p, std::fabs(out.left[i]));
    return p;
  };
  const float e1 = peak_near(2.04f), e2 = peak_near(2.08f);
  CHECK(e2 < e1);
  CHECK(e2 > 0.3f * e1);
}

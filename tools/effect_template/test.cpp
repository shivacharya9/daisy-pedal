// Tests specific to __NAME__. The generic safety tests (clipping, NaN,
// silence, clicks, CPU) already run on every effect automatically; add
// tests here that prove the effect does what its README says.
#include <cmath>

#include "check.h"
#include "effects/__NAME__/effect.h"
#include "runner.h"
#include "signals.h"

TEST(__NAME___level_zero_is_silent) {
  fx::__NAME__::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.0f;
  const auto out = host::RunEffect(fx, host::Sine(440.0f, 0.5f, 1.0f), c);
  float peak = 0;
  for (size_t i = 24000; i < out.frames(); ++i) peak = std::fmax(peak, std::fabs(out.left[i]));
  CHECK(peak < 1e-6f);
}

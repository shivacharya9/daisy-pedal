#include "check.h"
#include "effects/passthrough/effect.h"
#include "runner.h"
#include "signals.h"

TEST(passthrough_is_bit_exact) {
  fx::passthrough::Effect fx;
  fx.Init(48000.0f);
  const auto in = host::Pluck(0.5f);
  const auto out = host::RunEffect(fx, in, {});
  CHECK(out.left == in.left);
  CHECK(out.right == in.right);
}

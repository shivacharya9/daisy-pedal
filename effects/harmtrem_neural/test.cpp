#include <cmath>
#include <cstdio>

#include "check.h"
#include "effects/harmtrem_neural/effect.h"
#include "effects/harmtrem_vintage/effect.h"
#include "harmtrem_check.h"
#include "runner.h"

using namespace harmtrem_check;

TEST(harmtrem_neural_bands_move_in_opposite_phase) {
  fx::harmtrem_neural::Effect fx;
  fx.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.3f;
  c.knob[1] = 1.0f;
  const auto out = host::RunEffect(fx, TwoTones(3.0f), c);
  const auto lo = Envelope(out.left, kLowHz, 24000);
  const auto hi = Envelope(out.left, kHighHz, 24000);
  CHECK(Correlation(lo, hi) < -0.8f);
  CHECK(SwingDb(lo) > 10.0f);
  CHECK(SwingDb(hi) > 10.0f);
}

TEST(harmtrem_neural_matches_its_teacher) {
  // The network was trained to imitate harmtrem_vintage at Knob 3 and
  // Knob 5 = noon. On a pluck it never saw, the error-to-signal ratio
  // against the teacher must stay small. (ESR 0.1 = error 10 dB below the
  // signal; see README for the held-out guitar figures.)
  fx::harmtrem_neural::Effect net;
  fx::harmtrem_vintage::Effect ref;
  net.Init(48000.0f);
  ref.Init(48000.0f);
  fx::Controls c;
  c.knob[0] = 0.6f;
  c.knob[1] = 0.8f;
  const auto in = host::Pluck(0.5f);
  const auto a = host::RunEffect(net, in, c);
  const auto b = host::RunEffect(ref, in, c);
  double err = 0, sig = 0;
  for (size_t i = 4800; i < a.frames(); ++i) {
    err += (a.left[i] - b.left[i]) * (a.left[i] - b.left[i]);
    sig += b.left[i] * b.left[i];
  }
  std::printf("    ESR vs teacher %.4f\n", err / sig);
  CHECK(err / sig < 0.05);
}

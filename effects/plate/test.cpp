// Tests for the plate reverb. The generic safety tests (clipping, NaN,
// silence, clicks, CPU) run on it automatically; these check the acoustics
// the README promises.
#include <algorithm>
#include <cmath>
#include <vector>

#include "check.h"
#include "effects/plate/effect.h"
#include "fx/biquad.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;

fx::Controls WetOnly(float decay_knob) {
  fx::Controls c;
  c.knob[0] = 1.0f;
  c.knob[1] = decay_knob;
  c.knob[2] = 0.0f;
  c.knob[5] = 0.0f;
  return c;
}

host::Audio Run(const host::Audio& in, const fx::Controls& c, host::ControlFn fn = nullptr) {
  fx::plate::Effect e;
  e.Init(kSr);
  return host::RunEffect(e, in, c, 48, fn);
}

double Energy(const std::vector<float>& x, float from, float to) {
  double s = 0;
  for (size_t i = size_t(from * kSr); i < size_t(to * kSr); ++i) s += double(x[i]) * x[i];
  return s / (to - from);
}

// Decay time around `hz`, from the levels in two 0.3 s windows.
float T60(std::vector<float> x, double hz, float t0, float t1) {
  for (auto type : {fx::Biquad::kHighPass, fx::Biquad::kLowPass})
    for (int i = 0; i < 2; ++i) {
      fx::Biquad f;
      f.Set(type, hz * (type == fx::Biquad::kHighPass ? 0.75 : 1.33), 0, 0.7071, kSr);
      for (float& v : x) v = f.Process(v);
    }
  const double db = 10 * std::log10(Energy(x, t0, t0 + 0.3f) / Energy(x, t1, t1 + 0.3f));
  return float(60.0 * (t1 - t0) / db);
}
}  // namespace

TEST(plate_fits_the_reverb_memory_and_has_a_plates_modal_density) {
  fx::plate::Effect e;
  e.Init(kSr);
  fx::Controls c;
  for (auto t : {fx::Toggle::Down, fx::Toggle::Middle, fx::Toggle::Up}) {
    c.toggle[0] = t;
    e.Init(kSr);
    e.SetControls(c);
    CHECK(e.Tank().Used() <= fx::kReverbMemory);
  }
  CHECK_NEAR(e.Tank().ModalDensity(), 1.3, 0.05);
}

TEST(plate_decay_knob_sets_the_decay_time) {
  // Knob 2: 0.4 s * 75^knob.
  const auto in = host::Impulse(6.0f);
  for (float k : {0.35f, 0.5f, 0.75f}) {
    const float want = 0.4f * std::pow(75.0f, k);
    const auto out = Run(in, WetOnly(k));
    const float end = std::min(5.5f, 0.3f + 0.6f * want);
    CHECK_NEAR(T60(out.left, 400, 0.3f, end) / want, 1.0, 0.15);
  }
}

TEST(plate_highs_die_sooner_and_tone_sets_how_much) {
  const auto in = host::Impulse(3.0f);
  auto c = WetOnly(0.5f);
  const auto noon = Run(in, c);
  const float mid = T60(noon.left, 400, 0.3f, 1.5f), high = T60(noon.left, 6000, 0.2f, 0.7f);
  CHECK(high < 0.35f * mid);
  c.knob[3] = 1.0f;
  CHECK(T60(Run(in, c).left, 6000, 0.2f, 0.7f) > 2.0f * high);
}

TEST(plate_starts_at_once_and_highs_arrive_first) {
  // The first 10 ms already carry sound, and with the chirp on, 4 kHz
  // reaches the far pickup well before 250 Hz.
  const auto out = Run(host::Impulse(1.0f), WetOnly(0.5f));
  CHECK(Energy(out.left, 0.0f, 0.01f) > Energy(out.left, 0.2f, 0.3f));
  auto arrival = [&](double hz) {
    auto x = out.right;
    fx::Biquad hp, lp;
    hp.Set(fx::Biquad::kHighPass, hz * 0.7, 0, 0.7071, kSr);
    lp.Set(fx::Biquad::kLowPass, hz * 1.4, 0, 0.7071, kSr);
    double total = 0, sum = 0;
    for (float& v : x) v = lp.Process(hp.Process(v));
    for (size_t i = 0; i < size_t(0.1f * kSr); ++i) total += double(x[i]) * x[i];
    for (size_t i = 0;; ++i)
      if ((sum += double(x[i]) * x[i]) >= 0.05 * total) return double(i) / kSr;
  };
  CHECK(arrival(250) > arrival(4000) + 0.004);
}

TEST(plate_is_wide_and_decay_does_not_change_the_loudness) {
  const auto in = host::Noise(0.1f, 6.0f);
  double level[2];
  int n = 0;
  for (float k : {0.4f, 0.7f}) {
    const auto out = Run(in, WetOnly(k));
    level[n++] = 10 * std::log10(Energy(out.left, 4.0f, 6.0f));
    double lr = 0;
    for (size_t i = size_t(4 * kSr); i < out.frames(); ++i) lr += double(out.left[i]) * out.right[i];
    CHECK_NEAR(lr / kSr / std::sqrt(Energy(out.left, 4, 6) * Energy(out.right, 4, 6)) / 2, 0.0, 0.15);
  }
  CHECK_NEAR(level[0], level[1], 2.0);
}

TEST(plate_hold_keeps_the_tail_and_ignores_new_notes) {
  host::Audio in = host::Pluck(0.5f);
  in.left.resize(size_t(12 * kSr), 0.0f);
  in.right.resize(in.left.size(), 0.0f);
  const auto out = Run(in, WetOnly(0.3f), [](double t, fx::Controls& c) { c.fs1_held = t > 1.0 && t < 10.0; });
  const double a = Energy(out.left, 2, 3), b = Energy(out.left, 9, 10);
  CHECK_NEAR(10 * std::log10(b / a), 0.0, 1.0);
  CHECK(Energy(out.left, 11.5f, 12.0f) < 0.01 * b);  // let go: it dies away
}

TEST(plate_predelay_moves_the_reverb) {
  auto c = WetOnly(0.5f);
  c.knob[2] = 1.0f;
  const auto out = Run(host::Impulse(0.6f), c);
  float early = 0;
  for (size_t i = 0; i < size_t(0.249f * kSr); ++i) early = std::fmax(early, std::fabs(out.left[i]));
  CHECK(early < 1e-6f);
  CHECK(Energy(out.left, 0.25f, 0.3f) > 1e-6);
}

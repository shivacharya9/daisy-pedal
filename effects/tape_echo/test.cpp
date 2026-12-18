// Tests specific to tape_echo. The generic safety tests (clipping, NaN,
// silence, clicks, CPU) already run on every effect automatically.
#include <cmath>
#include <cstdio>
#include <vector>

#include "check.h"
#include "effects/tape_echo/effect.h"
#include "runner.h"
#include "signals.h"

using fx::Toggle;

namespace {
constexpr float kSr = 48000.0f;

// Plain settings: no wow, no hiss, no saturation, one repeat at full level.
fx::Controls Plain() {
  fx::Controls c;
  c.knob[0] = 1.0f;  // repeats volume
  c.knob[1] = 0.0f;  // one repeat
  c.knob[2] = 0.5f;  // time = sqrt(0.05 * 1.5) = 274 ms
  c.knob[3] = 0.0f;  // no wow
  c.knob[4] = 0.0f;  // no hiss
  c.knob[5] = 0.0f;
  c.toggle[1] = Toggle::Middle;
  c.toggle[2] = Toggle::Middle;
  return c;
}

// The echo alone: output minus input (the dry path is a straight wire
// unless the output limiter is working, which it isn't at these levels).
std::vector<float> Wet(const host::Audio& in, const host::Audio& out) {
  std::vector<float> w(out.frames());
  for (size_t i = 0; i < w.size(); ++i) w[i] = out.left[i] - (i < in.frames() ? in.left[i] : 0.0f);
  return w;
}

size_t ArgMaxAbs(const std::vector<float>& x, size_t from, size_t to) {
  size_t best = from;
  for (size_t i = from; i < to && i < x.size(); ++i)
    if (std::fabs(x[i]) > std::fabs(x[best])) best = i;
  return best;
}

// Instantaneous frequency of a sine from upward zero crossings, one value
// per cycle (linear interpolation between samples for sub-sample timing).
std::vector<float> CycleFreqs(const std::vector<float>& x, size_t from, size_t to) {
  std::vector<float> f;
  double last = -1;
  for (size_t i = from + 1; i < to && i < x.size(); ++i) {
    if (x[i - 1] < 0 && x[i] >= 0) {
      const double t = double(i - 1) + x[i - 1] / double(x[i - 1] - x[i]);
      if (last >= 0) f.push_back(float(kSr / (t - last)));
      last = t;
    }
  }
  return f;
}

float StdRel(const std::vector<float>& v) {
  double m = 0, s = 0;
  for (float x : v) m += x;
  m /= v.size();
  for (float x : v) s += (x - m) * (x - m);
  return float(std::sqrt(s / v.size()) / m);
}
}  // namespace

TEST(tape_echo_first_repeat_arrives_at_knob_time) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  const auto in = host::Impulse(1.0f);
  const auto out = host::RunEffect(fx, in, Plain());
  const auto wet = Wet(in, out);
  const size_t peak = ArgMaxAbs(wet, 100, wet.size());
  const float expected = std::sqrt(0.05f * 1.5f) * kSr;
  CHECK_NEAR(float(peak), expected, 6.0f);  // the tape EQ smears it a few samples
}

TEST(tape_echo_zero_repeats_gives_one_echo) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  const auto in = host::Impulse(1.0f);
  const auto wet = Wet(in, host::RunEffect(fx, in, Plain()));
  const size_t d = size_t(std::sqrt(0.05f * 1.5f) * kSr);
  float first = 0, second = 0;
  for (size_t i = d - 200; i < d + 200; ++i) first = std::fmax(first, std::fabs(wet[i]));
  for (size_t i = 2 * d - 200; i < 2 * d + 200; ++i) second = std::fmax(second, std::fabs(wet[i]));
  CHECK(first > 0.1f);
  CHECK(second < 1e-4f * first);
}

TEST(tape_echo_repeats_decay_and_get_darker) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Plain();
  c.knob[1] = 0.6f;
  const auto in = host::Impulse(2.0f);
  const auto wet = Wet(in, host::RunEffect(fx, in, c));
  const size_t d = size_t(std::sqrt(0.05f * 1.5f) * kSr);
  float prev = 1e9f;
  for (int r = 1; r <= 4; ++r) {
    float e = 0;
    for (size_t i = r * d - 300; i < r * d + 300; ++i) e += wet[i] * wet[i];
    CHECK(e < prev);
    prev = e;
  }
}

TEST(tape_echo_no_wow_means_steady_pitch) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  const auto in = host::Sine(1000.0f, 0.1f, 4.0f);
  const auto wet = Wet(in, host::RunEffect(fx, in, Plain()));
  const auto f = CycleFreqs(wet, size_t(0.5f * kSr), wet.size());
  CHECK(StdRel(f) < 2e-4f);
}

TEST(tape_echo_wow_modes_wander_in_order) {
  // Full wow: the reel-to-reel station wanders least, the cassette deck
  // most, the tape echo in between.
  float spread[3];
  for (int m = 0; m < 3; ++m) {
    fx::tape_echo::Effect fx;
    fx.Init(kSr);
    fx::Controls c = Plain();
    c.knob[3] = 1.0f;
    c.knob[2] = 0.8f;  // ~700 ms: long enough for slow wow to show
    c.toggle[0] = Toggle(m);
    const auto in = host::Sine(1000.0f, 0.1f, 8.0f);
    const auto wet = Wet(in, host::RunEffect(fx, in, c));
    spread[m] = StdRel(CycleFreqs(wet, size_t(1.5f * kSr), wet.size()));
    std::printf("    pitch spread, machine %d: %.3f%%\n", m, 100 * spread[m]);
  }
  CHECK(spread[1] > 1e-3f);
  CHECK(spread[1] < spread[0]);
  CHECK(spread[0] < spread[2]);
}

TEST(tape_echo_delay_does_not_drift_with_wow) {
  // 30 s of heavy wow: the average delay must still match the knob, i.e.
  // the transport's book-keeping holds exactly one head spacing of tape.
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Plain();
  c.knob[3] = 1.0f;
  c.toggle[0] = Toggle::Down;
  const auto out = host::RunEffect(fx, host::Silence(30.0f), c);
  (void)out;
  CHECK_NEAR(fx.DelaySeconds(), std::sqrt(0.05f * 1.5f), 1e-4f);
  // Impulse after the long run: echo still lands near the nominal time.
  const auto in = host::Impulse(1.0f);
  const auto wet = Wet(in, host::RunEffect(fx, in, c));
  const float expected = std::sqrt(0.05f * 1.5f) * kSr;
  CHECK_NEAR(float(ArgMaxAbs(wet, 100, wet.size())), expected, 0.05f * expected);
}

TEST(tape_echo_time_knob_glides_like_a_motor) {
  // Jump Time from 274 ms to 50 ms: the motor needs a moment, then the
  // delay settles at the new time.
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Plain();
  host::RunEffect(fx, host::Silence(0.5f), c);
  c.knob[2] = 0.0f;
  host::RunEffect(fx, host::Silence(0.1f), c);
  CHECK(fx.DelaySeconds() > 0.1f);  // still on its way
  host::RunEffect(fx, host::Silence(3.0f), c);
  CHECK_NEAR(fx.DelaySeconds(), 0.05f, 0.002f);
}

TEST(tape_echo_tap_tempo_sets_time) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Plain();
  const auto out = host::RunEffect(fx, host::Silence(5.0f), c, 48, [](double t, fx::Controls& k) {
    k.fs1_pressed = (t > 0.5 && t < 1.7) && std::fmod(t, 0.6) < 0.001;
  });
  (void)out;
  CHECK_NEAR(fx.DelaySeconds(), 0.6f, 0.01f);
}

TEST(tape_echo_hold_gives_infinite_repeats) {
  fx::tape_echo::Effect fx;
  fx.Init(kSr);
  fx::Controls c = Plain();
  c.knob[1] = 0.3f;
  host::Audio in = host::Pluck(0.4f);
  in.left.resize(size_t(8 * kSr), 0.0f);
  in.right.resize(size_t(8 * kSr), 0.0f);
  const auto held = host::RunEffect(fx, in, c, 48, [](double t, fx::Controls& k) {
    k.fs1_held = t > 1.0;
  });
  float late = 0;
  for (size_t i = size_t(7 * kSr); i < held.frames(); ++i) late = std::fmax(late, std::fabs(held.left[i]));
  CHECK(late > 0.05f);
}

TEST(tape_echo_hiss_rides_on_the_repeats_only) {
  // A short tone, then silence. Hiss is part of the echo: none on the dry
  // signal, none with Repeats volume at 0, none with Toggle 2 in the
  // middle, and it ends shortly after the last audible repeat.
  host::Audio in = host::Sine(200.0f, 0.2f, 0.5f);
  in.left.resize(size_t(8 * kSr), 0.0f);
  in.right.resize(size_t(8 * kSr), 0.0f);
  auto wet_db = [&](const std::vector<float>& w, float from, float to) {
    double e = 0;
    for (size_t i = size_t(from * kSr); i < size_t(to * kSr); ++i) e += w[i] * w[i];
    return float(10 * std::log10(e / ((to - from) * kSr) + 1e-30));
  };
  for (Toggle t : {Toggle::Up, Toggle::Middle, Toggle::Down}) {
    for (float vol : {0.0f, 1.0f}) {
      fx::tape_echo::Effect fx;
      fx.Init(kSr);
      fx::Controls c = Plain();
      c.knob[0] = vol;
      c.knob[1] = 0.5f;
      c.knob[4] = 1.0f;
      c.toggle[1] = t;
      const auto wet = Wet(in, host::RunEffect(fx, in, c));
      // Before the first repeat arrives (0.1-0.25 s): the dry tone alone.
      const float before = wet_db(wet, 0.1f, 0.25f);
      // While repeats play (echoes plus any hiss); long after, nothing.
      const float during = wet_db(wet, 1.2f, 1.5f);
      const float after = wet_db(wet, 7.0f, 8.0f);
      std::printf("    hiss toggle %d vol %.0f: before %.1f during %.1f after %.1f dBFS\n",
                  int(t), vol, before, during, after);
      CHECK(before < -120.0f);
      CHECK(after < -120.0f);
      if (vol == 0.0f) CHECK(during < -120.0f);
    }
  }
  // Hiss level itself: with echoes ringing, Toggle 2 up/down, full knob.
  for (Toggle t : {Toggle::Up, Toggle::Down}) {
    fx::tape_echo::Effect fx;
    fx.Init(kSr);
    fx::Controls c = Plain();
    c.knob[1] = 0.8f;
    c.knob[4] = 1.0f;
    c.toggle[1] = t;
    fx::Controls quiet = c;
    quiet.toggle[1] = Toggle::Middle;
    fx::tape_echo::Effect ref;
    ref.Init(kSr);
    const auto a = Wet(in, host::RunEffect(fx, in, c));
    const auto b = Wet(in, host::RunEffect(ref, in, quiet));
    std::vector<float> d(a.size());
    for (size_t i = 0; i < d.size(); ++i) d[i] = a[i] - b[i];
    const float hiss = wet_db(d, 1.0f, 2.0f);
    std::printf("    hiss level toggle %d: %.1f dBFS\n", int(t), hiss);
    CHECK(hiss > -42.0f && hiss < -30.0f);
  }
}

TEST(tape_echo_tape_saturation_compresses_loud_repeats) {
  // Echo gain for a quiet and a loud tone. Clean: the same. Tape at full
  // saturation: the loud one comes back relatively quieter.
  auto echo_gain = [](Toggle sat, float amp) {
    fx::tape_echo::Effect fx;
    fx.Init(kSr);
    fx::Controls c = Plain();
    c.knob[5] = 1.0f;
    c.toggle[2] = sat;
    const auto in = host::Sine(300.0f, amp, 1.5f);
    const auto wet = Wet(in, host::RunEffect(fx, in, c));
    float p = 0;
    for (size_t i = size_t(kSr); i < wet.size(); ++i) p = std::fmax(p, std::fabs(wet[i]));
    return p / amp;
  };
  const float clean_ratio = echo_gain(Toggle::Middle, 0.5f) / echo_gain(Toggle::Middle, 0.02f);
  const float tape_ratio = echo_gain(Toggle::Up, 0.5f) / echo_gain(Toggle::Up, 0.02f);
  std::printf("    loud/quiet echo gain: clean %.2f, tape %.2f\n", clean_ratio, tape_ratio);
  CHECK_NEAR(clean_ratio, 1.0f, 0.03f);
  CHECK(tape_ratio < 0.8f);
}

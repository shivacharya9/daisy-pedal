// Tests for pulse_wah. The generic safety tests (clipping, NaN, silence,
// clicks, CPU) run on it automatically; these check that the filter moves
// when, and as far as, the README says.
#include <algorithm>
#include <cmath>
#include <vector>

#include "check.h"
#include "effects/pulse_wah/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;
using fx::Toggle;

fx::Controls Panel(Toggle mode, Toggle speed) {
  fx::Controls c;
  c.toggle[0] = mode;
  c.toggle[1] = speed;
  return c;
}

// The cutoff after every 48-sample block while `in` plays.
std::vector<float> Cutoffs(const host::Audio& in, const fx::Controls& c) {
  fx::pulse_wah::Effect fx;
  fx.Init(kSr);
  std::vector<float> hz;
  host::RunEffect(fx, in, c, 48, [&](double, fx::Controls&) { hz.push_back(fx.CutoffHz()); });
  return hz;
}

float Rms(const host::Audio& a, size_t from) {
  double s = 0;
  for (size_t i = from; i < a.frames(); ++i) s += double(a.left[i]) * a.left[i];
  return float(std::sqrt(s / (a.frames() - from)));
}
}  // namespace

TEST(pulse_wah_pulses_in_eighth_notes_at_84_bpm) {
  // Knob 1 at noon = 84 BPM; 1/8 notes there are 357 ms apart. No picks
  // (silence), so nothing shifts the clock.
  const auto hz = Cutoffs(host::Silence(4.0f), Panel(Toggle::Up, Toggle::Middle));
  std::vector<int> peaks;
  for (size_t i = 100; i + 1 < hz.size(); ++i)
    if (hz[i] > hz[i - 1] && hz[i] >= hz[i + 1]) peaks.push_back(int(i));
  CHECK(peaks.size() >= 9);
  for (size_t i = 1; i < peaks.size(); ++i) CHECK_NEAR(peaks[i] - peaks[i - 1], 357.1, 3.0);
  // Depth at noon = +/-1 octave.
  const auto [lo, hi] = std::minmax_element(hz.begin() + 400, hz.end());
  CHECK_NEAR(std::log2(*hi / *lo), 2.0, 0.05);
}

TEST(pulse_wah_tap_tempo_sets_the_pulse) {
  fx::pulse_wah::Effect fx;
  fx.Init(kSr);
  int beats = 0;
  bool was = true;
  host::RunEffect(fx, host::Silence(6.0f), Panel(Toggle::Up, Toggle::Middle), 48,
                  [&](double t, fx::Controls& c) {
                    static int64_t last = -1;
                    const int64_t k = int64_t(t / 0.5);
                    c.fs1_pressed = t < 1.9 && k != last;  // taps at 0, 0.5, 1, 1.5 s: 120 BPM
                    last = k;
                    const bool on = fx.Led1(false) > 0.5f;
                    if (t > 2.05 && on && !was) ++beats;
                    was = on;
                  });
  CHECK(beats == 7);  // 2.5, 3.0 ... 5.5 s
}

TEST(pulse_wah_auto_wah_opens_with_picking) {
  const auto c = Panel(Toggle::Middle, Toggle::Middle);
  const float rest = Cutoffs(host::Silence(1.0f), c).back();
  const float soft = Cutoffs(host::Sine(220, 0.05f, 1.0f), c).back();
  const float hard = Cutoffs(host::Sine(220, 0.4f, 1.0f), c).back();
  CHECK(soft > 1.15f * rest);
  CHECK(hard > 1.5f * soft);
  CHECK(hard < 4.2f * rest);  // Depth at noon = 2 octaves at most
}

TEST(pulse_wah_filter_falls_24_db_per_octave) {
  // Filter only: no movement, no resonance, cutoff 640 Hz. Two octaves and
  // three octaves above, the levels must differ by about 24 dB.
  fx::Controls c = Panel(Toggle::Up, Toggle::Middle);
  c.knob[1] = 0.0f;
  c.knob[3] = 0.0f;
  float level[2];
  for (int i = 0; i < 2; ++i) {
    fx::pulse_wah::Effect fx;
    fx.Init(kSr);
    level[i] = Rms(host::RunEffect(fx, host::Sine(i ? 5120.0f : 2560.0f, 0.4f, 1.0f), c), 24000);
  }
  CHECK_NEAR(20 * std::log10(level[0] / level[1]), 23.5, 2.0);
}

TEST(pulse_wah_locks_to_picks) {
  // Short notes every 357.14 ms (1/8s at 84 BPM) that start 70 ms late: the
  // pulse must have moved to them within a few notes.
  host::Audio in = host::Silence(6.0f);
  for (int n = 0; n < 16; ++n) {
    const size_t start = size_t((0.07 + n * 60.0 / 84 / 2) * kSr);
    for (size_t i = 0; i < 10000 && start + i < in.frames(); ++i)
      in.left[start + i] = in.right[start + i] =
          0.3f * std::exp(-float(i) / 2500.0f) * std::sin(2 * M_PI * 330.0 * i / kSr);
  }
  fx::pulse_wah::Effect fx;
  fx.Init(kSr);
  float phase = 1.0f;
  const double check = 0.07 + 14 * 60.0 / 84 / 2;  // 14th note: a whole beat
  host::RunEffect(fx, in, Panel(Toggle::Up, Toggle::Middle), 48, [&](double t, fx::Controls&) {
    if (t <= check) phase = fx.BeatPhase();
  });
  CHECK(std::min(phase, 1.0f - phase) < 0.02f);
}

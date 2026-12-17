#include <cmath>
#include <vector>

#include "check.h"
#include "dev/octave/octave_pv/effect.h"
#include "fx/fft.h"
#include "runner.h"
#include "signals.h"

namespace {
constexpr float kSr = 48000.0f;

// Amplitude of the `hz` component of a.left over [from, to) (a single DFT
// bin with a Hann window; a pure sine of amplitude A reads as ~A).
float Level(const host::Audio& a, float hz, size_t from, size_t to) {
  double re = 0, im = 0, wsum = 0;
  for (size_t i = from; i < to; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (i - from) / (to - from));
    re += w * a.left[i] * std::cos(2 * M_PI * hz * i / kSr);
    im -= w * a.left[i] * std::sin(2 * M_PI * hz * i / kSr);
    wsum += w;
  }
  return float(2 * std::sqrt(re * re + im * im) / wsum);
}

host::Audio Chord(std::initializer_list<float> hz, float amp, float seconds) {
  host::Audio a = host::Silence(seconds);
  for (size_t i = 0; i < a.frames(); ++i)
    for (float f : hz) a.left[i] += amp * std::sin(2 * M_PI * f * i / kSr);
  a.right = a.left;
  return a;
}

fx::Controls OctavesOnly(float down, float up, fx::Toggle frame) {
  fx::Controls c;
  c.knob[0] = 0.0f;  // no dry: hear only the octaves
  c.knob[1] = down;
  c.knob[2] = up;
  c.toggle[0] = frame;
  return c;
}
}  // namespace

// The FFT must match a plain O(N^2) DFT and invert back to the input.
TEST(fft_matches_naive_dft_and_round_trips) {
  static fx::RealFft<64> fft;
  fft.InitTables();
  for (size_t n : {8u, 16u, 64u}) {
    fft.SetSize(n);
    std::vector<float> x(n), buf(n);
    std::vector<fx::Complex> spec(n / 2 + 1);
    for (size_t i = 0; i < n; ++i) x[i] = buf[i] = std::sin(0.37f * i * i) + 0.1f * i;
    fft.Forward(buf.data(), spec.data());
    float worst = 0;
    for (size_t k = 0; k <= n / 2; ++k) {
      double re = 0, im = 0;
      for (size_t i = 0; i < n; ++i) {
        re += x[i] * std::cos(2 * M_PI * k * i / n);
        im -= x[i] * std::sin(2 * M_PI * k * i / n);
      }
      worst = std::fmax(worst, std::fabs(spec[k].re - float(re)));
      worst = std::fmax(worst, std::fabs(spec[k].im - float(im)));
    }
    CHECK_MSG(worst < 1e-3f, "FFT differs from DFT by " + std::to_string(worst));
    fft.Inverse(spec.data(), buf.data());
    float err = 0;
    for (size_t i = 0; i < n; ++i)
      err = std::fmax(err, std::fabs(fft.InverseSample(buf.data(), i) - x[i]));
    CHECK_MSG(err < 1e-4f, "inverse FFT error " + std::to_string(err));
  }
}

// A 220 Hz sine must come out as 110 Hz (down) and 440 Hz (up) at roughly
// the input's level, with little of the original left.
TEST(octave_pv_shifts_a_sine_down_and_up) {
  const auto in = host::Sine(220.0f, 0.4f, 2.0f);
  for (auto t : {fx::Toggle::Up, fx::Toggle::Middle, fx::Toggle::Down}) {
    fx::octave_pv::Effect fx;
    fx.Init(kSr);
    auto down = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, t));
    fx.Init(kSr);
    auto up = host::RunEffect(fx, in, OctavesOnly(0.0f, 1.0f, t));
    const size_t a = 48000, b = 96000;  // skip the start-up
    const std::string tag = " (toggle " + std::to_string(int(t)) + ")";
    CHECK_MSG(std::fabs(Level(down, 110, a, b) - 0.4f) < 0.1f,
              "sub level " + std::to_string(Level(down, 110, a, b)) + tag);
    CHECK_MSG(Level(down, 220, a, b) < 0.02f, "220 Hz left in sub" + tag);
    CHECK_MSG(std::fabs(Level(up, 440, a, b) - 0.4f) < 0.1f,
              "up level " + std::to_string(Level(up, 440, a, b)) + tag);
    CHECK_MSG(Level(up, 220, a, b) < 0.02f, "220 Hz left in up" + tag);
  }
}

// Polyphony: an E power chord (E2 B2 E3). With the 4096 frame the sub must
// contain E1 and B1, the notes an octave below the two lowest strings.
TEST(octave_pv_is_polyphonic_on_a_power_chord) {
  const auto in = Chord({82.41f, 123.47f, 164.81f}, 0.15f, 3.0f);
  fx::octave_pv::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, fx::Toggle::Down));
  const size_t a = 72000, b = 144000;
  const float e1 = Level(out, 41.2f, a, b), b1 = Level(out, 61.7f, a, b);
  const float between = Level(out, 51.0f, a, b);
  CHECK_MSG(e1 > 0.07f && b1 > 0.07f,
            "E1 " + std::to_string(e1) + " B1 " + std::to_string(b1));
  CHECK(between < 0.3f * std::fmin(e1, b1));
}

// The octaves lag by N + H - 1 samples: nothing before ~H after a note
// starts, full level after N + H.
TEST(octave_pv_latency_is_frame_plus_hop) {
  host::Audio in = host::Silence(1.5f);
  const size_t onset = 24000;
  for (size_t i = onset; i < in.frames(); ++i)
    in.left[i] = in.right[i] = 0.4f * std::sin(2 * M_PI * 220.0 * i / kSr);
  fx::octave_pv::Effect fx;
  fx.Init(kSr);
  const auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, fx::Toggle::Middle));
  CHECK(fx.LatencySamples() == 2048 + 512 - 1);
  float early = 0;
  for (size_t i = 0; i < onset + 512; ++i) early = std::fmax(early, std::fabs(out.left[i]));
  CHECK_MSG(early < 1e-4f, "octave before the note: " + std::to_string(early));
  const size_t full = onset + fx.LatencySamples() + 2048;
  CHECK(Level(out, 110, full, full + 9600) > 0.3f);
}

// Flipping the frame-size toggle mid-note fades out, restarts and recovers.
TEST(octave_pv_frame_toggle_recovers) {
  const auto in = host::Sine(220.0f, 0.4f, 3.0f);
  fx::octave_pv::Effect fx;
  fx.Init(kSr);
  auto out = host::RunEffect(fx, in, OctavesOnly(1.0f, 0.0f, fx::Toggle::Up), 48,
                             [](double t, fx::Controls& c) {
                               if (t > 1.0) c.toggle[0] = fx::Toggle::Down;
                             });
  CHECK(fx.FrameSize() == 4096);
  CHECK(Level(out, 110, 120000, 144000) > 0.3f);
}

// Dry knob: with both octaves off the effect is a plain volume control.
TEST(octave_pv_dry_only_is_clean) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  fx::octave_pv::Effect fx;
  fx.Init(kSr);
  fx::Controls c;
  c.knob[0] = 1.0f;
  c.knob[1] = c.knob[2] = 0.0f;
  const auto out = host::RunEffect(fx, in, c);
  float worst = 0;
  for (size_t i = 24000; i < out.frames(); ++i)
    worst = std::fmax(worst, std::fabs(out.left[i] - in.left[i]));
  CHECK(worst < 1e-4f);
}

// Sub low cut: a low E (82 Hz) loses its 41 Hz sub, an A3 (220 Hz) keeps
// its 110 Hz sub.
TEST(octave_pv_sub_low_cut_removes_the_lowest_subs) {
  for (float hz : {82.41f, 220.0f}) {
    const auto in = host::Sine(hz, 0.4f, 2.0f);
    float level[2];
    for (int cut = 0; cut < 2; ++cut) {
      fx::octave_pv::Effect fx;
      fx.Init(kSr);
      fx::Controls c = OctavesOnly(1.0f, 0.0f, fx::Toggle::Down);
      c.toggle[1] = cut ? fx::Toggle::Middle : fx::Toggle::Up;
      level[cut] = Level(host::RunEffect(fx, in, c), hz / 2, 48000, 96000);
    }
    if (hz < 100) CHECK_MSG(level[1] < 0.3f * level[0], "41 Hz sub not cut (-13 dB expected)");
    else CHECK_MSG(level[1] > 0.8f * level[0], "110 Hz sub cut too much");
  }
}

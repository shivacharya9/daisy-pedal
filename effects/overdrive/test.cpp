#include <cmath>

#include "check.h"
#include "effects/overdrive/effect.h"
#include "runner.h"
#include "signals.h"

namespace {
float Rms(const std::vector<float>& v, size_t from) {
  double s = 0;
  for (size_t i = from; i < v.size(); ++i) s += double(v[i]) * v[i];
  return float(std::sqrt(s / (v.size() - from)));
}
// Energy of the sample-to-sample difference: a rough "brightness" measure.
float Brightness(const std::vector<float>& v, size_t from) {
  double s = 0;
  for (size_t i = from + 1; i < v.size(); ++i) s += std::fabs(v[i] - v[i - 1]);
  return float(s);
}
}  // namespace

TEST(overdrive_more_drive_means_more_compression) {
  // Clipping squashes peaks: crest factor (peak / rms) should drop.
  const auto in = host::Pluck(0.5f);
  auto crest = [&](float drive) {
    fx::overdrive::Effect fx;
    fx.Init(48000.0f);
    fx::Controls c;
    c.knob[0] = drive;
    auto out = host::RunEffect(fx, in, c);
    float peak = 0;
    for (float v : out.left) peak = std::fmax(peak, std::fabs(v));
    return peak / Rms(out.left, 4800);
  };
  CHECK(crest(1.0f) < crest(0.0f));
}

TEST(overdrive_tone_knob_changes_brightness) {
  const auto in = host::Pluck(0.5f);
  auto bright = [&](float tone) {
    fx::overdrive::Effect fx;
    fx.Init(48000.0f);
    fx::Controls c;
    c.knob[1] = tone;
    auto out = host::RunEffect(fx, in, c);
    return Brightness(out.left, 4800) / Rms(out.left, 4800);
  };
  CHECK(bright(1.0f) > 1.5f * bright(0.0f));
}

TEST(overdrive_level_knob_spans_its_range) {
  const auto in = host::Sine(220.0f, 0.4f, 1.0f);
  auto level = [&](float k) {
    fx::overdrive::Effect fx;
    fx.Init(48000.0f);
    fx::Controls c;
    c.knob[2] = k;
    return Rms(host::RunEffect(fx, in, c).left, 9600);
  };
  // -30 dB to -2 dB is a 28 dB span; allow some slack for the filters.
  const float span_db = 20.0f * std::log10(level(1.0f) / level(0.0f));
  CHECK_NEAR(span_db, 28.0f, 0.5f);
}

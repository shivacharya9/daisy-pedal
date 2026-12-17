// gen_data: makes the training set for effects/harmtrem_neural.
//
// There is no recording of a real brownface amp to learn from, so the
// "teacher" is our own circuit model (core/fx/brownface.h, the same maths
// as effects/harmtrem_vintage at Crossover and Tube bias = noon). The
// network learns to imitate it from three inputs per sample:
//   x        the guitar sample
//   lfo      the LFO value in [-1, 1] (computed outside the network, so any
//            LFO shape, rate or tap tempo works without retraining)
//   depth    the Intensity knob, 0..1
// and one target: the circuit model's output (before the Level knob).
//
// Audio is cut into 1-second segments. Each segment gets a random rate
// (1-10 Hz, log-uniform), intensity, LFO shape and input gain, so the
// network sees every combination. The LFO phase runs on continuously.
//
// Build + run (from the repo root):
//   c++ -O2 -std=c++17 -Icore -Ihost tools/neural_trem/gen_data.cpp \
//       host/wav.cpp -o /tmp/gen_data
//   /tmp/gen_data out.f32 a.wav b.wav ...
// Writes float32 frames of {x, lfo, depth, y}.
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "fx/brownface.h"
#include "wav.h"

namespace bf = fx::brownface;

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: gen_data out.f32 in1.wav [in2.wav ...]\n");
    return 1;
  }
  const float sr = 48000.0f;
  // Must match effects/harmtrem_vintage at Knob 3 and Knob 5 = noon.
  const float kMakeup = 1.8f, kBias = 0.5f;
  const float swing_max = 0.8f + 0.8f * kBias, drive = 1.0f + 2.0f * kBias * kBias;

  std::mt19937 rng(1234);
  std::uniform_real_distribution<float> uni(0.0f, 1.0f);
  bf::BandSplit split;
  split.Set(bf::kLowHz, bf::kHighHz, sr);
  FILE* f = std::fopen(argv[1], "wb");
  float phase = 0.0f;
  size_t total = 0;
  for (int a = 2; a < argc; ++a) {
    const host::Audio in = host::ReadWav(argv[a]);
    const size_t seg = size_t(sr);
    for (size_t s0 = 0; s0 < in.frames(); s0 += seg) {
      const float rate = 1.0f * std::pow(10.0f, uni(rng));
      // Bias towards the ends of the knob: full depth is the hardest case.
      float depth = uni(rng);
      if (uni(rng) < 0.3f) depth = 1.0f;
      const int shape = int(uni(rng) * 3.0f);
      const float gain = 0.4f + 1.2f * uni(rng);
      for (size_t i = s0; i < std::min(in.frames(), s0 + seg); ++i) {
        phase += rate / sr;
        if (phase >= 1.0f) phase -= 1.0f;
        float lfo = shape == 0   ? bf::PhaseShiftLfo(phase)
                    : shape == 1 ? bf::SinCycle(phase)
                                 : fx::FastTanh(3.0f * bf::SinCycle(phase));
        const float x = gain * in.left[i];
        float low, high;
        split.Process(x, low, high);
        const bf::Gains g = bf::BandGains(lfo, depth * swing_max);
        const float y =
            kMakeup * (bf::Tube(g.low * low, drive) + bf::Tube(g.high * high, drive));
        const float rec[4] = {x, lfo, depth, y};
        std::fwrite(rec, sizeof(float), 4, f);
        ++total;
      }
    }
  }
  std::fclose(f);
  std::printf("wrote %zu frames (%.1f s)\n", total, total / sr);
  return 0;
}

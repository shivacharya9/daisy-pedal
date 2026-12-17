// octave_quick: the v8 ideas combined for speed.
// Version 9a of the poly-octave comparison.
//
// WHAT IT COMBINES (each idea is explained in its own v8 effect)
//   - v7's low-delay STFT at 8 kHz: 1024 frame, hop 32/64/128, so the
//     octaves lag 8/16/32 ms (T1), on low notes too.
//   - v8b's Signalsmith-style shifter (core/fx/ssm_shift.h): a smooth
//     frequency map with no bin rounding, and phases from time prediction
//     (plus neighbour votes for the octave downs). Of the three v8
//     shifters it held up best at the fastest setting.
//   - v8c's tonal mask, at half strength by default (Knob 5): it removes
//     pick noise and fizz but, at full strength, delays attacks by ~15 ms.
//     Half strength keeps most of the cleanup with near-immediate attacks.
//   - v8c's fade expander (forum lore): fading notes go quiet smoothly.
//
//   in -> 8k -> low-delay STFT -> tonal mask (K5) -> Signalsmith-style
//      shift to f/2, 2f, f/4 -> overlap-add -> fade expander -> 48k
#pragma once
#include "fx/ssm_shift.h"
#include "fx/stft_octave.h"

namespace fx::octave_quick {

using namespace fx::stft_octave;
constexpr size_t kN = 1024;
constexpr size_t kBins = kN / 2 + 1;
constexpr float kMaskBeta = 4.0f;
struct Tag {};

static Complex g_masked[kBins], g_spec[kBins];
static float g_scratch[kBins];

class Effect final : public OctaveShell<Effect> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_quick",
        "Polyphonic octaves: v8 ideas combined for speed (v9a).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Tonal filter: 0 = off, 1 = full (cleaner, but softer, later attacks)", nullptr},
        {"Latency: up=8 ms mid=16 ms down=32 ms", "Sub low cut: up=off mid=120 Hz down=200 Hz",
         "Octave EQ: up=Terrarium mid=half down=flat"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Setup() { stft_.InitTables(); }

  void Configure(size_t hop) {
    stft_.Configure(hop);
    shifter_.Reset();
    fade_ = {};
  }

  float Step(float x) {
    const float fade = fade_.Next(x, LowRateHz());
    if (stft_.Push(x)) {
      float g[kVoices];
      FrameGains(g);
      const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
      TonalMask(stft_.Cur(), g_masked, g_scratch, kBins, top, kMaskBeta, 1.0f - Knob5());
      shifter_.Process(g_masked, stft_.Prev(), stft_.Hop(), top, g, LowRateHz() / float(kN),
                       [this](float hz, float) { return SubLowCut(hz); }, g_spec);
      stft_.Synthesise(g_spec);
    }
    return stft_.Pop() * fade;
  }

 private:
  LowDelayStft<kN, Tag> stft_;
  SsmShifter<kN, Tag> shifter_;
  FadeExpander fade_;
};

}  // namespace fx::octave_quick

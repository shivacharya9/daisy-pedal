// octave_hybrid: v9b's octave down with the Terrarium's octave up.
// Version 10 of the poly-octave comparison.
//
// WHY A HYBRID
// The two engines are good at different things:
//   - The FFT shifter of v9b (octave_clear) has 3.9 Hz bins and a
//     low-delay window, so its octave downs are fast (~16-28 ms to half
//     level even on low E) and separate close low notes.
//   - The Terrarium's 80-band filter bank (octave_terrarium) makes a very
//     clean octave up: squaring each band's arrow (y^2 / |y|) has no frames,
//     so nothing to smear between frames, and the bands above ~200 Hz are
//     wide enough to ring up quickly.
// So each voice comes from the engine that does it best. Both run at
// 8 kHz on the same resampled input (the resampler is the Terrarium's).
//
// TWO NEW SUB EXPERIMENTS (asked for after v9b: "the sub is not clear")
//   - Knob 6, sub high-pass: the octave downs are only made from input
//     partials above the cutoff (a 4th-order-like slope on each partial's
//     frequency, applied in the spectrum, so it costs nothing and adds no
//     delay). Above ~100 Hz the low E string's own fundamental stops making
//     a 41 Hz sub, which is where most of the boom and the smear are.
//   - Toggle 2, sub harmonics: an analog octave divider only ever divides
//     a note's fundamental. A spectral shifter divides every partial, so
//     a note's 3rd harmonic lands at 1.5 x its fundamental, its 5th at 2.5x
//     ... all real harmonics of the sub, but they crowd the range where the
//     dry guitar already is. The shifter marks peaks that sit at 2x..8x a
//     lower peak (see MarkHarmonics in core/fx/ssm_shift.h) and turns their
//     octave downs down by 6 dB or off.
//
//   in -> 48k -> 8k -+-> low-delay STFT (2048) -> tonal mask (K5) -> shift
//                    |   down x1/2, x1/4 (K6 high-pass, T2 harmonics)
//                    |   -> overlap-add -> fade expander --------------+
//                    +-> 80 Terrarium bands -> y^2/|y| (octave up) ----+-> 48k
//                                                                         -> EQ
#pragma once
#include "fx/ssm_shift.h"
#include "fx/stft_octave.h"
#include "fx/terrarium_up.h"

namespace fx::octave_hybrid {

using namespace fx::stft_octave;
constexpr size_t kN = 2048;
constexpr size_t kBins = kN / 2 + 1;
constexpr float kMaskBeta = 4.0f;
constexpr float kMaxHighPassHz = 200.0f;  // Knob 6 fully up
struct Tag {};

static Complex g_masked[kBins], g_spec[kBins];
static float g_scratch[kBins];

class Effect final : public OctaveShell<Effect, 21, 43, 85> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_hybrid",
        "Polyphonic octaves: v9b's octave down + the Terrarium's octave up (v10).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Tonal filter on the octave downs: 0 = off, 1 = full",
         "Sub high-pass: 0 = off, 1 = 200 Hz (by input frequency)"},
        {"Sub latency: up=8 ms mid=16 ms down=32 ms",
         "Sub harmonics: up=all mid=-6 dB down=fundamentals only",
         "Octave up: up=Terrarium mid=Terrarium fast down=v9b FFT"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Setup() {
    stft_.InitTables();
    terrarium_.Init(LowRateHz());
    FixEq(1);  // Toggle 3 is the octave-up engine here, so the EQ stays at half
    up_level_.Init(LowRateHz(), 20.0f, 0.0f);
    up_mix_.Init(LowRateHz(), 20.0f, 1.0f);
    high_pass_.Init(LowRateHz(), 20.0f, 0.0f);
    first_ = true;
  }

  void Configure(size_t hop) {
    stft_.Configure(hop);
    shifter_.Reset();
    fade_ = {};
  }

  // For tests and measurements: a different fixed octave EQ (0 =
  // Terrarium, 1 = half, 2 = flat). Call after Init, before SetControls.
  void SetFixedEq(int mode) { FixEq(mode); }

  // Knob 3, Knob 6, Toggles 2 and 3 (the shell reads the rest).
  void ExtraControls(const Controls& c) {
    up_level_.SetTarget(2.0f * c.knob[2]);
    high_pass_.SetTarget(c.knob[5]);
    static constexpr float kHarm[3] = {1.0f, 0.5f, 0.0f};
    shifter_.SetHarmonicLevel(kHarm[int(c.toggle[1])]);
    const int up = int(c.toggle[2]);
    terrarium_.SetFast(up == 1 ? 8.0f : 0.0f);
    up_mix_.SetTarget(up == 2 ? 0.0f : 1.0f);  // 1 = Terrarium, 0 = FFT up
    if (first_) {
      first_ = false;
      up_level_.Snap(up_level_.Target());
      high_pass_.Snap(high_pass_.Target());
      up_mix_.Snap(up_mix_.Target());
    }
  }

  float Step(float x) {
    const float fade = fade_.Next(x, LowRateHz());
    const float mix = up_mix_.Next(), level = up_level_.Next();
    high_pass_.Next();
    // The Terrarium bank only runs while it is heard (it is ~40% of the CPU).
    const float up = mix > 1e-4f ? mix * level * terrarium_.Process(x) : 0.0f;
    if (stft_.Push(x)) {
      float g[kVoices];
      FrameGains(g);
      g[1] *= 1.0f - mix;  // the FFT octave up, when Toggle 3 is down
      shifter_.EnableUp(mix < 0.9999f);
      const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
      TonalMask(stft_.Cur(), g_masked, g_scratch, kBins, top, kMaskBeta, 1.0f - Knob5());
      const float cut = kMaxHighPassHz * high_pass_.Value();
      shifter_.Process(g_masked, stft_.Prev(), stft_.Hop(), top, g, LowRateHz() / float(kN),
                       [cut](float hz, float) { return HighPass(hz, cut); }, g_spec);
      stft_.Synthesise(g_spec);
    }
    return stft_.Pop() * fade + up;
  }

 private:
  // Weight for an octave down made from an input partial at hz: a smooth
  // 24 dB/octave-like high-pass at `cut` (off below 20 Hz).
  static float HighPass(float hz, float cut) {
    if (cut < 20.0f) return 1.0f;
    const float x = hz / cut, x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }

  LowDelayStft<kN, Tag, 3> stft_;
  SsmShifter<kN, Tag> shifter_;
  TerrariumUp terrarium_;
  FadeExpander fade_;
  Smoothed up_level_, up_mix_, high_pass_;
  bool first_ = true;
};

}  // namespace fx::octave_hybrid

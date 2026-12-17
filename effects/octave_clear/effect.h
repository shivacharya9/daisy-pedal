// octave_clear: the v8 ideas combined for clarity.
// Version 9b of the poly-octave comparison.
//
// WHAT IT COMBINES (each idea is explained in its own v8 effect)
//   - A longer frame: 2048 samples at 8 kHz (3.9 Hz bins, twice v7's
//     resolution), which separates close low notes and gave the cleanest
//     octave up of any version on your recording. The lag is still set
//     by the hop, not the frame.
//   - Three overlapping output frames instead of two (hop 21/43/85, lag
//     3 hops = 8/16/32 ms on T1): frame-to-frame differences average out,
//     which lowers the faint hiss under the octaves (15-20 dB below v9a with
//     the longer frame). The first version used four; three measured the
//     same on the recording and does 25% fewer frames (less CPU).
//   - v8b's Signalsmith-style shifter (core/fx/ssm_shift.h).
//   - v8c's tonal mask at full strength by default (Knob 5): pick noise
//     and broadband junk are not octaved. The price is softer, later
//     attacks; turn K5 down for a faster attack.
//   - v8c's fade expander.
//   - Toggle 3 middle: the sub gets a "bass voicing" EQ after octaving
//     (core/fx/sub_band.h: less 50-60 Hz boom, more 400-600 Hz
//     definition), applied as a gain per output bin.
//   - A band-pass on what feeds the sub (Knob 6 high-pass, Toggle 2
//     low-pass; core/fx/sub_band.h explains why): each octave-down bin is
//     weighted by the input frequency it was shifted from.
//
//   in -> 8k -> low-delay STFT (2048) -> tonal mask (K5) -> Signalsmith-
//      style shift -> 3x overlap-add -> fade expander -> 48k
#pragma once
#include "fx/ssm_shift.h"
#include "fx/stft_octave.h"
#include "fx/sub_band.h"

namespace fx::octave_clear {

using namespace fx::stft_octave;
constexpr size_t kN = 2048;
constexpr size_t kBins = kN / 2 + 1;
constexpr float kMaskBeta = 4.0f;
struct Tag {};

static Complex g_masked[kBins], g_spec[kBins];
static float g_scratch[kBins];
static float g_voicing[kBins];  // the sub's bass voicing per output bin

class Effect final : public OctaveShell<Effect, 21, 43, 85> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_clear",
        "Polyphonic octaves: v8 ideas combined for clarity (v9b).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)",
         "Tonal filter: 0 = off, 1 = full (cleaner, but softer, later attacks)",
         "Sub high-pass: 0 = off, 1 = 250 Hz (by input frequency)"},
        {"Latency: up=8 ms mid=16 ms down=32 ms", "Sub low-pass: up=off mid=1 kHz down=600 Hz",
         "Octave EQ: up=Terrarium mid=half + bass voicing on the sub down=flat"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Setup() {
    stft_.InitTables();
    high_pass_.Init(LowRateHz(), 20.0f, 0.0f);
    first_ = true;
    SubVoicing v;
    v.Init(LowRateHz());
    for (size_t b = 0; b < kBins; ++b) g_voicing[b] = v.Magnitude(float(b) * LowRateHz() / float(kN));
  }

  // Knob 6 and Toggle 2: the sub's input band (core/fx/sub_band.h).
  void ExtraControls(const Controls& c) {
    high_pass_.SetTarget(c.knob[5]);
    low_pass_hz_ = kSubLowPassHz[int(c.toggle[1])];
    voiced_ = c.toggle[2] == Toggle::Middle;
    if (first_) {
      first_ = false;
      high_pass_.Snap(high_pass_.Target());
    }
  }

  void Configure(size_t hop) {
    stft_.Configure(hop);
    shifter_.Reset();
    fade_ = {};
  }

  float Step(float x) {
    const float fade = fade_.Next(x, LowRateHz());
    high_pass_.Next();
    if (stft_.Push(x)) {
      float g[kVoices];
      FrameGains(g);
      const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
      TonalMask(stft_.Cur(), g_masked, g_scratch, kBins, top, kMaskBeta, 1.0f - Knob5());
      shifter_.Process(g_masked, stft_.Prev(), stft_.Hop(), top, g, LowRateHz() / float(kN),
                       [hp = kSubHighPassMaxHz * high_pass_.Value(), lp = low_pass_hz_,
                        voiced = voiced_, per_bin = float(kN) / LowRateHz()](float in_hz,
                                                                             float out_hz) {
                         const float w = SubBandWeight(in_hz, hp, lp);
                         return voiced ? w * g_voicing[size_t(out_hz * per_bin + 0.5f)] : w;
                       },
                       g_spec);
      stft_.Synthesise(g_spec);
    }
    return stft_.Pop() * fade;
  }

 private:
  LowDelayStft<kN, Tag, 3> stft_;
  SsmShifter<kN, Tag> shifter_;
  FadeExpander fade_;
  Smoothed high_pass_;
  float low_pass_hz_ = 0.0f;
  bool first_ = true, voiced_ = false;
};

}  // namespace fx::octave_clear

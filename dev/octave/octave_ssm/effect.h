// octave_ssm: octaves by Signalsmith Stretch-style phase prediction.
// Version 8b of the poly-octave comparison.
//
// WHERE IT COMES FROM
// Signalsmith Stretch (Geraint Luff, MIT licence, (c) 2022 Signalsmith
// Audio Ltd., github.com/Signalsmith-Audio/signalsmith-stretch) is an
// open-source pitch/time library that is often praised on audio forums
// (KVR, Audio Developer Conference talk "Four Ways To Write A
// Pitch-Shifter", 2022) for clean polyphonic shifting. This is its
// pitch-shift core, re-implemented for our low-delay STFT and 3 voices.
//
// WHAT IT DOES DIFFERENTLY FROM v7
// 1. A smooth frequency map instead of copied regions. Peaks are the runs
//    of bins louder than a heavily smoothed copy of the spectrum; each
//    peak's centre is the energy-weighted *average* bin (fractional, no
//    rounding). Every output bin b then reads a fractional input bin u(b):
//    exactly r x the peak at each peak, and a smooth S-curve (smoothstep)
//    between peaks, so no bins collide or are left empty, and there are
//    no hard region edges.
// 2. Phase from prediction plus locking. Signalsmith Stretch gives every
//    output bin a vote between a time prediction (last frame's output,
//    advanced at the bin's output frequency) and its neighbours' phases.
//    That did not survive our low-delay window (below), so here:
//      - each peak gets one reference phase: the time predictions of the
//        bins around it, each turned back by the input's phase there,
//        summed (louder bins count more);
//      - every output bin takes its nearest peak's reference plus the
//        input's own phase at its (fractional) input position, so a
//        note's bins stay in step ("identity" phase locking, Laroche &
//        Dolson 1999, as in v1 and v7).
//
// WHAT HAD TO CHANGE FOR A LOW-DELAY WINDOW (measured)
// Our lopsided window gives each lobe a steep phase slope across bins, so
// Signalsmith's per-bin votes, interpolated at fractional positions, let
// the bins of one note drift apart: a low E + B power chord lost most of
// its octave up, and pure tones lost level at small hops. The tests caught
// it; the locked version keeps chords whole. Also: phases are interpolated
// as unit arrows (no complex magnitudes mixed in), and a peak must reach
// -60 dB of the loudest bin (our window's sidelobes made many false peaks).
//
// The shifter itself is in core/fx/ssm_shift.h, because the v9 versions
// reuse it.
//
//   in -> 8k -> low-delay STFT -> peaks -> frequency map -> per voice:
//      locked phase prediction -> IFFT -> overlap-add -> 48k
#pragma once
#include "fx/ssm_shift.h"
#include "fx/stft_octave.h"

namespace fx::octave_ssm {

using namespace fx::stft_octave;
constexpr size_t kN = 1024;
constexpr size_t kBins = kN / 2 + 1;
struct Tag {};

static Complex g_spec[kBins];

class Effect final : public OctaveShell<Effect> {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_ssm",
        "Polyphonic octaves: Signalsmith-style frequency map and phase prediction (v8b).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)", nullptr,
         nullptr},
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
  }

  float Step(float x) {
    if (stft_.Push(x)) {
      float g[kVoices];
      FrameGains(g);
      const size_t top = size_t(kMaxInHz * float(kN) / LowRateHz());
      shifter_.Process(stft_.Cur(), stft_.Prev(), stft_.Hop(), top, g, LowRateHz() / float(kN),
                       [this](float hz, float) { return SubLowCut(hz); }, g_spec);
      stft_.Synthesise(g_spec);
    }
    return stft_.Pop();
  }

 private:
  LowDelayStft<kN, Tag> stft_;
  SsmShifter<kN, Tag> shifter_;
};

}  // namespace fx::octave_ssm

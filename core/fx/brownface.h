// brownface.h: the pieces of a 1960-63 Fender "brownface" harmonic vibrato,
// shared by effects/harmtrem_vintage (the circuit model) and
// effects/harmtrem_neural (which uses only the LFO and learns the rest).
//
// The real circuit, in four steps:
//   1. Split. The preamp output feeds two passive RC filters:
//        low band:  220 k + 5 nF   -> 1st-order low-pass,  f = 1/(2 pi R C) = 145 Hz
//        high band: 250 pF + 1 M   -> 1st-order high-pass, f = 637 Hz
//      Each rolls off at only 6 dB/octave and there is a gap between 145 and
//      637 Hz, so the two bands overlap loosely and the low-mids sit in
//      neither. At 300 Hz each band is down about 7 dB and they are 128
//      degrees apart in phase, so even with the LFO stopped the sum has a
//      broad dip (about -8 dB) in the low mids: the "scooped" brownface
//      vibrato tone. When the LFO makes one band louder than the other, the
//      depth and centre of that dip move: the "phasey" sweep people hear.
//   2. LFO. A triode phase-shift oscillator (three RC sections around one
//      12AX7 half) makes a roughly sine wave, a few Hz. The tube bends the
//      peaks, so it is slightly flattened and a little lopsided. A second
//      triode inverts it to get the opposite-phase copy. That inverter's gain
//      is not exactly 1, so the two copies are not perfect mirrors.
//   3. Modulate. Each band goes through its own triode, and that triode's
//      grid bias is pushed up and down by one LFO copy. A triode's gain
//      (its transconductance) grows roughly like the square root of how far
//      the grid is above cut-off (Child's 3/2-power law: plate current ~
//      v^1.5, so gain = d(current)/dv ~ v^0.5). So pushing the bias down
//      drops the gain faster than pushing it up raises it, and a big swing
//      drives the tube into cut-off (gain 0) for part of the cycle. That
//      asymmetry is the vintage "throb": the dips are sharper than the peaks.
//   4. Recombine. The two triode outputs are mixed through resistors.
//
// What is modelled here, and what isn't:
//   - The filter values come from published schematics of the circuit.
//   - The LFO shape (flattened, lopsided sine) and the 0.85 inverter gain
//     are reasonable assumptions, not measurements of a real amp.
//   - The square-root gain law is the textbook triode law. Real tubes vary.
//   - Not modelled: the small low-frequency "tick" from bias leaking into
//     the audio (the opposite-phase design mostly cancels it), the amp's
//     tone stack, power amp and speaker.
#pragma once
#include <cmath>

#include "fx/dsp.h"

namespace fx::brownface {

constexpr float kLowHz = 144.7f;   // 1 / (2 pi * 220e3 * 5e-9)
constexpr float kHighHz = 636.6f;  // 1 / (2 pi * 1e6 * 250e-12)
constexpr float kInverterGain = 0.85f;

// sin(2 pi phase) for phase in [0, 1), without calling sinf. A parabola
// fitted through 0, the peak and the next zero, then refined once
// (Bhaskara-style); max error 0.1%, plenty for an LFO.
inline float SinCycle(float phase) {
  float x = phase < 0.5f ? phase : phase - 1.0f;  // -0.5 .. 0.5
  float y = 8.0f * x - 16.0f * x * std::fabs(x);  // parabola, peak 1 at 0.25
  return 0.225f * (y * std::fabs(y) - y) + y;
}

// The phase-shift oscillator: a sine bent by the tube. Pushing it a little
// off-centre into a soft saturator flattens one peak more than the other.
// Rescaled so it still swings exactly from -1 to +1.
inline float PhaseShiftLfo(float phase) {
  constexpr float kDrive = 1.3f, kOffset = 0.18f;
  // tanh(kDrive * (+1 + kOffset)) and tanh(kDrive * (-1 + kOffset)), with
  // the same FastTanh the per-sample code uses, so the ends map exactly.
  const float hi = FastTanh(kDrive * (1.0f + kOffset));
  const float lo = FastTanh(kDrive * (-1.0f + kOffset));
  const float y = FastTanh(kDrive * (SinCycle(phase) + kOffset));
  return (2.0f * y - (hi + lo)) / (hi - lo);
}

// Triode gain vs grid swing u (1 = resting bias, 0 = cut-off).
inline float TriodeGain(float u) {
  return u > 1e-6f ? u * FastRsqrt(u) : 0.0f;  // sqrt(u), 0 below cut-off
}

// The two band gains for one LFO value. `swing` is how far the LFO moves
// the bias: 1.0 just reaches cut-off at the LFO peak, more spends part of
// the cycle fully off.
struct Gains {
  float low, high;
};
inline Gains BandGains(float lfo, float swing) {
  return {TriodeGain(1.0f + swing * lfo),
          TriodeGain(1.0f - kInverterGain * swing * lfo)};
}

// The passive split: one-pole low-pass for the lows, and "input minus a
// one-pole low-pass" (which is exactly a one-pole high-pass) for the highs.
struct BandSplit {
  OnePoleLowpass lp, hp_lp;
  void Set(float low_hz, float high_hz, float sr) {
    lp.SetCutoff(low_hz, sr);
    hp_lp.SetCutoff(high_hz, sr);
  }
  void Reset() {
    lp.Reset();
    hp_lp.Reset();
  }
  void Process(float x, float& low, float& high) {
    low = lp.Process(x);
    high = x - hp_lp.Process(x);
    // After the input stops, the filter memories decay forever towards
    // zero and end up as "denormal" floats (very slow on desktop CPUs).
    lp.z = FlushDenormal(lp.z);
    hp_lp.z = FlushDenormal(hp_lp.z);
  }
};

// A triode gain stage driven hard enough to round off peaks. `k` = 1 is
// nearly clean for guitar levels; larger k saturates sooner. Dividing by k
// keeps small signals at unity gain.
inline float Tube(float x, float k) { return FastTanh(k * x) / k; }

}  // namespace fx::brownface

// saturation.h: what happens at the record head, in two flavours.
//
// Both sit inside the echo loop, before the tape. That placement matters:
// every repeat goes through the record head again, so each repeat is a
// little more saturated, compressed and rounded than the last, and the
// saturation is also what stops a high Repeats setting from running away
// (it caps the loop's level, so "runaway" becomes a stable, singing
// oscillation instead of a blast). The dry signal never passes through it.
//
// Tape (Toggle 3 up): a studio/echo-deck record chain.
//   pre-emphasis  +6 dB treble shelf. Real recorders boost treble before
//                 the tape (and cut it again on playback) to push the
//                 treble above the tape hiss. Side effect: treble
//                 saturates first, so loud repeats get softer, rounder
//                 highs, the classic tape "glue".
//   hysteresis    fx::Hysteresis (Jiles-Atherton magnetic model). The
//                 Saturation knob raises the drive: more compression,
//                 odd harmonics, and the slight lag of the hysteresis
//                 loop. Kept deliberately gentle, like real tape.
//   de-emphasis   the matching -6 dB shelf.
//
// Lo-fi deck / vinyl (Toggle 3 down): dramatic and deliberately coloured.
//   ALC           cheap cassette recorders had Automatic Level Control: a
//                 fast compressor that pumps and breathes. Its strength
//                 follows the knob. (Turn-down only, see Process().)
//   band-limit    120 Hz high-pass in, 4.8 kHz low-pass out, like a
//                 portable deck or a worn record.
//   asymmetric    a tube-like curve that clips one side earlier than the
//   clipping      other (even harmonics, "warm" rather than "buzzy"), the
//                 sound of an overdriven record amplifier or a groove
//                 being tracked hard.
//   warmth        +2 dB around 250 Hz, the low-mid bloom of vinyl
//                 playback (RIAA-ish curve, simplified).
//   crackle       added at the output (noise.h), not here.
#pragma once
#include <cmath>

#include "fx/biquad.h"
#include "fx/dsp.h"
#include "fx/hysteresis.h"

namespace fx::tape_echo {

class TapeSaturation {
 public:
  void Init(float sr) {
    hyst_.Init(sr, kC);
    pre_.Set(Biquad::kHighShelf, 3000, 6.0, 0.7, sr);
    de_.Set(Biquad::kHighShelf, 3000, -6.0, 0.7, sr);
    dc_.Init(sr);
  }
  // amount 0..1 (smoothed by the caller).
  float Process(float x, float amount) {
    // Drive -4.4 dB .. +9.5 dB. Reversibility stays high (a well-biased
    // deck): quiet signals pass cleanly and only loud ones saturate.
    // Real tape is gentle: ~3% distortion at its rated level. The first
    // version went to +18 dB and lowered c with the knob; on strummed
    // chords that was fuzz, and since the loop re-saturates every repeat,
    // the intermodulation piled up into a "crinkle".
    const float drive = 0.6f * FastExp2(2.32f * amount);
    // Gain staging: the model's gain is ~0.764 c for tiny signals and
    // ~0.29 + 0.41 c mid-range before it saturates (1 kHz sines); at
    // c = 0.85 both are ~0.65. Inside a feedback loop the *highest* gain is
    // what matters, so divide by it: then no level can come back louder
    // than it went in. OutputMakeup() restores loudness for what you hear.
    const float makeup = 1.0f / (kPeakGain * drive);
    const float y = hyst_.Process(drive * pre_.Process(x));
    return dc_.Process(de_.Process(y * makeup));
  }
  // Gain for the echo you hear (see LofiSaturation::OutputMakeup).
  static float OutputMakeup(float amount) { return 1.0f + kTapeMakeup * amount; }
  static constexpr float kTapeMakeup = 0.3f;  // +2.3 dB at full
  static constexpr float kC = 0.85f;  // reversibility (bias), see hysteresis.h
  static constexpr float kPeakGain = 0.66f;  // max(0.764 c, 0.29 + 0.41 c), rounded up

 private:
  Hysteresis hyst_;
  Biquad pre_, de_;
  DcBlocker dc_;
};

class LofiSaturation {
 public:
  void Init(float sr) {
    hp_.Set(Biquad::kHighPass, 120, 0, 0.7, sr);
    lp_.Set(Biquad::kLowPass, 4800, 0, 0.7, sr);
    warm_.Set(Biquad::kPeak, 250, 2.0, 0.8, sr);
    dc_.Init(sr);
    atk_ = 1.0f - std::exp(-1.0f / (0.004f * sr));
    rel_ = 1.0f - std::exp(-1.0f / (0.25f * sr));
    env_ = 0.0f;
  }
  float Process(float x, float amount) {
    x = hp_.Process(x);
    // ALC: a fast compressor that pulls loud notes down toward 0.15. It
    // only ever turns down (never up): anything inside the echo loop that
    // boosts quiet signals would make the repeats grow instead of fade.
    const float a = std::fabs(x);
    env_ += (a > env_ ? atk_ : rel_) * (a - env_);
    const float over = Clamp(0.15f / (env_ + 1e-6f), 0.2f, 1.0f);
    const float alc = 1.0f + amount * (over - 1.0f);
    // Drive +0 .. +20 dB into an asymmetric tanh. The constant b shifts
    // the curve sideways so one half of the wave clips earlier than the
    // other (even harmonics); subtracting tanh(b) keeps zero in = zero out.
    const float drive = 1.0f + 9.0f * amount;
    const float y = FastTanh(drive * alc * x + kBias) - kTanhBias;
    // Divide by the slope at zero, drive * (1 - tanh^2 b), so quiet signals
    // pass at unity: the loop stays stable at any setting and only loud
    // signals get squashed. OutputMakeup() restores loudness outside the loop.
    const float unity = 1.0f / (drive * (1.0f - kTanhBias * kTanhBias));
    return dc_.Process(warm_.Process(lp_.Process(y * unity)));
  }

  // Gain for the echo you hear (not the echo that feeds back). Squashed
  // repeats would otherwise sound quieter the harder you drive them.
  static float OutputMakeup(float amount) {
    const float drive = 1.0f + 9.0f * amount;
    return FastExp2(0.45f * FastLog2(drive * (1.0f - kTanhBias * kTanhBias)));
  }

 private:
  static constexpr float kBias = 0.3f;
  static constexpr float kTanhBias = 0.29131261f;  // tanh(0.3)
  Biquad hp_, lp_, warm_;
  DcBlocker dc_;
  float atk_ = 0.0f, rel_ = 0.0f, env_ = 0.0f;
};

}  // namespace fx::tape_echo

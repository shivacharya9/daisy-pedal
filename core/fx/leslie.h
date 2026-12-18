// leslie.h: a rotating-speaker (Leslie) simulation, mono in, stereo out.
//
// A Leslie splits the signal at ~800 Hz. The highs play through a horn
// spinning on a rotor; the lows through a speaker firing into a spinning
// drum with a scoop that throws the sound around. Two things happen as a
// rotor turns, and both are modelled here, per rotor:
//   - Amplitude: the sound is loudest when the horn (or scoop) points at
//     the listener and quieter when it points away (tremolo).
//   - Doppler: the horn mouth travels on a ~15 cm radius, so its distance
//     to the listener swings by a few tenths of a millisecond; a moving
//     delay line turns that into the pitch wobble (vibrato).
// The two effects are a quarter turn apart in a real cabinet (closest =
// loudest, but the pitch is highest while it is approaching), which comes
// for free from using cos() for both: the delay's slope is a sine.
// Stereo comes from two virtual mics on opposite sides of the cabinet: one
// hears the horn approach while the other hears it recede.
//
// Speed: "chorale" (slow) and "tremolo" (fast). The horn is light and
// changes speed in about a second; the heavy drum takes several seconds.
// That mismatch while switching is a big part of the Leslie sound.
#pragma once
#include <cmath>

#include "fx/mod_delay.h"
#include "fx/smooth.h"

namespace fx {

class Leslie {
 public:
  void Init(float sample_rate) {
    sr_ = sample_rate;
    horn_.Reset();
    drum_.Reset();
    horn_rot_.Reset(0.0f);
    drum_rot_.Reset(2.0f);  // the rotors aren't in step
    lp1_ = lp2_ = 0.0f;
    split_a_ = 1.0f - std::exp(-6.28318531f * kCrossoverHz / sr_);
    fast_ = true;
    horn_hz_ = kHornFastHz;
    drum_hz_ = kDrumFastHz;
    depth_.Init(sr_, 20.0f, 0.5f);
    max_horn_ = 0.5f * kHornDopplerMs * 0.001f * sr_;  // half: (1 - c) spans 0..2
    max_drum_ = 0.5f * kDrumDopplerMs * 0.001f * sr_;
  }
  // Empty the delay lines (before fading in after being off).
  void Clear() {
    horn_.Reset();
    drum_.Reset();
    lp1_ = lp2_ = 0.0f;
  }
  void SetFast(bool fast) { fast_ = fast; }
  bool Fast() const { return fast_; }
  // 0 = a still speaker (crossover only), 1 = deepest.
  void SetIntensity(float k) { depth_.SetTarget(k); }
  void SnapIntensity() { depth_.Snap(depth_.Target()); }

  // Once per block of n samples: let the rotors speed up or slow down.
  void BeginBlock(size_t n) {
    const float t = float(n) / sr_;
    const float hz_h = fast_ ? kHornFastHz : kHornSlowHz, hz_d = fast_ ? kDrumFastHz : kDrumSlowHz;
    horn_hz_ += (1.0f - std::exp(-t / (fast_ ? kHornUpS : kHornDownS))) * (hz_h - horn_hz_);
    drum_hz_ += (1.0f - std::exp(-t / (fast_ ? kDrumUpS : kDrumDownS))) * (hz_d - drum_hz_);
    horn_rot_.SetRate(horn_hz_, sr_);
    drum_rot_.SetRate(drum_hz_, sr_);
  }

  void Process(float x, float& out_l, float& out_r) {
    // Crossover: two one-pole low-passes for the drum, and the rest
    // (x - low) for the horn, so the two always add back up to x.
    lp1_ += split_a_ * (x - lp1_);
    lp2_ += split_a_ * (lp1_ - lp2_);
    const float low = lp2_, high = x - lp2_;
    horn_.Write(high);
    drum_.Write(low);
    horn_rot_.Step();
    drum_rot_.Step();
    const float d = depth_.Next();
    const float hc = horn_rot_.Cos(), dc = drum_rot_.Cos();
    // Mic A faces angle 0, mic B the opposite side (cos -> -cos).
    const float a = Hear(horn_, hc, d * max_horn_, d * kHornAm) + Hear(drum_, dc, d * max_drum_, d * kDrumAm);
    const float b = Hear(horn_, -hc, d * max_horn_, d * kHornAm) + Hear(drum_, -dc, d * max_drum_, d * kDrumAm);
    // Not fully hard-panned: each side hears a little of the other mic.
    out_l = kNear * a + kFar * b;
    out_r = kNear * b + kFar * a;
  }

 private:
  // One rotor heard by one mic. c = cos(angle to the mic): 1 = pointing at
  // it. Closer means a shorter delay and a louder sound. The make-up gain
  // keeps the average level the same at any intensity.
  static float Hear(const ModDelay<256>& line, float c, float doppler, float am) {
    const float delay = 2.0f + doppler * (1.0f - c);
    const float gain = (1.0f - am * 0.5f * (1.0f - c)) / (1.0f - 0.5f * am);
    return gain * line.Read(delay);
  }

  static constexpr float kCrossoverHz = 800.0f;
  // Classic speeds (Hz) and spin-up/down time constants (s).
  static constexpr float kHornSlowHz = 0.83f, kHornFastHz = 6.7f;
  static constexpr float kDrumSlowHz = 0.7f, kDrumFastHz = 5.8f;
  static constexpr float kHornUpS = 0.35f, kHornDownS = 0.6f;
  static constexpr float kDrumUpS = 1.6f, kDrumDownS = 2.2f;
  // At full intensity: delay swing (ms, peak to peak) and tremolo depth.
  static constexpr float kHornDopplerMs = 0.9f, kDrumDopplerMs = 0.4f;
  static constexpr float kHornAm = 0.8f, kDrumAm = 0.45f;
  static constexpr float kNear = 0.75f, kFar = 0.25f;

  float sr_ = 48000.0f, split_a_ = 0.1f, lp1_ = 0.0f, lp2_ = 0.0f;
  float horn_hz_ = kHornFastHz, drum_hz_ = kDrumFastHz, max_horn_ = 0.0f, max_drum_ = 0.0f;
  bool fast_ = true;
  ModDelay<256> horn_, drum_;
  Rotor horn_rot_, drum_rot_;
  Smoothed depth_;
};

}  // namespace fx

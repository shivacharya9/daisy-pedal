// noise.h: tape hiss (two flavours) and vinyl crackle.
//
// Hiss is random noise with a particular tilt. The tilt is what makes it
// sound like a specific medium:
//   Reel-to-reel / tape echo: broadband and fairly smooth. Tape noise rises
//     toward the treble after the playback EQ, then the head's own
//     bandwidth rolls it off: "shhh".
//   Cassette (no Dolby): the slow 4.76 cm/s tape puts the noise higher and
//     narrower, peaking around 5-8 kHz: a thinner, brighter "ssss". Cheap
//     decks also leak mains hum (60 Hz and harmonics, US mains) and motor
//     rumble, and the tape adds "modulation noise": extra noise that
//     appears only while signal is present, because the magnetic particles
//     are uneven and the signal itself gets randomly modulated by them.
//
// Crackle is a different animal: sparse random clicks (dust in a vinyl
// groove) plus rarer, bigger and duller pops (scratches).
#pragma once
#include <cmath>

#include "effects/tape_echo/transport.h"
#include "fx/biquad.h"
#include "fx/dsp.h"

namespace fx::tape_echo {

class Hiss {
 public:
  void Init(float sr) {
    sr_ = sr;
    rng_.s = 0xa5a5a5a5u;
    // Reel: +4 dB treble shelf from 4 kHz, gentle roll-off at 14 kHz, and
    // a high-pass so the hiss doesn't rumble.
    reel_[0].Set(Biquad::kHighShelf, 4000, 4.0, 0.7, sr);
    reel_[1].Set(Biquad::kLowPass, 14000, 0, 0.6, sr);
    reel_[2].Set(Biquad::kHighPass, 150, 0, 0.6, sr);
    // Cassette: a broad +9 dB hump at 6.5 kHz on a thinner base.
    cas_[0].Set(Biquad::kPeak, 6500, 9.0, 0.8, sr);
    cas_[1].Set(Biquad::kLowPass, 11000, 0, 0.7, sr);
    cas_[2].Set(Biquad::kHighPass, 400, 0, 0.7, sr);
    modband_.Set(Biquad::kHighPass, 1200, 0, 0.7, sr);
    rumble_.Set(Biquad::kLowPass, 35, 0, 0.7, sr);
    // Measure each chain's output level once so both flavours come out at
    // the same RMS for the same knob setting (Init never runs in audio).
    reel_norm_ = 1.0f / MeasureRms(reel_);
    cas_norm_ = 1.0f / MeasureRms(cas_);
    hum_ph_ = 0.0f;
  }

  // reel_gain / cas_gain: smoothed levels (RMS, linear) for each flavour.
  // signal_env: level of the echo, for cassette modulation noise.
  float Next(float reel_gain, float cas_gain, float signal_env) {
    float out = 0.0f;
    const float w = rng_.Bi();
    if (reel_gain > 1e-7f) {
      float x = w;
      for (auto& b : reel_) x = b.Process(x);
      out += reel_gain * reel_norm_ * x;
    }
    if (cas_gain > 1e-7f) {
      float x = w;
      for (auto& b : cas_) x = b.Process(x);
      // Modulation noise: band noise scaled by the signal, up to +6 dB over
      // the hiss when the echo is loud.
      const float mod = modband_.Process(rng_.Bi()) * 1.6f * Clamp(4.0f * signal_env, 0.0f, 1.0f);
      // Hum: 60 Hz with a buzzy 2nd/3rd harmonic, 14 dB under the hiss.
      hum_ph_ += 60.0f / sr_;
      if (hum_ph_ >= 1.0f) hum_ph_ -= 1.0f;
      const float p = kTwoPi * hum_ph_;
      const float hum = 0.2f * (std::sin(p) + 0.6f * std::sin(2 * p) + 0.35f * std::sin(3 * p));
      const float rumble = 6.0f * rumble_.Process(rng_.Bi());
      out += cas_gain * (cas_norm_ * x + mod + hum + rumble);
    }
    return out;
  }

 private:
  float MeasureRms(Biquad (&chain)[3]) {
    Rng r;
    r.s = 0x31415926u;
    double acc = 0;
    const int n = int(sr_);
    for (int i = 0; i < n; ++i) {
      float x = r.Bi();
      for (auto& b : chain) x = b.Process(x);
      if (i > n / 4) acc += double(x) * x;
    }
    for (auto& b : chain) b.z1 = b.z2 = 0.0f;
    return float(std::sqrt(acc / (n - n / 4 - 1)));
  }

  float sr_ = 48000.0f;
  Rng rng_;
  Biquad reel_[3], cas_[3], modband_, rumble_;
  float reel_norm_ = 1.0f, cas_norm_ = 1.0f, hum_ph_ = 0.0f;
};

class Crackle {
 public:
  void Init(float sr) {
    sr_ = sr;
    rng_.s = 0xc0ffee11u;
    click_hp_.Set(Biquad::kHighPass, 900, 0, 0.7, sr);
    pop_lp_.Set(Biquad::kLowPass, 1800, 0, 0.7, sr);
    click_env_ = pop_env_ = 0.0f;
    click_decay_ = std::exp(-1.0f / (0.0004f * sr));  // 0.4 ms clicks
    pop_decay_ = std::exp(-1.0f / (0.004f * sr));     // 4 ms pops
  }

  // amount 0..1: density and level. Output peaks around -26 dBFS at most.
  float Next(float amount) {
    if (amount <= 0.0f && click_env_ < 1e-6f && pop_env_ < 1e-6f) return 0.0f;
    // Dust: up to ~25 clicks per second, sizes skewed small (cubed uniform).
    if (rng_.Uni() < 25.0f * amount / sr_) {
      const float u = rng_.Uni();
      click_env_ = 0.05f * (0.15f + u * u * u);
    }
    // Scratches: up to ~0.5 pops per second.
    if (rng_.Uni() < 0.5f * amount / sr_) pop_env_ = 0.04f + 0.03f * rng_.Uni();
    const float click = click_hp_.Process(click_env_ * rng_.Bi());
    const float pop = pop_lp_.Process(pop_env_ * (rng_.Uni() > 0.5f ? 1.0f : -1.0f));
    click_env_ = FlushDenormal(click_env_ * click_decay_);
    pop_env_ = FlushDenormal(pop_env_ * pop_decay_);
    return FlushDenormal(click + pop);
  }

 private:
  float sr_ = 48000.0f;
  Rng rng_;
  Biquad click_hp_, pop_lp_;
  float click_env_ = 0.0f, pop_env_ = 0.0f, click_decay_ = 0.0f, pop_decay_ = 0.0f;
};

}  // namespace fx::tape_echo

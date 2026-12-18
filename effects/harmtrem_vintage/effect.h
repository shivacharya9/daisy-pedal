// Harmonic tremolo, approach 1: a digital model of the 1960-63 Fender
// "brownface" harmonic vibrato circuit.
//
// Plain tremolo turns the whole signal up and down. Harmonic tremolo splits
// the guitar into a low band and a high band and turns them up and down in
// OPPOSITE phase: while the bass swells, the treble fades, and vice versa.
// The overall level stays fairly steady, so instead of a volume throb you
// hear the tone swing between dark and bright, plus a phasey sweep where
// the bands overlap. Fender only used it for a few years because it needed
// extra tubes; that rarity is part of its reputation.
//
// Signal flow (one channel):
//
//            +-> low-pass 145 Hz -> triode, bias pushed by +LFO  --+
//   in ------+                                                     +--> sum -> level -> out
//            +-> high-pass 637 Hz -> triode, bias pushed by -LFO --+
//
// core/fx/brownface.h explains each block and which parts are taken from
// the schematic and which are assumptions. In short: the filters are the
// real component values (1st-order, 6 dB/octave, with a deliberate gap
// that scoops the low mids); the LFO is a slightly flattened, lopsided
// sine like a tube phase-shift oscillator; each band's gain follows the
// square-root triode law, so dips are sharper than peaks and high
// intensity drives the tubes into cut-off (the "throb").
//
// Why the level stays steady: a band's gain is sqrt(1 + swing * lfo), so
// its POWER is 1 + swing * lfo, which averages to exactly 1 over an LFO
// cycle. Turning up intensity doesn't make the effect louder or quieter on
// average, only more animated.
//
// Stereo (Toggle 2): the amp was mono. "Wide" runs the right channel's LFO
// a quarter cycle ahead; "swap" runs it half a cycle ahead, so the left
// side is bass-heavy exactly when the right side is treble-heavy.
#pragma once
#include <cmath>

#include "fx/brownface.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::harmtrem_vintage {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "harmtrem_vintage",
        "Brownface harmonic tremolo: 145 Hz / 637 Hz split, opposite-phase "
        "triode gain, tube LFO.",
        {"Speed (1 to 10 Hz)", "Intensity (0 to 100%)",
         "Crossover (x0.5 to x2, noon = stock)", "Level (-9 to +9 dB)",
         "Tube bias (soft to deep throb + grit)", nullptr},
        {"LFO: up=tube oscillator mid=pure sine down=rounded square",
         "Stereo: up=mono mid=wide (90 deg) down=swap (180 deg)",
         "Listen: up=both bands mid=low band only down=high band only"},
        "Tap tempo (two taps set the speed; move Knob 1 to go back)",
        0.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    rate_hz_.Init(sr_, 50.0f, 4.0f);
    intensity_.Init(sr_, 20.0f, 0.5f);
    xover_.Init(sr_, 30.0f, 1.0f);
    level_.Init(sr_, 20.0f, 1.0f);
    bias_.Init(sr_, 30.0f, 0.5f);
    tap_.Init(sr_);
    split_l_.Reset();
    split_r_.Reset();
    UpdateSplit(1.0f);
    phase_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    tap_.Tap(c.fs1_pressed, c.knob[0]);
    const float knob_rate = MapExp(c.knob[0], 1.0f, 10.0f);
    rate_hz_.SetTarget(tap_.Active() ? tap_.RateHz() : knob_rate);
    intensity_.SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    xover_.SetTarget(MapExp(c.knob[2], 0.5f, 2.0f));
    level_.SetTarget(MapDb(c.knob[3], -9.0f, 9.0f));
    bias_.SetTarget(MapLin(c.knob[4], 0.0f, 1.0f));
    shape_ = c.toggle[0];
    stereo_offset_ = c.toggle[1] == Toggle::Up ? 0.0f
                     : c.toggle[1] == Toggle::Middle ? 0.25f : 0.5f;
    listen_ = c.toggle[2];
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    tap_.Tick(n);
    // Filter coefficients need an exp(), so update them once per block
    // from the smoothed knob. 48 small steps per second can't click.
    UpdateSplit(xover_.Value());
    for (size_t i = 0; i < n; ++i) {
      xover_.Next();
      const float intensity = intensity_.Next();
      const float bias = bias_.Next();
      const float level = level_.Next() * kMakeup;  // applied before the limiter
      phase_ += rate_hz_.Next() / sr_;
      if (phase_ >= 1.0f) phase_ -= 1.0f;

      // Tube bias knob: how far full intensity swings the grid (0.8 =
      // never reaches cut-off, 1.6 = off for a good part of each cycle)
      // and how hard the triodes saturate (k = 1 clean .. 3 gritty).
      const float swing = intensity * (0.8f + 0.8f * bias);
      const float drive = 1.0f + 2.0f * bias * bias;

      float pr = phase_ + stereo_offset_;
      if (pr >= 1.0f) pr -= 1.0f;
      out_l[i] = Channel(split_l_, in_l[i], Lfo(phase_), swing, drive, level);
      out_r[i] = Channel(split_r_, in_r[i], Lfo(pr), swing, drive, level);
    }
  }

 private:
  // Makes the stock setting about as loud as the dry guitar (measured on
  // recordings/guitar-1.wav): the low-mid scoop costs a few dB.
  static constexpr float kMakeup = 1.8f;

  float Channel(brownface::BandSplit& split, float x, float lfo, float swing,
                float drive, float level) {
    float low, high;
    split.Process(x, low, high);
    const brownface::Gains g = brownface::BandGains(lfo, swing);
    const float lo = listen_ == Toggle::Down ? 0.0f : brownface::Tube(g.low * low, drive);
    const float hi = listen_ == Toggle::Middle ? 0.0f : brownface::Tube(g.high * high, drive);
    return SoftLimit(level * (lo + hi));
  }

  float Lfo(float phase) const {
    switch (shape_) {
      case Toggle::Middle:
        return brownface::SinCycle(phase);
      case Toggle::Down:  // steep but not instant edges, so no clicks
        return FastTanh(3.0f * brownface::SinCycle(phase));
      case Toggle::Up:
      default:
        return brownface::PhaseShiftLfo(phase);
    }
  }

  void UpdateSplit(float scale) {
    split_l_.Set(brownface::kLowHz * scale, brownface::kHighHz * scale, sr_);
    split_r_.Set(brownface::kLowHz * scale, brownface::kHighHz * scale, sr_);
  }

  float sr_ = 48000.0f;
  Smoothed rate_hz_, intensity_, xover_, level_, bias_;
  TapTempo tap_;
  brownface::BandSplit split_l_, split_r_;
  float phase_ = 0.0f;
  float stereo_offset_ = 0.0f;
  Toggle shape_ = Toggle::Up;
  Toggle listen_ = Toggle::Up;
};

}  // namespace fx::harmtrem_vintage

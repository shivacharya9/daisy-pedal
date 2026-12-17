// Harmonic tremolo, approach 3: an original modern design aimed at the
// smooth, wide, studio-quality sound of today's high-end harmonic tremolo
// pedals (Strymon Flint and Walrus Audio Monument/Monumental are the
// usual references). It shares no code or voicing with them; it goes after
// what reviewers praise in them:
//   - a smooth crossover with no tone loss when the effect is subtle,
//   - an even level (it should swirl, not pump),
//   - shape control from soft to choppy, and tap tempo,
//   - stereo that moves around the room instead of just doubling,
//   - an optional dose of vintage warmth (Character knob).
//
// How it differs from the brownface model (harmtrem_vintage):
//
// 1. Crossover. The vintage circuit uses gentle 6 dB/octave RC filters with
//    a gap between them, which scoops the low mids even at zero depth. Here
//    the split is a 4th-order Linkwitz-Riley crossover (core/fx/crossover.h):
//    steep (24 dB/octave), and low + high adds back to a perfectly flat
//    response. At zero depth you hear your dry tone, and the movement is a
//    clean tilt between bass and treble.
//
// 2. Equal-power gain law. Each band's gain is sqrt(1 + depth * lfo) and
//    sqrt(1 - depth * lfo). Squared, these are powers that always add to 2,
//    so the total loudness stays constant through the whole cycle (for a
//    guitar, the bands are mostly different notes and harmonics, so their
//    powers add). The peak gain is sqrt(2) = +3 dB, never more.
//
// 3. Character (Knob 6) morphs from this clean modern voice (0) to the
//    warmth of the brownface circuit (1), borrowing what measurements of
//    harmtrem_vintage on Shiv's recording showed makes it sound that way:
//    (a) a broad, fixed low-mid scoop (up to -5.5 dB, a wide bell centred on
//        the crossover), like the gap between the vintage RC filters;
//    (b) the bass swinging deeper than the treble: the treble's swing is
//        scaled by 0.85, like the vintage circuit's imperfect LFO inverter,
//        and the overall swing grows by up to 30%, so at high depth the
//        bands dip sharply (the triode "throb");
//    (c) a lopsided LFO, bent like the tube phase-shift oscillator;
//    (d) gentle tube saturation on each band (rounded peaks, a little
//        even-order warmth on loud chords);
//    (e) a moving notch: an allpass rotates the treble band's phase by up
//        to ~130 degrees at the crossover, so the bands partly cancel there
//        each time they pass through equal level (the "phasey" sweep).
//    Because every element fades in with the knob, Character 0 is exactly
//    the clean design and anything between is a blend.
//
// 4. Three-band mode (Toggle 3 middle). An extra split gives low / mid /
//    high bands driven by three LFO copies 120 degrees apart, so the
//    emphasis rotates bass -> mids -> treble. The three powers 1 + d*cos(.)
//    still add to a constant. To keep the sum flat, the low band gets the
//    allpass that the second split adds to the mid + high bands.
//
// 5. Blend mode (Toggle 3 down): the harmonic swirl plus a gentle ordinary
//    volume tremolo, a quarter cycle later, for a more pulsing feel.
//
// Stereo: in mono-in builds both outputs share one set of filters (the
// inputs are the same signal), so stereo costs only a second set of gains.
#pragma once
#include <cmath>

#include "fx/brownface.h"  // SinCycle
#include "fx/crossover.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::harmtrem_modern {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "harmtrem_modern",
        "Modern harmonic tremolo: Linkwitz-Riley split, equal-power swirl, "
        "shape morph, stereo, 2 or 3 bands.",
        {"Rate (0.5 to 12 Hz)", "Depth (0 to 100%)",
         "Crossover (150 to 1500 Hz)", "Level (-9 to +9 dB)",
         "Shape (triangle > sine at noon > square)",
         "Character (clean > brownface warmth)"},
        {"Tap division: up=1/4 mid=1/8 down=triplet",
         "Stereo: up=mono mid=wide (90 deg) down=swap (180 deg)",
         "Bands: up=2-band mid=3-band rotating down=2-band + volume"},
        "Tap tempo (move Knob 1 to go back to the knob)",
        0.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    rate_hz_.Init(sr_, 50.0f, 3.0f);
    depth_.Init(sr_, 20.0f, 0.5f);
    xover_hz_.Init(sr_, 30.0f, 474.0f);
    level_.Init(sr_, 20.0f, 1.0f);
    shape_.Init(sr_, 30.0f, 0.5f);
    character_.Init(sr_, 30.0f, 0.5f);
    tap_.Init(sr_);
    for (auto& ch : ch_) ch = Channel{};
    set_hz_ = set_char_ = -1.0f;
    UpdateFilters();
    phase_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    tap_.Tap(c.fs1_pressed, c.knob[0]);
    const float div = c.toggle[0] == Toggle::Up ? 1.0f
                      : c.toggle[0] == Toggle::Middle ? 2.0f : 3.0f;
    rate_hz_.SetTarget(tap_.Active() ? div * tap_.RateHz()
                                     : MapExp(c.knob[0], 0.5f, 12.0f));
    depth_.SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    xover_hz_.SetTarget(MapExp(c.knob[2], 150.0f, 1500.0f));
    level_.SetTarget(MapDb(c.knob[3], -9.0f, 9.0f));
    shape_.SetTarget(MapLin(c.knob[4], 0.0f, 1.0f));
    character_.SetTarget(MapLin(c.knob[5], 0.0f, 1.0f));
    stereo_offset_ = c.toggle[1] == Toggle::Up ? 0.0f
                     : c.toggle[1] == Toggle::Middle ? 0.25f : 0.5f;
    mode_ = c.toggle[2];
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    tap_.Tick(n);
    UpdateFilters();
    const bool shared = in_l == in_r;  // mono-in build: filter once
    const bool three = mode_ == Toggle::Middle;
    for (size_t i = 0; i < n; ++i) {
      xover_hz_.Next();
      character_.Next();
      const float depth = depth_.Next();
      const float shape = shape_.Next();
      const float level = level_.Next();
      phase_ += rate_hz_.Next() / sr_;
      if (phase_ >= 1.0f) phase_ -= 1.0f;
      // Character: up to 30% more swing (past cut-off at high depth, for
      // the throb), and the treble swings less than the bass.
      char_now_ = character_.Value();
      const float swing = depth * (1.0f + 0.3f * char_now_);

      float bl[3], br[3];
      Split(ch_[0], in_l[i], three, bl);
      if (shared) {
        br[0] = bl[0], br[1] = bl[1], br[2] = bl[2];
      } else {
        Split(ch_[1], in_r[i], three, br);
      }
      float pr = phase_ + stereo_offset_;
      if (pr >= 1.0f) pr -= 1.0f;
      out_l[i] = SoftLimit(level * Mix(bl, phase_, swing, depth, shape, three));
      out_r[i] = SoftLimit(level * Mix(br, pr, swing, depth, shape, three));
    }
  }

 private:
  struct Channel {
    LR4 split_a;        // the main crossover (2-band), or lower split (3-band)
    LR4 split_b;        // upper split (3-band only)
    Biquad low_ap;      // 3-band: matches split_b's phase on the low band
    Biquad char_ap;     // Character: phase rotation on the top band
    Biquad scoop;       // Character: broad low-mid bell before the split
  };

  void Split(Channel& ch, float x, bool three, float* b) {
    float low, rest;
    ch.split_a.Process(ch.scoop.Process(x), low, rest);
    float top;
    if (three) {
      float mid;
      ch.split_b.Process(rest, mid, top);
      b[0] = ch.low_ap.Process(low);
      b[1] = mid;
    } else {
      b[0] = low;
      b[1] = 0.0f;
      top = rest;
    }
    b[2] = ch.char_ap.Process(top);
    if (char_now_ > 0.0f) {
      // Tube warmth, blended in with Character (so 0 stays exactly clean).
      for (int k = 0; k < 3; ++k) b[k] += char_now_ * (brownface::Tube(b[k], 2.0f) - b[k]);
    }
  }

  // Applies the band gains for one LFO phase and sums the bands.
  float Mix(const float* b, float phase, float swing, float depth,
            float shape, bool three) const {
    if (three) {
      // Three LFO copies 120 degrees apart: low, mid, high.
      float p1 = phase + (1.0f / 3.0f), p2 = phase + (2.0f / 3.0f);
      if (p1 >= 1.0f) p1 -= 1.0f;
      if (p2 >= 1.0f) p2 -= 1.0f;
      return Gain(1.0f + swing * Lfo(phase, shape)) * b[0] +
             Gain(1.0f + swing * Lfo(p1, shape)) * b[1] +
             Gain(1.0f + TrebleSwing() * swing * Lfo(p2, shape)) * b[2];
    }
    const float lfo = Lfo(phase, shape);
    float y = Gain(1.0f + swing * lfo) * b[0] +
              Gain(1.0f - TrebleSwing() * swing * lfo) * b[2];
    if (mode_ == Toggle::Down) {
      // Blend: an ordinary volume tremolo a quarter cycle later, half depth.
      float pv = phase + 0.25f;
      if (pv >= 1.0f) pv -= 1.0f;
      y *= 1.0f - 0.25f * depth * (1.0f + Lfo(pv, shape));
    }
    return y;
  }

  // Character 1: the treble swings 0.85x as far as the bass.
  float TrebleSwing() const { return 1.0f - 0.15f * char_now_; }

  // Equal-power gain: sqrt of a power that can't go below zero.
  static float Gain(float power) {
    return power > 1e-6f ? power * FastRsqrt(power) : 0.0f;
  }

  // Shape morph, -1..1, phase 0..1. 0 = triangle, 0.5 = sine, 1 = a square
  // with rounded edges (tanh of a sine: steep but never instant, so it
  // can't click).
  float Lfo(float phase, float shape) const {
    float l = ShapedLfo(phase, shape);
    if (char_now_ > 0.0f) {
      // Character: bend it like the tube oscillator (an off-centre soft
      // clip, rescaled to -1..1), as in core/fx/brownface.h.
      constexpr float kDrive = 1.3f, kOffset = 0.18f;
      const float hi = FastTanh(kDrive * (1.0f + kOffset));
      const float lo = FastTanh(kDrive * (-1.0f + kOffset));
      const float bent = (2.0f * FastTanh(kDrive * (l + kOffset)) - (hi + lo)) / (hi - lo);
      l += char_now_ * (bent - l);
    }
    return l;
  }
  static float ShapedLfo(float phase, float shape) {
    const float s = brownface::SinCycle(phase);
    if (shape < 0.5f) {
      float t = phase + 0.25f;
      if (t >= 1.0f) t -= 1.0f;
      const float tri = 1.0f - 4.0f * std::fabs(t - 0.5f);
      const float w = 2.0f * shape;
      return tri + w * (s - tri);
    }
    const float k = 1.0f + 10.0f * (2.0f * shape - 1.0f);  // 1 .. 11
    return FastTanh(k * s) / FastTanh(k);
  }

  // Recompute filter coefficients when the smoothed knobs have moved
  // enough to matter (0.3% in frequency is far below what you can hear).
  void UpdateFilters() {
    const float hz = xover_hz_.Value(), c = character_.Value();
    if (std::fabs(hz - set_hz_) > 0.003f * hz || std::fabs(c - set_char_) > 0.004f) {
      // 3-band: splits an octave each side of the knob's frequency.
      const float lo = mode_ == Toggle::Middle ? 0.5f * hz : hz;
      const float hi = 2.0f * hz;
      // Character 0 -> allpass 5 octaves above the band (nearly no phase
      // change in it), 1 -> 1.46x the crossover, which turns the treble
      // band about 130 degrees at the crossover: the same phase gap the
      // vintage RC filters have at 300 Hz. Past 90 degrees the two bands
      // partly cancel, most when their gains are equal, so a notch comes
      // and goes twice per cycle. (At exactly 90 degrees nothing would
      // move; at 180 the notch gets deep and narrow.)
      const float split_top = mode_ == Toggle::Middle ? hi : hz;
      const float ap_hz = split_top * std::exp2(0.55f + 4.45f * (1.0f - c));
      // Broad scoop centred between the bands (in 3-band mode, on the
      // lower split, where the vintage gap sits), up to -5.5 dB.
      const float scoop_hz = mode_ == Toggle::Middle ? lo : hz;
      for (auto& ch : ch_) {
        ch.split_a.Set(lo, sr_);
        ch.split_b.Set(hi, sr_);
        SetAllpass(ch.low_ap, hi, kButterworthQ, sr_);
        SetAllpass(ch.char_ap, std::fmin(ap_hz, 0.45f * sr_), 0.6f, sr_);
        SetPeak(ch.scoop, scoop_hz, -5.5f * c, 0.5f, sr_);
      }
      set_hz_ = hz;
      set_char_ = c;
      set_mode_ = mode_;
    } else if (mode_ != set_mode_) {
      set_hz_ = -1.0f;  // band layout changed: recompute next block
      UpdateFilters();
    }
  }

  float sr_ = 48000.0f;
  Smoothed rate_hz_, depth_, xover_hz_, level_, shape_, character_;
  TapTempo tap_;
  Channel ch_[2];
  float set_hz_ = -1.0f, set_char_ = -1.0f;
  Toggle set_mode_ = Toggle::Up;
  float char_now_ = 0.5f;  // Character, smoothed, this sample
  float phase_ = 0.0f;
  float stereo_offset_ = 0.0f;
  Toggle mode_ = Toggle::Up;
};

}  // namespace fx::harmtrem_modern

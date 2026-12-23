// Glitch: a short sampler and micro-looper.
//
// Toggle 1 picks the family, Toggles 2 and 3 pick one of nine modes in it:
//
//                Toggle 2     Toggle 3: up       middle      down
//   up/middle    up           Mosaic             Seq         Glide
//   Microcosm    middle       Haze               Tunnel      Strum
//                down         Blocks             Interrupt   Arp
//   -------------------------------------------------------------------
//   down         up           pick stutter       CD skip     ratchet
//   other        middle       smear              slip        reverse
//                down         shuffle            scatter     three heads
//
// How it works: the guitar is always being recorded onto a 5-second circular
// "tape" (engine.h). A micro-looper is nothing more than replaying small
// pieces of that tape at the right moments; microcosm.h and other.h
// are the rules for which piece, when, how fast and in which
// direction.
//
//   in -+--------------------------------(dry, 48 kHz)------- x duck -+-> out
//       |                                                             |
//       +-> half-band -> TAPE -> grains -> low-pass -> space -> half-band
//            to 24 kHz   ^                                |   to 48 kHz
//                        +--------- feedback -------------+  (a few modes)
//
// The wet path runs at 24 kHz: half the memory for the tape, half the CPU,
// and playback at 1x speed reads the tape samples exactly, untouched.
//
// Footswitch 1: tap = tempo; hold = freeze the tape, so everything keeps
// feeding on that moment until you let go.
#pragma once
#include <algorithm>
#include <cmath>

#include "effects/glitch/engine.h"
#include "effects/glitch/microcosm.h"
#include "effects/glitch/other.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::glitch {

// Enveloped grains are quieter than the guitar they came from: +3 dB.
constexpr float kWetGain = 1.4f;
constexpr float kMinBeat = 0.06f, kMaxBeat = 1.2f;  // seconds

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "glitch",
        "Glitch sampler: Microcosm-style and other micro-looping modes on a "
        "5 s tape.",
        {"Mix (dry to wet)", "Repeats: how long events live, or how often",
         "Time: one beat, 60 ms to 1.2 s; after tapping: x1/4 x1/2 x1 x2 x4 x8", "Activity: density / variation",
         "Variation A B C D, and shape within each",
         "Left of noon = darker, right = reverb"},
        {"Family: up/mid=Microcosm down=other",
         "Bank: up/mid/down = micro loop, granules, glitch | stutter, stretch, slice",
         "Mode: up/mid/down, see README"},
        "Tap tempo, hold = freeze",
        9.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    c_.fs = 0.5f * sr_;
    c_.tape.Clear();
    c_.grains.Init(c_.fs);
    c_.onset.Init(c_.fs);
    c_.rng = Rng{};
    c_.duck = c_.feedback = 0.0f;
    c_.frozen = false;
    micro_.Reset(c_);
    other_.Reset(c_);
    space_.Init(c_.fs);
    down_.Init();
    up_l_.Init();
    up_r_.Init();
    tap_.Init(sr_);
    dry_.Init(sr_, 20.0f, 1.0f);
    wet_.Init(sr_, 20.0f, 1.0f);
    duck_.Init(c_.fs, 2.0f, 0.0f);
    lp_hz_.Init(c_.fs, 30.0f, 13.77f);
    space_amt_.Init(c_.fs, 30.0f, 0.0f);
    feedback_.Init(c_.fs, 20.0f, 0.0f);
    lp1l_ = lp1r_ = lp2l_ = lp2r_ = 0.0f;
    half_ = false;
    family_ = -1;
    mode_ = 0;
    variation_ = 2;
    held_ = 0;
    zone_ = 2;
    knob_at_tap_ = 0.5f;
    divide_ = tapped_ = false;
    beat_clock_ = 0.0f;
    fb_ = level_ = 0.0f;
    gain_ = 1.0f;
    for (auto& f : fb_lp_) {
      f.Reset();
      f.SetCutoff(3500.0f, c_.fs);
    }
  }

  void SetControls(const Controls& c) override {
    const int family = c.toggle[0] == Toggle::Down ? kOther : kMicrocosm;
    const int mode = 3 * int(c.toggle[1]) + int(c.toggle[2]);
    if (family != family_ || mode != mode_) {
      // A new mode starts clean: ring out what is sounding (10 ms fades) and
      // forget the old schedule. The tape keeps its contents.
      c_.grains.KillAll();
      c_.duck = c_.feedback = 0.0f;
      micro_.Reset(c_);
      other_.Reset(c_);
      family_ = family;
    }
    mode_ = mode;

    // Knob 1. Noon = wet at full with the dry a little below it (on the
    // recordings of the real pedal the effect stands well in front).
    const float m = c.knob[0];
    mix_ = m;
    dry_.SetTarget(std::min(1.0f, 1.5f * (1.0f - m)));
    wet_.SetTarget(kWetGain * std::min(1.0f, 2.0f * m));

    // Knob 6: the middle does nothing; left closes a low-pass (14 kHz to
    // 300 Hz), right brings in the reverb.
    const float t = c.knob[5];
    lp_hz_.SetTarget(FastLog2(t < 0.46f ? MapExp(t / 0.46f, 300.0f, 11000.0f) : 14000.0f));
    space_amt_.SetTarget(t > 0.54f ? (t - 0.54f) / 0.46f : 0.0f);

    // Time. Until a tempo is tapped, Knob 3 is the beat itself. After that
    // the taps are the beat and Knob 3 divides it, as the Microcosm's Time
    // knob does: 1/4, 1/2, 1, 2, 4 or 8 times the tapped speed. Tapping
    // alone changes nothing about the division until the knob is moved.
    tap_.Tap(c.fs1_pressed, 0.0f);  // a constant: the knob never cancels taps
    float beat = MapExp(c.knob[2], kMinBeat, kMaxBeat);
    if (!tap_.Active()) {
      knob_at_tap_ = c.knob[2];
      divide_ = false;
    } else {
      divide_ = divide_ || std::fabs(c.knob[2] - knob_at_tap_) > 0.05f;
      beat = 1.0f / tap_.RateHz();
      if (divide_) {
        const float z = c.knob[2] * 6.0f;
        if (z < float(zone_) - 0.1f || z > float(zone_) + 1.1f) zone_ = Clamp(int(z), 0, 5);
        static constexpr float kTimes[6] = {4, 2, 1, .5f, .25f, .125f};
        beat *= kTimes[zone_];
      }
      // Out of range: halve or double, so it stays in time. Mosaic copes
      // with longer loops than the modes that need several beats of tape.
      const bool mosaic = family == kMicrocosm && mode == 0;
      while (beat > (mosaic ? 2.05f : kMaxBeat)) beat *= 0.5f;
      while (beat < kMinBeat) beat *= 2.0f;
    }
    if (c.fs1_pressed) {
      beat_clock_ = 0.0f;
      tapped_ = true;
    }
    c_.p.time = beat * c_.fs;
    c_.p.repeats = Clamp(c.knob[1], 0.0f, 1.0f);
    c_.p.activity = Clamp(c.knob[3], 0.0f, 1.0f);
    c_.p.pitch = Clamp(c.knob[4], 0.0f, 0.999f);
    SetVariation(c_.p.pitch);
    fs1_held_ = c.fs1_held;
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    tap_.Tick(n);
    held_ = fs1_held_ ? held_ + int(n) : 0;
    // A tap is shorter than this, so tapping the tempo doesn't freeze.
    c_.frozen = held_ > int(0.3f * sr_);

    for (size_t i = 0; i < n; ++i) {
      const float l = in_l[i], r = in_r[i];
      down_.Push(0.5f * (l + r));
      half_ = !half_;
      if (!half_) {
        float wl, wr;
        Tick24k(down_.Down(), wl, wr);
        up_l_.Push(wl);
        up_r_.Push(wr);
      }
      const float wet = wet_.Next();
      const float yl = half_ ? up_l_.UpSecond() : up_l_.UpFirst();
      const float yr = half_ ? up_r_.UpSecond() : up_r_.UpFirst();
      const float dry = dry_.Next() * (1.0f - duck_.Value());
      out_l[i] = SoftLimit(dry * l + wet * yl, 0.85f);
      out_r[i] = SoftLimit(dry * r + wet * yr, 0.85f);
    }
  }

  // LED 1: flashes the beat, solid while frozen.
  float Led1(bool) const override {
    return c_.frozen || beat_clock_ < 0.15f * c_.p.time ? 1.0f : 0.0f;
  }

 private:
  enum Family { kMicrocosm, kOther };

  // Knob 5 holds four variations side by side, and moving inside one of
  // them changes the shape. The borders are placed so that noon is not one
  // of them, and have a little hysteresis so a knob resting on a border
  // doesn't flicker between two sounds.
  void SetVariation(float k) {
    static constexpr float kEdge[5] = {0.0f, 0.22f, 0.42f, 0.68f, 1.0f};
    while (variation_ > 0 && k < kEdge[variation_] - 0.01f) --variation_;
    while (variation_ < 3 && k > kEdge[variation_ + 1] + 0.01f) ++variation_;
    c_.p.variation = variation_;
    c_.p.shape = Clamp((k - kEdge[variation_]) / (kEdge[variation_ + 1] - kEdge[variation_]),
                       0.0f, 1.0f);
  }

  // Several grains can peak together. Turning the wet signal down for a
  // moment keeps it clean; letting it run into the output limiter bends the
  // waveform, which crackles on every loud pick. A peak meter (150 ms
  // release) sets the gain through a soft knee at 0.6, and the gain itself
  // is smoothed over 2 ms: a gain that turns a corner is a tick too.
  void Level(float& l, float& r) {
    const float peak = std::max(std::fabs(l), std::fabs(r));
    level_ = FlushDenormal(std::max(peak, level_ * 0.99972f));
    const float x = level_ * (1.0f / 0.6f), x2 = x * x;
    gain_ += 0.02f * (FastRsqrt(1.0f + x2 * x2) - gain_);
    l *= gain_;
    r *= gain_;
  }

  void Tick24k(float in, float& l, float& r) {
    l = r = 0.0f;
    const bool hit = c_.onset.Tick(in);
    c_.hit = hit && !c_.frozen;
    c_.tapped = tapped_;
    tapped_ = false;
    // Modes that repeat like a delay record part of their own output.
    const float fb = feedback_.Next();
    // It goes back through a 3.5 kHz low-pass: a mode that plays an octave
    // up would otherwise climb an octave on every lap until it folds over
    // at the top of the band, which sounds like static.
    c_.tape.Write(fb > 1e-5f ? SoftLimit(in + fb * fb_, 0.8f) : in, c_.frozen);
    if (family_ == kMicrocosm) micro_.Tick(Microcosm::Mode(mode_), c_);
    else other_.Tick(Other::Mode(mode_), c_);
    c_.grains.Tick(c_.tape, l, r);
    feedback_.SetTarget(c_.feedback);
    Level(l, r);
    for (auto& f : fb_lp_) f.z = FlushDenormal(f.z);
    fb_ = fb_lp_[1].Process(fb_lp_[0].Process(0.5f * (l + r)));
    if (++beat_clock_ >= c_.p.time) beat_clock_ = 0.0f;
    // The dry signal is only replaced as far as the mix allows.
    duck_.SetTarget(c_.duck * std::min(1.0f, 2.0f * mix_));
    duck_.Next();

    // Low-pass, 12 dB/octave: two one-poles. g is the usual one-pole
    // coefficient, approximated so it costs no std::exp per sample.
    const float w = kTwoPi * FastExp2(lp_hz_.Next()) / c_.fs;
    const float g = std::min(1.0f, w / (1.0f + 0.5f * w) * 1.12f);
    if (lp_hz_.Value() < 13.75f) {
      lp1l_ = FlushDenormal(lp1l_ + g * (l - lp1l_));
      lp1r_ = FlushDenormal(lp1r_ + g * (r - lp1r_));
      lp2l_ = FlushDenormal(lp2l_ + g * (lp1l_ - lp2l_));
      lp2r_ = FlushDenormal(lp2r_ + g * (lp1r_ - lp2r_));
      const float open = Clamp((lp_hz_.Value() - 13.4f) / 0.35f, 0.0f, 1.0f);
      l = lp2l_ + open * (l - lp2l_);
      r = lp2r_ + open * (r - lp2r_);
    }

    const float space = space_amt_.Next();
    float sl, sr;
    space_.Tick(space > 1e-4f ? 0.35f * space * (l + r) : 0.0f, sl, sr);
    l += sl;
    r += sr;
  }

  float sr_ = 48000.0f;
  Context c_;
  Microcosm micro_;
  Other other_;
  Space space_;
  HalfBand down_, up_l_, up_r_;
  TapTempo tap_;
  Smoothed dry_, wet_, duck_, lp_hz_, space_amt_, feedback_;
  float lp1l_ = 0, lp1r_ = 0, lp2l_ = 0, lp2r_ = 0, mix_ = 0.5f, beat_clock_ = 0, fb_ = 0, level_ = 0, gain_ = 1;
  OnePoleLowpass fb_lp_[2];
  int family_ = -1, mode_ = 0, variation_ = 2, held_ = 0;
  int zone_ = 2;
  float knob_at_tap_ = 0.5f;
  bool half_ = false, fs1_held_ = false, divide_ = false, tapped_ = false;
};

}  // namespace fx::glitch

// Glitch: a short sampler and looper with three personalities.
//
// Toggle 1 picks the family, Toggles 2 and 3 pick one of nine modes in it:
//
//            Toggle 2     Toggle 3: up       middle      down
//   up       up           Mosaic             Seq         Glide
//   Micro-   middle       Haze               Tunnel      Strum
//   cosm     down         Blocks             Interrupt   Arp
//   -------------------------------------------------------------------
//   middle   Modifier 1:  up stepped speed | mid smooth speed | down scrambler
//   Blooper  Modifier 2 (Toggle 3): up stutter | mid dropper | down trimmer
//   -------------------------------------------------------------------
//   down     up           pick stutter       CD skip     ratchet
//   other    middle       smear              slip        reverse
//            down         shuffle            scatter     three heads
//
// How it works: the guitar is always being recorded onto a 5-second circular
// "tape" (engine.h). A micro-looper is nothing more than replaying small
// pieces of that tape at the right moments; microcosm.h, blooper.h and
// other.h are the rules for which piece, when, how fast and in which
// direction.
//
//   in -+--------------------------------(dry, 48 kHz)------- x duck -+-> out
//       |                                                             |
//       +-> half-band -> TAPE -> grains -> low-pass -> space -> half-band
//            to 24 kHz   ^  (or loop head)                |   to 48 kHz
//                        +--------- feedback -------------+  (a few modes)
//
// The wet path runs at 24 kHz: half the memory for the tape, half the CPU,
// and playback at 1x speed reads the tape samples exactly, untouched.
//
// The pedal gives an effect one footswitch, so its meaning follows Toggle 1:
//   Microcosm, other:  tap = tempo; hold = freeze the tape, so everything
//                      keeps feeding on that moment until you let go
//   Blooper:           press = record / play / overdub; hold 0.7 s = erase
#pragma once
#include <algorithm>
#include <cmath>

#include "effects/glitch/blooper.h"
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
        "Glitch sampler and short looper: Microcosm-style, Blooper-style and "
        "other micro-sampling modes on a 5 s tape.",
        {"Mix (dry to wet) | Blooper: loop volume",
         "Repeats: how long events live | Blooper: how long layers last",
         "Time: one beat, 60 ms to 1.2 s | Blooper: stability (tape wear)",
         "Activity: density / variation | Blooper: modifier 1, noon = off",
         "Variation A B C D, and shape within each | Blooper: modifier 2, noon = off",
         "Left of noon = darker, right = reverb"},
        {"Family: up=Microcosm mid=Blooper down=other",
         "Bank: up/mid/down = micro loop, granules, glitch | stepped, smooth, "
         "scrambler | stutter, stretch, slice",
         "Mode: up/mid/down, see README"},
        "Tap tempo, hold = freeze | Blooper: record/play/overdub, hold = erase",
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
    loop_.Init(c_.fs);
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
    stability_.Init(c_.fs, 40.0f, 0.0f);
    lp1l_ = lp1r_ = lp2l_ = lp2r_ = 0.0f;
    half_ = false;
    family_ = -1;
    mode_ = 0;
    variation_ = 2;
    held_ = 0;
    beat_clock_ = 0.0f;
    fb_l_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    const int family = int(c.toggle[0]);
    const int mode = 3 * int(c.toggle[1]) + int(c.toggle[2]);
    if (family != family_ || (family != kBlooper && mode != mode_)) {
      // A new mode starts clean: ring out what is sounding (3 ms fades) and
      // forget the old schedule. The tape keeps its contents, except that
      // coming from or going to the looper erases the loop.
      c_.grains.KillAll();
      c_.duck = c_.feedback = 0.0f;
      micro_.Reset(c_);
      other_.Reset(c_);
      if (family != family_) loop_.Reset();
      family_ = family;
    }
    mode_ = mode;
    const bool looper = family_ == kBlooper;

    // Knob 1. Samplers: noon = dry and wet both at full, either side fades
    // one out. Looper: dry always passes; loop volume 0 to 2x, noon = 1x.
    const float m = c.knob[0];
    mix_ = m;
    dry_.SetTarget(looper ? 1.0f : std::min(1.0f, 2.0f * (1.0f - m)));
    wet_.SetTarget(looper ? (m < 0.5f ? 4.0f * m * m : 2.0f * m)
                          : kWetGain * std::min(1.0f, 2.0f * m));

    // Knob 6: the middle does nothing; left closes a low-pass (14 kHz to
    // 300 Hz), right brings in the reverb.
    const float t = c.knob[5];
    lp_hz_.SetTarget(FastLog2(t < 0.46f ? MapExp(t / 0.46f, 300.0f, 11000.0f) : 14000.0f));
    space_amt_.SetTarget(t > 0.54f ? (t - 0.54f) / 0.46f : 0.0f);

    if (looper) {
      if (c.fs1_pressed) {
        loop_.Press(c_.tape, c_.rng);
        held_ = 0;
      }
      Blooper::Settings& s = loop_set_;
      // The top of the Repeats knob is exactly 1: an endless looper.
      s.repeats = c.knob[1] > 0.95f ? 1.0f : std::sqrt(c.knob[1] / 0.95f);
      stability_.SetTarget(c.knob[2] < 0.02f ? 0.0f : c.knob[2]);
      s.a = Bipolar(c.knob[3]);
      s.b = Bipolar(c.knob[4]);
      s.mod_a = Blooper::ModA(int(c.toggle[1]));
      s.mod_b = Blooper::ModB(int(c.toggle[2]));
    } else {
      tap_.Tap(c.fs1_pressed, c.knob[2]);
      const float beat = tap_.Active() ? Clamp(1.0f / tap_.RateHz(), kMinBeat, kMaxBeat)
                                       : MapExp(c.knob[2], kMinBeat, kMaxBeat);
      if (c.fs1_pressed) beat_clock_ = 0.0f;
      c_.p.time = beat * c_.fs;
      c_.p.repeats = Clamp(c.knob[1], 0.0f, 1.0f);
      c_.p.activity = Clamp(c.knob[3], 0.0f, 1.0f);
      c_.p.pitch = Clamp(c.knob[4], 0.0f, 0.999f);
      SetVariation(c_.p.pitch);
    }
    fs1_held_ = c.fs1_held;
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    tap_.Tick(n);
    held_ = fs1_held_ ? held_ + int(n) : 0;
    if (family_ == kBlooper) {
      if (held_ > int(0.7f * sr_)) loop_.Erase();
      c_.frozen = false;
    } else {
      // A tap is shorter than this, so tapping the tempo doesn't freeze.
      c_.frozen = held_ > int(0.3f * sr_);
    }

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
      out_l[i] = SoftLimit(dry * l + wet * yl);
      out_r[i] = SoftLimit(dry * r + wet * yr);
    }
  }

  // What LED 1 should show, 0..1. Looper: solid = recording, fast blink =
  // overdubbing, a flash at the top of the loop = playing, off = no loop.
  // Samplers: flashes the beat, solid while frozen.
  float Led1(bool) const override {
    if (family_ == kBlooper) {
      switch (loop_.state()) {
        case Blooper::State::kEmpty: return 0.0f;
        case Blooper::State::kRecording: return 1.0f;
        case Blooper::State::kPlaying: return loop_.Phase() > 0.9f ? 1.0f : 0.0f;
        case Blooper::State::kOverdub: return std::fmod(loop_.Phase() * 16.0f, 1.0f) > 0.5f;
      }
    }
    return c_.frozen || beat_clock_ < 0.15f * c_.p.time ? 1.0f : 0.0f;
  }

  const Blooper& Looper() const { return loop_; }  // for tests

 private:
  enum Family { kMicrocosm = 0, kBlooper = 1, kOther = 2 };

  // Knob to -1..+1 with a dead zone around noon (ADC noise must not
  // engage a modifier).
  static float Bipolar(float k) {
    const float x = 2.0f * k - 1.0f, a = std::fabs(x);
    if (a < 0.1f) return 0.0f;
    return std::copysign(std::min(1.0f, (a - 0.1f) / 0.88f), x);
  }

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

  void Tick24k(float in, float& l, float& r) {
    l = r = 0.0f;
    if (family_ == kBlooper) {
      loop_set_.stability = stability_.Next();
      l = r = loop_.Tick(in, c_.tape, c_.rng, loop_set_);
    } else {
      const bool hit = c_.onset.Tick(in);
      c_.hit = hit && !c_.frozen;
      // Modes that repeat like a delay record part of their own output.
      const float fb = feedback_.Next();
      c_.tape.Write(fb > 1e-5f ? SoftLimit(in + fb * fb_l_, 0.6f) : in, c_.frozen);
      if (family_ == kMicrocosm) micro_.Tick(Microcosm::Mode(mode_), c_);
      else other_.Tick(Other::Mode(mode_), c_);
      c_.grains.Tick(c_.tape, l, r);
      feedback_.SetTarget(c_.feedback);
      fb_l_ = 0.5f * (l + r);
      if (++beat_clock_ >= c_.p.time) beat_clock_ = 0.0f;
    }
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
  Blooper loop_;
  Blooper::Settings loop_set_;
  Space space_;
  HalfBand down_, up_l_, up_r_;
  TapTempo tap_;
  Smoothed dry_, wet_, duck_, lp_hz_, space_amt_, feedback_, stability_;
  float lp1l_ = 0, lp1r_ = 0, lp2l_ = 0, lp2r_ = 0, mix_ = 0.5f, beat_clock_ = 0, fb_l_ = 0;
  int family_ = -1, mode_ = 0, variation_ = 2, held_ = 0;
  bool half_ = false, fs1_held_ = false;
};

}  // namespace fx::glitch

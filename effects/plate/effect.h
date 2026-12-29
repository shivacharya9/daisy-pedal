// Plate reverb, modelled on the EMT 140 (1957): a 2 x 1 m sheet of 0.5 mm
// steel hung in a frame, shaken by a driver and heard by two pickups.
//
// WHY A PLATE DOESN'T SOUND LIKE A ROOM
// 1. It is flat, so sound has nowhere far to go: echoes pile up at once and
//    there is no "first reflection" that tells you the size of a space.
// 2. Bending waves in steel are DISPERSIVE: a wave's speed grows with the
//    square root of its frequency (43 m/s at 100 Hz, 430 m/s at 10 kHz).
//    So a click arrives as a tiny downward chirp, highs first. That keeps
//    picks crisp while the lows bloom in a few ms later.
// 3. Its resonances are spread evenly: about 1.3 per Hz, from bottom to top
//    (from the plate equation; see tools/reverb_analyze/plate_reference.py).
//
// HOW EACH ONE IS MADE HERE
// 1. A 512-path diffuser with no feedback, heard directly from the first
//    millisecond, then a 16-line feedback delay network (core/fx/
//    reverb_tank.h explains both).
// 2. A chain of first-order allpass filters. An allpass changes no levels,
//    only delays, and a different amount at each frequency. 22 of them,
//    fitted by least squares, match the plate's travel time over 0.35 m
//    (less a constant 0.5 ms) within 3% from 60 Hz to 10 kHz. The left pickup hears one such chain,
//    the right one two (0.35 and 0.7 m from the driver): the highs reach
//    both almost together and the lows up to 8 ms apart, which is where a
//    plate's width comes from.
// 3. The delay lines add up to 1.3 seconds: 1.3 resonances per Hz.
//
// A plate can also be calculated exactly, mode by mode. That takes 13000
// resonators, over a billion multiply-adds per second: several times what
// the pedal can do. So that version is only used on the desktop, as the
// yardstick this one was tuned against.
//
// The damping follows measurements of a Strymon BigSky's plate (see
// README.md): at a long setting its highs at 4 and 8 kHz die 3 and 7 times
// sooner than the mids.
//
//   in -+-------------------------------------------- x dry --------> + -> limit -> out
//       +-> 24 kHz -> pre-delay -> low cut -+-> chirp -> A -+          ^
//                                           +-> chirp x2 -> B -> tank -+ x wet, 48 kHz
#pragma once
#include <algorithm>
#include <cmath>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/half_band.h"
#include "fx/reverb_tank.h"
#include "fx/smooth.h"

namespace fx::plate {

// Travel time of a bending wave over 0.35 m of plate, as allpass filters.
class PlateTravel {
 public:
  void Reset() {
    for (float& v : z_) v = 0.0f;
  }
  float Process(float x) {
    for (int i = 0; i < kStages; ++i) {
      // (a + z^-1) / (1 + a z^-1). At 0 Hz it delays by (1-a)/(1+a) samples:
      // 99 for a = -0.98, 2 for a = -0.35; far above its corner, less than 1.
      const float y = kA[i] * x + z_[i];
      z_[i] = FlushDenormal(x - kA[i] * y);
      x = y;
    }
    return x;
  }

 private:
  static constexpr int kStages = 22;
  static constexpr float kA[kStages] = {-.98f, -.98f, -.93f, -.88f, -.8f,  -.8f,  -.8f,  -.8f,
                                        -.35f, -.35f, -.35f, -.35f, -.35f, -.35f, -.35f, -.35f,
                                        -.35f, -.35f, -.35f, -.35f, -.35f, -.35f};
  float z_[kStages] = {};
};

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "plate",
        "Plate reverb after the EMT 140: dense at once, chirped like steel, 0.4 s to 30 s.",
        {"Mix (dry to wet, both full at noon)", "Decay 0.4 to 30 s (3.5 s at noon)", "Pre-delay 0 to 250 ms",
         "Tone: how long the highs ring", "Low end: how much and how long the lows ring", "Modulation (none to chorused)"},
        {"Plate: up=studio (2 x 1 m) mid=bright stainless down=small",
         "Chirp: up=real plate mid=none down=exaggerated", nullptr},
        "Hold: the tail rings on until you let go",
        6.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = 0.5f * sr_;
    down_.Reset();
    up_l_.Reset();
    up_r_.Reset();
    dry_.Init(sr_, 20.0f, 1.0f);
    wet_.Init(sr_, 20.0f, 1.0f);
    // These move once per 1 ms block.
    const float blocks = sr_ / 48.0f;
    t60_.Init(blocks, 40.0f, 1.8f);
    high_.Init(blocks, 40.0f, -2.0f);
    low_.Init(blocks, 40.0f, 0.0f);
    mod_.Init(fs_, 60.0f, 0.0f);
    cut_.Init(fs_, 30.0f, 0.0f);
    send_.Init(fs_, 15.0f, 1.0f);
    fade_.Init(fs_, 4.0f, 1.0f);
    pre_fade_ = 1.0f;
    pre_ = pre_old_ = pre_want_ = 1;
    type_ = chirp_ = -1;
    hold_ = first_ = true;
    half_ = false;
    hp_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    const float m = Clamp(c.knob[0], 0.0f, 1.0f);
    dry_.SetTarget(std::min(1.0f, 2.0f * (1.0f - m)));
    wet_.SetTarget(std::min(1.0f, 2.0f * m));
    // Decay in log2 seconds, so that gliding between settings is even.
    t60_.SetTarget(FastLog2(MapExp(c.knob[1], 0.4f, 30.0f)));
    pre_want_ = 1 + int(Clamp(c.knob[2], 0.0f, 1.0f) * Clamp(c.knob[2], 0.0f, 1.0f) * 0.25f * fs_);
    want_type_ = int(c.toggle[0]);
    want_chirp_ = int(c.toggle[1]);
    // Ratio of the 6 kHz decay time to the middle's. Noon on the studio
    // plate is the BigSky's 0.2.
    const float bright = want_type_ == 1 ? 1.0f : 0.0f;
    high_.SetTarget(FastLog2(std::min(0.9f, MapExp(c.knob[3], 0.05f, 0.8f) * (1.0f + 0.9f * bright))));
    // Lows: ring 0.35x to 1.5x as long as the middle, and below noon a
    // low cut on the way in as well, like the EMT's own input filter.
    low_.SetTarget(c.knob[4] < 0.5f ? MapLin(2.0f * c.knob[4], -1.5f, 0.0f) : MapLin(2.0f * c.knob[4] - 1.0f, 0.0f, 0.585f));
    cut_.SetTarget(kTwoPi * MapExp(1.0f - 2.0f * std::min(c.knob[4], 0.5f), 40.0f, 400.0f) / fs_);
    mod_.SetTarget(ReverbTank::kMaxMod * c.knob[5] * c.knob[5]);
    send_.SetTarget(c.fs1_held ? 0.0f : 1.0f);

    if (first_) {
      first_ = false;
      for (Smoothed* s : {&dry_, &wet_, &t60_, &high_, &low_, &mod_, &cut_}) s->Snap(s->Target());
      pre_ = pre_old_ = pre_want_;
      Rebuild();
    }
    // Recompute the damping only while something is moving.
    const float t = t60_.Next(), h = high_.Next(), l = low_.Next();
    if (t != last_t_ || h != last_h_ || l != last_l_ || c.fs1_held != hold_) {
      last_t_ = t, last_h_ = h, last_l_ = l, hold_ = c.fs1_held;
      UpdateDecay();
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float l = in_l[i], r = in_r[i];
      down_.Push(0.5f * (l + r));
      half_ = !half_;
      if (!half_) {
        float wl, wr;
        Tick(down_.Down(), wl, wr);
        up_l_.Push(wl);
        up_r_.Push(wr);
      }
      const float dry = dry_.Next(), wet = wet_.Next();
      out_l[i] = SoftLimit(dry * l + wet * (half_ ? up_l_.UpSecond() : up_l_.UpFirst()));
      out_r[i] = SoftLimit(dry * r + wet * (half_ ? up_r_.UpSecond() : up_r_.UpFirst()));
    }
  }

  const ReverbTank& Tank() const { return tank_; }

 private:
  static constexpr int kPreLen = 6100;  // 250 ms at 24 kHz, plus a little

  static TankDesign Design(int type) {
    // Studio and bright: 1.3 s of lines, the 2 x 1 m plate's 1.3 resonances
    // per Hz. Small: a 0.7 x 0.45 m "home" plate would have 0.2 per Hz; 0.4
    // keeps its boxy ring without the worst of the clang.
    if (type == 2) return {11.0f, 46.0f, 12.0f, 1.0f, 0.7f};
    return {32.0f, 156.0f, 60.0f, 0.5f, 0.5f};
  }

  void Rebuild() {
    type_ = want_type_;
    chirp_ = want_chirp_;
    std::fill(g_reverb_memory, g_reverb_memory + kPreLen, 0.0f);
    pre_w_ = 0;
    tank_.Init(fs_, Design(type_), kPreLen);
    for (auto& t : travel_) t.Reset();
    UpdateDecay();
  }

  void UpdateDecay() {
    const float t60 = FastExp2(t60_.Value());
    tank_.SetDecay(t60, FastExp2(low_.Value()), FastExp2(high_.Value()), hold_);
    // A longer decay stacks up more sound: its energy grows with T60. Turn
    // the input down by the square root of that, so Decay changes the
    // length and not the loudness.
    // (The small plate packs the same sound into a shorter loop: louder.)
    gain_ = (type_ == 2 ? 0.65f : 1.0f) * kWetGain * FastRsqrt(t60 + 0.3f);
  }

  void Tick(float x, float& l, float& r) {
    // Toggle moved: fade the tail out, rebuild, fade back in.
    const bool change = want_type_ != type_ || want_chirp_ != chirp_;
    fade_.SetTarget(change ? 0.0f : 1.0f);
    const float fade = fade_.Next();
    if (change && fade < 0.003f) Rebuild();

    // Pre-delay. Moving a delay's read point bends the pitch, so a new
    // setting is crossfaded in over 20 ms instead.
    g_reverb_memory[pre_w_] = send_.Next() * x;
    if (pre_fade_ >= 1.0f && std::abs(pre_want_ - pre_) > 24) {
      pre_old_ = pre_;
      pre_ = pre_want_;
      pre_fade_ = 0.0f;
    }
    float v = PreRead(pre_);
    if (pre_fade_ < 1.0f) {
      pre_fade_ += 1.0f / (0.02f * fs_);
      const float f = std::min(1.0f, pre_fade_);
      v = PreRead(pre_old_) + f * (v - PreRead(pre_old_));
    }
    if (++pre_w_ == kPreLen) pre_w_ = 0;

    hp_ = FlushDenormal(hp_ + cut_.Next() * (v - hp_));
    v = gain_ * (v - hp_);

    // The two pickups' distances: 0.35 / 0.7 m, none, or 1.05 / 1.4 m.
    float a = v, b = v;
    if (chirp_ == 0) {
      a = travel_[0].Process(v);
      b = travel_[1].Process(a);
    } else if (chirp_ == 2) {
      a = travel_[2].Process(travel_[1].Process(travel_[0].Process(v)));
      b = travel_[3].Process(a);
    }
    tank_.Process(a, b, mod_.Next(), l, r);
    l *= fade;
    r *= fade;
  }
  float PreRead(int d) const {
    const int r = pre_w_ - d;
    return g_reverb_memory[r < 0 ? r + kPreLen : r];
  }

  static constexpr float kWetGain = 1.3f;

  float sr_ = 48000.0f, fs_ = 24000.0f;
  HalfBand down_, up_l_, up_r_;
  PlateTravel travel_[4];
  ReverbTank tank_;
  Smoothed dry_, wet_, t60_, high_, low_, mod_, cut_, send_, fade_;
  float last_t_ = 0, last_h_ = 0, last_l_ = 0, gain_ = 1.0f, hp_ = 0.0f, pre_fade_ = 1.0f;
  int pre_w_ = 0, pre_ = 1, pre_old_ = 1, pre_want_ = 1;
  int type_ = -1, chirp_ = -1, want_type_ = 0, want_chirp_ = 0;
  bool hold_ = false, half_ = false, first_ = true;
};

}  // namespace fx::plate

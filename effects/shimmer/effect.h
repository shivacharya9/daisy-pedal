// Shimmer reverb: a long hall whose tail blossoms into higher octaves.
//
// The trick comes from Brian Eno and Daniel Lanois in the early 1980s: put
// a pitch shifter and a reverb in one feedback loop. The tail comes back an
// octave higher, rings, comes back another octave higher, and a plain chord
// grows a string section. The Strymon BigSky's shimmer offers two ways to
// wire it, which Toggle 2 copies:
//   - input: the guitar is shifted once and both go into the reverb. The
//     octave arrives with the note, like an organ stop.
//   - regenerate: the reverb's own output is shifted and fed back in. The
//     octaves swell up slowly and keep climbing.
//
// WHY IT CAN'T RUN AWAY
// Feeding a reverb back into itself normally howls. Here every lap also
// moves the sound up at least an octave, and the shifter hears nothing
// above its range. So a note climbs a few octaves and then leaves through
// the top: no frequency ever feeds itself. A soft limiter in the loop
// covers the rest.
//
// THE SHIFTER (Toggle 3)
//   - clean: our octave pedal's filter bank (core/fx/octave_voices.h), which
//     moves each partial separately and keeps chords clear;
//   - vintage: overlapping grains, as the old harmonizers did
//     (core/fx/grain_shift.h): hazier, and brighter, because it also shifts
//     what lies above the filter bank's 1.7 kHz;
//   - middle: both, each a little lower.
//
// The reverb is the plate's (core/fx/reverb_tank.h) with a hall's tuning:
// longer lines (1.8 s in all), a slower start and more movement. Movement
// matters more here: it smears each lap differently, so the octaves turn
// into an ensemble instead of a chord organ.
//
//   in -+----------------------------------------------------- x dry -> + -> out
//       +--------------------------> + -> 24 kHz -> TANK --+-- x wet ---+
//       |                            ^                     |
//       +- input -> + -> SHIFTER -> x shimmer              |
//                   ^                                      |
//                   +--------------- regenerate -----------+
#pragma once
#include <algorithm>
#include <cmath>

#include "fx/biquad.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/grain_shift.h"
#include "fx/half_band.h"
#include "fx/octave_voices.h"
#include "fx/reverb_tank.h"
#include "fx/smooth.h"

namespace fx::shimmer {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "shimmer",
        "Shimmer reverb: a long hall with octaves from the octave pedal's filter bank.",
        {"Mix (dry to wet, both full at noon)", "Decay 0.8 to 40 s (5.7 s at noon)", "Shimmer amount",
         "Tone: how long the highs ring", "Low end: how much and how long the lows ring", "Modulation (none to lush)"},
        {"Voices: up=octave mid=octave + fifth above it down=octave + two octaves",
         "Mode: up=input mid=input + regenerate down=regenerate",
         "Shifter: up=clean (octave pedal) mid=both down=vintage grains"},
        "Hold: the tail rings on until you let go",
        14.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = 0.5f * sr_;
    down_.Reset();
    up_l_.Reset();
    up_r_.Reset();
    bank_.Init(sr_);
    std::fill(g_reverb_memory, g_reverb_memory + GrainShift::kRing, 0.0f);
    grain_w_ = 0;
    grain_[0].Init(g_reverb_memory);
    grain_[1].Init(g_reverb_memory);
    grain_lp_[0].Set(Biquad::kLowPass, 3800.0, 0.0, 0.541, fs_);
    grain_lp_[1].Set(Biquad::kLowPass, 3800.0, 0.0, 1.307, fs_);
    for (auto& f : grain_lp_) f.z1 = f.z2 = 0.0f;
    grain_tone_.Reset();
    grain_tone_.SetCutoff(2500.0f, fs_);
    // 1.8 s of delay lines, a 90 ms diffuser that is heard only quietly
    // itself, so the hall swells in.
    tank_.Init(fs_, {45.0f, 210.0f, 90.0f, 0.3f, 0.45f}, GrainShift::kRing);

    dry_.Init(sr_, 20.0f, 1.0f);
    wet_.Init(sr_, 20.0f, 1.0f);
    from_in_.Init(sr_, 30.0f, 0.0f);
    from_tank_.Init(sr_, 30.0f, 0.0f);
    clean_.Init(sr_, 30.0f, 0.0f);
    vintage_.Init(fs_, 30.0f, 0.0f);
    second_.Init(fs_, 30.0f, 0.0f);
    const float blocks = sr_ / 48.0f;  // these move once per 1 ms block
    t60_.Init(blocks, 40.0f, 2.5f);
    high_.Init(blocks, 40.0f, -1.5f);
    low_.Init(blocks, 40.0f, 0.0f);
    mod_.Init(fs_, 60.0f, 0.0f);
    cut_.Init(fs_, 30.0f, 0.0f);
    send_.Init(sr_, 15.0f, 1.0f);
    hp_ = wl_ = wr_ = 0.0f;
    half_ = false;
    first_ = true;
  }

  void SetControls(const Controls& c) override {
    const float m = Clamp(c.knob[0], 0.0f, 1.0f);
    dry_.SetTarget(std::min(1.0f, 2.0f * (1.0f - m)));
    wet_.SetTarget(std::min(1.0f, 2.0f * m));
    t60_.SetTarget(FastLog2(MapExp(c.knob[1], 0.8f, 40.0f)));
    high_.SetTarget(FastLog2(MapExp(c.knob[3], 0.12f, 0.9f)));
    low_.SetTarget(c.knob[4] < 0.5f ? MapLin(2.0f * c.knob[4], -1.5f, 0.0f) : MapLin(2.0f * c.knob[4] - 1.0f, 0.0f, 0.585f));
    cut_.SetTarget(kTwoPi * MapExp(1.0f - 2.0f * std::min(c.knob[4], 0.5f), 60.0f, 400.0f) / fs_);
    mod_.SetTarget(ReverbTank::kMaxMod * c.knob[5]);

    // Where the shifter listens (Toggle 2) and how loud it is (Knob 3).
    const float amount = c.fs1_held ? 0.0f : c.knob[2];
    const Toggle mode = c.toggle[1];
    from_in_.SetTarget(mode == Toggle::Down ? 0.0f : kInput * amount);
    from_tank_.SetTarget(mode == Toggle::Up ? 0.0f : kRegen * amount);
    send_.SetTarget(c.fs1_held ? 0.0f : 1.0f);

    // Which voices (Toggle 1), made by which shifter (Toggle 3).
    const bool fifth = c.toggle[0] == Toggle::Middle, two = c.toggle[0] == Toggle::Down;
    bank_.SetLevels(fifth || two ? 0.8f : 1.0f, fifth ? 0.6f : 0.0f, two ? 0.6f : 0.0f);
    grain_[0].SetRatio(2.0f);
    if (fifth || two) grain_[1].SetRatio(two ? 4.0f : 3.0f);
    second_.SetTarget(fifth || two ? 0.6f : 0.0f);
    const Toggle shifter = c.toggle[2];
    clean_.SetTarget(shifter == Toggle::Up ? 1.0f : shifter == Toggle::Middle ? 0.7f : 0.0f);
    vintage_.SetTarget(shifter == Toggle::Down ? 0.8f : shifter == Toggle::Middle ? 0.55f : 0.0f);

    if (first_) {
      first_ = false;
      for (Smoothed* s : {&dry_, &wet_, &t60_, &high_, &low_, &mod_, &cut_, &from_in_, &from_tank_,
                          &clean_, &vintage_, &second_})
        s->Snap(s->Target());
      last_t_ = -100.0f;
    }
    const float t = t60_.Next(), h = high_.Next(), l = low_.Next();
    if (t != last_t_ || h != last_h_ || l != last_l_ || c.fs1_held != hold_) {
      last_t_ = t, last_h_ = h, last_l_ = l, hold_ = c.fs1_held;
      const float t60 = FastExp2(t);
      tank_.SetDecay(t60, FastExp2(l), FastExp2(h), hold_);
      gain_ = kWetGain * FastRsqrt(t60 + 0.3f);  // as in effects/plate
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float l = in_l[i], r = in_r[i];
      const float x = send_.Next() * 0.5f * (l + r);
      const float wl = half_ ? up_l_.UpFirst() : up_l_.UpSecond();
      const float wr = half_ ? up_r_.UpFirst() : up_r_.UpSecond();
      // What the shifter hears. Mono: the tank spreads it again.
      const float shift_in = SoftLimit(from_in_.Next() * x + from_tank_.Next() * 0.7f * (wl + wr));
      const float clean = bank_.Process(shift_in);
      down_.Push(x + clean_.Next() * clean);
      grain_in_.Push(shift_in);
      half_ = !half_;
      if (half_) {
        Tick(down_.Down(), grain_in_.Down());
        up_l_.Push(wl_);
        up_r_.Push(wr_);
      }
      const float dry = dry_.Next(), wet = wet_.Next();
      out_l[i] = SoftLimit(dry * l + wet * wl);
      out_r[i] = SoftLimit(dry * r + wet * wr);
    }
  }

  const ReverbTank& Tank() const { return tank_; }

 private:
  void Tick(float x, float shift_in) {
    // Vintage shifter. Low-pass first: read at 3x or 4x speed, anything
    // above 3-4 kHz would fold back down as a false note.
    grain_w_ = (grain_w_ + 1) & (GrainShift::kRing - 1);
    g_reverb_memory[grain_w_] = grain_lp_[1].Process(grain_lp_[0].Process(shift_in));
    const float v = vintage_.Next(), v2 = second_.Next();
    if (v > 1e-4f) {
      const float g = (1.0f - 0.33f * v2) * grain_[0].Process(grain_w_) + v2 * grain_[1].Process(grain_w_);
      // Each lap doubles every pitch, so without some damping here a few
      // laps would pile everything up at the harsh top end.
      x += v * grain_tone_.Process(g);
    }

    hp_ = FlushDenormal(hp_ + cut_.Next() * (x - hp_));
    x = gain_ * SoftLimit(x - hp_);
    tank_.Process(x, x, mod_.Next(), wl_, wr_);
  }

  static constexpr float kWetGain = 1.3f, kInput = 1.6f, kRegen = 1.23f;

  float sr_ = 48000.0f, fs_ = 24000.0f;
  HalfBand down_, grain_in_, up_l_, up_r_;
  OctaveVoices bank_;
  GrainShift grain_[2];
  Biquad grain_lp_[2];
  OnePoleLowpass grain_tone_;
  ReverbTank tank_;
  Smoothed dry_, wet_, from_in_, from_tank_, clean_, vintage_, second_;
  Smoothed t60_, high_, low_, mod_, cut_, send_;
  float last_t_ = -100.0f, last_h_ = 0, last_l_ = 0, gain_ = 1.0f, hp_ = 0.0f;
  float wl_ = 0, wr_ = 0;
  int grain_w_ = 0;
  bool hold_ = false, half_ = false, first_ = true;
};

}  // namespace fx::shimmer

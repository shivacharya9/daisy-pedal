// Overdrive: pre-filter -> gain -> waveshaper -> DC block -> tone -> level.
//
// Signal flow (one channel; the right channel is identical):
//
//   in -> high-pass 120 Hz -> x drive -> clip() -> DC blocker
//      -> low-pass "tone" -> x level -> out
//
// The 120 Hz high-pass before the clipper keeps low notes from turning to
// mush (the same trick a Tube Screamer uses). Clipping makes harmonics; the
// tone low-pass tames the fizzy top end.
#pragma once
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"

namespace fx::overdrive {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "overdrive",
        "Soft/asymmetric/hard clipping overdrive with tone and level.",
        {"Drive (0 to +36 dB)", "Tone (800 Hz to 8 kHz)",
         "Level (-30 to -2 dB)", nullptr, nullptr, nullptr},
        {"Clip: up=soft mid=asymmetric down=hard", nullptr, nullptr},
        nullptr,
        0.05f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    drive_.Init(sr_, 20.0f, 1.0f);
    level_.Init(sr_, 20.0f, 0.5f);
    tone_hz_.Init(sr_, 20.0f, 3000.0f);
    for (auto& ch : ch_) {
      ch.pre_hp.SetCutoff(120.0f, sr_);
      ch.dc.Init(sr_);
    }
  }

  void SetControls(const Controls& c) override {
    drive_.SetTarget(MapDb(c.knob[0], 0.0f, 36.0f));
    tone_hz_.SetTarget(MapExp(c.knob[1], 800.0f, 8000.0f));
    level_.SetTarget(MapDb(c.knob[2], -30.0f, -2.0f));
    shape_ = c.toggle[0];
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float drive = drive_.Next();
      const float level = level_.Next();
      // Recomputing the filter coefficient per sample costs one exp();
      // cheap enough here and keeps tone sweeps perfectly smooth.
      const float tone = tone_hz_.Next();
      ch_[0].tone.SetCutoff(tone, sr_);
      ch_[1].tone.a = ch_[0].tone.a;
      out_l[i] = ProcessSample(ch_[0], in_l[i], drive, level);
      out_r[i] = ProcessSample(ch_[1], in_r[i], drive, level);
    }
  }

 private:
  struct Channel {
    OnePoleLowpass pre_hp;  // used as a high-pass: x - lowpass(x)
    DcBlocker dc;
    OnePoleLowpass tone;
  };

  float Clip(float x) const {
    switch (shape_) {
      case Toggle::Up:  // soft: smooth, tube-like
        return FastTanh(x);
      case Toggle::Middle:  // asymmetric: negative side clips earlier
        return x >= 0.0f ? FastTanh(x) : 0.6f * FastTanh(x / 0.6f);
      case Toggle::Down:  // hard: diode-like, buzzier
      default:
        return Clamp(x, -0.7f, 0.7f) / 0.7f;
    }
  }

  float ProcessSample(Channel& ch, float x, float drive, float level) {
    const float hp = x - ch.pre_hp.Process(x);
    float y = Clip(hp * drive);
    y = ch.dc.Process(y);
    y = ch.tone.Process(y);
    return y * level;
  }

  float sr_ = 48000.0f;
  Smoothed drive_, level_, tone_hz_;
  Toggle shape_ = Toggle::Up;
  Channel ch_[2];
};

}  // namespace fx::overdrive

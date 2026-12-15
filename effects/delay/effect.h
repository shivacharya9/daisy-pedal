// Delay: a digital echo with darkening repeats and tap tempo.
//
//   in --+-------------------------------------------(dry)----> + -> limit -> out
//        |                                                      ^
//        +-> + -> [ delay line in SDRAM ] -> tone LP -> x mix --+
//            ^                              |
//            +------ soft clip <- x feedback+
//
// - The delay line lives in SDRAM (see FX_SDRAM in core/fx/platform.h).
// - The read position is fractional and linearly interpolated, so the delay
//   time can glide smoothly. Gliding bends the pitch like a tape delay.
// - Footswitch 1 is tap tempo: two taps set the time. Turning the Time knob
//   afterwards hands control back to the knob.
#pragma once
#include <cmath>
#include <algorithm>
#include <cstring>

#include "daisysp.h"  // DaisySP compiles on the desktop too
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/platform.h"
#include "fx/smooth.h"

namespace fx::delay {

constexpr float kMinTime = 0.04f;  // seconds
constexpr float kMaxTime = 1.5f;
// Enough room for kMaxTime at up to 96 kHz (~750 KB of SDRAM).
constexpr size_t kBufferSize = 192000;
static FX_SDRAM float g_buffer[kBufferSize];

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "delay",
        "Mono echo with feedback, tone and tap tempo; stereo out.",
        {"Time (40 ms to 1.5 s)", "Feedback (0 to 95%)", "Mix (0 to 100%)",
         "Tone of repeats (1 to 12 kHz)", nullptr, nullptr},
        {nullptr, nullptr, nullptr},
        "Tap tempo (tap twice)",
        6.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    std::memset(g_buffer, 0, sizeof(g_buffer));  // SDRAM is garbage at boot
    write_ = 0;
    // Glide at most 0.5 s of delay per second: pitch bends by at most 50%.
    time_s_.Init(sr_, 0.5f, 0.3f);
    feedback_.Init(sr_, 20.0f, 0.4f);
    mix_.Init(sr_, 20.0f, 0.5f);
    tone_.Init();  // low-pass mode by default
    tone_hz_.Init(sr_, 20.0f, 6000.0f);
    samples_ = 0;
    last_tap_ = -1;
  }

  void SetControls(const Controls& c) override {
    const float knob_time = MapExp(c.knob[0], kMinTime, kMaxTime);

    // Tap tempo: interval between the last two presses sets the time.
    if (c.fs1_pressed) {
      if (last_tap_ >= 0) {
        const float interval = (samples_ - last_tap_) / sr_;
        if (interval >= kMinTime && interval <= kMaxTime) {
          tapped_time_ = interval;
          knob_at_tap_ = c.knob[0];
        }
      }
      last_tap_ = samples_;
    }
    // Moving the knob by more than ~5% takes over from the tap.
    if (tapped_time_ > 0.0f && std::fabs(c.knob[0] - knob_at_tap_) > 0.05f)
      tapped_time_ = 0.0f;

    time_s_.SetTarget(tapped_time_ > 0.0f ? tapped_time_ : knob_time);
    feedback_.SetTarget(MapLin(c.knob[1], 0.0f, 0.95f));
    mix_.SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    tone_hz_.SetTarget(MapExp(c.knob[3], 1000.0f, 12000.0f));
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    const size_t max_delay = std::min(kBufferSize - 2,
                                      static_cast<size_t>(kMaxTime * sr_));
    for (size_t i = 0; i < n; ++i) {
      const float dry = 0.5f * (in_l[i] + in_r[i]);  // mono sum
      const float delay = Clamp(time_s_.Next() * sr_, 1.0f,
                                static_cast<float>(max_delay));

      // Smoothed like every other knob: jumping the cutoff clicks.
      tone_.SetFrequency(tone_hz_.Next() / sr_);
      const float wet = tone_.Process(Read(delay));
      const float fb = FastTanh(wet * feedback_.Next());
      g_buffer[write_] = FlushDenormal(dry + fb);
      if (++write_ >= kBufferSize) write_ = 0;

      const float mix = mix_.Next();
      out_l[i] = SoftLimit(in_l[i] + mix * wet);
      out_r[i] = SoftLimit(in_r[i] + mix * wet);
    }
    samples_ += static_cast<int64_t>(n);
  }

 private:
  // Read `delay` samples behind the write head, with linear interpolation.
  float Read(float delay) const {
    float pos = static_cast<float>(write_) - delay;
    if (pos < 0.0f) pos += static_cast<float>(kBufferSize);
    const size_t i0 = static_cast<size_t>(pos);
    const size_t i1 = (i0 + 1) % kBufferSize;
    const float frac = pos - static_cast<float>(i0);
    return g_buffer[i0] + frac * (g_buffer[i1] - g_buffer[i0]);
  }

  float sr_ = 48000.0f;
  size_t write_ = 0;
  Slewed time_s_;
  Smoothed feedback_, mix_, tone_hz_;
  daisysp::OnePole tone_;  // DaisySP one-pole filter (takes Hz / sample rate)
  int64_t samples_ = 0;
  int64_t last_tap_ = -1;
  float tapped_time_ = 0.0f;
  float knob_at_tap_ = 0.0f;
};

}  // namespace fx::delay

// Harmonic tremolo, approach 2: a small neural network that has learned to
// sound like the brownface circuit model (effects/harmtrem_vintage).
//
// Where the training data came from. "Neural amp modelling" (NAM, GuitarML,
// the Neural DSP and Quad Cortex captures) normally learns from recordings
// of a real device: play test audio through the amp, record what comes out,
// and teach a network to turn the first into the second. We have no
// brownface amp to record, so the teacher is our own circuit model: about a
// minute of guitar, synthetic notes, chords, a sweep and noise went through
// it with random speed, intensity and LFO shape (tools/neural_trem/). The
// network can only ever be as authentic as that teacher. What this approach
// shows is whether a network small enough for the Seed3 can learn a
// harmonic tremolo at all, and what it costs; if one day you record a real
// amp, the same code and training script can learn from that instead.
//
// The network is a GRU (gated recurrent unit) with 8 hidden values, run
// once per sample at 48 kHz. Per sample it sees three numbers:
//   x      the guitar sample
//   lfo    the LFO value, -1..1 (made with ordinary code, as in the other
//          versions, so tap tempo and the shape toggle still work)
//   depth  the Intensity knob, 0..1
// and keeps 8 numbers of memory (h) between samples. Each step:
//   r = sigmoid(Wr [x lfo depth] + Ur h + br)     "reset": how much old
//                                                 memory feeds the new guess
//   z = sigmoid(Wz [..] + Uz h + bz)              "update": keep old memory
//                                                 vs take the new guess
//   n = tanh(Wn [..] + r * (Un h + bn))           the new guess
//   h = (1 - z) * n + z * h
//   out = Wo h + bo
// Why this can do a harmonic tremolo: the "update" gate lets each memory
// value act like a one-pole filter whose speed the network picks (that is
// how it builds the 145 Hz and 637 Hz split), and the gates multiply, which
// is what applying an LFO gain to a band needs.
//
// How well it learned: on the part of Shiv's recording it never trained
// on, the error is about 1.5% of the signal's energy (ESR 0.0145, -18 dB).
// A 16-unit network only got to 0.0112 (-19.5 dB) for three times the CPU,
// so 8 it is.
//
// Cost: about 3 * 8 * (8 + 3) = 264 multiply-adds and 24 sigmoid/tanh per
// sample. Stereo modes need a second copy of the network (the right side
// has its own LFO), which doubles the cost. See README for Seed3 load.
#pragma once
#include <cmath>
#include <cstring>

#include "effects/harmtrem_neural/weights.h"
#include "fx/brownface.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::harmtrem_neural {

// tanh to about 1e-5 (Lambert's continued fraction, 7th/6th order). The
// effect-wide FastTanh is only good to 0.1% and stops at |x| = 3; a network
// trained with the exact tanh drifts if its activations are that rough.
inline float AccurateTanh(float x) {
  if (x > 4.97f) return 1.0f;
  if (x < -4.97f) return -1.0f;
  const float x2 = x * x;
  const float num = x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)));
  const float den = 135135.0f + x2 * (62370.0f + x2 * (3150.0f + 28.0f * x2));
  return num / den;
}
inline float Sigmoid(float x) { return 0.5f + 0.5f * AccurateTanh(0.5f * x); }

// One GRU with its memory. The weights are copied into the object at
// Init() so they live in the fast RAM next to the CPU (DTCM) with the rest
// of the effect, instead of being fetched from flash every sample.
//
// Speed notes (this loop runs 48,000 times a second): the recurrent weights
// are stored transposed, so each memory value h[k] is loaded once and
// multiplied into all 3H gate sums; and the loops are fully unrolled
// (H is a compile-time constant), which lets the compiler keep all the
// sums in FPU registers instead of memory. On the Cortex-M7 that saves
// about 10% for H = 8 (it hurts for H = 16: too many sums to fit).
class Gru {
 public:
  static constexpr int H = weights::kHidden;

  void Init() {
    for (int j = 0; j < 3 * H; ++j) {
      for (int i = 0; i < 3; ++i) wih_[i][j] = weights::kWih[j * 3 + i];
      for (int k = 0; k < H; ++k) whh_t_[k][j] = weights::kWhh[j * H + k];
      // Reset and update gates simply add both biases; the "new" gate
      // keeps its recurrent bias separate because r multiplies it.
      bias_[j] = weights::kBih[j] + (j < 2 * H ? weights::kBhh[j] : 0.0f);
    }
    for (int j = 0; j < H; ++j) {
      bhn_[j] = weights::kBhh[2 * H + j];
      wout_[j] = weights::kWout[j];
      h_[j] = 0.0f;
    }
    bout_ = weights::kBout[0];
  }

  float Step(float x, float lfo, float depth) {
    // PyTorch packs the three gates as rows [reset | update | new].
    float in[3 * H], rec_n[H];
#pragma GCC unroll 48
    for (int j = 0; j < 3 * H; ++j)
      in[j] = bias_[j] + wih_[0][j] * x + wih_[1][j] * lfo + wih_[2][j] * depth;
#pragma GCC unroll 16
    for (int j = 0; j < H; ++j) rec_n[j] = bhn_[j];
#pragma GCC unroll 16
    for (int k = 0; k < H; ++k) {
      const float hk = h_[k];
#pragma GCC unroll 32
      for (int j = 0; j < 2 * H; ++j) in[j] += whh_t_[k][j] * hk;
#pragma GCC unroll 16
      for (int j = 0; j < H; ++j) rec_n[j] += whh_t_[k][2 * H + j] * hk;
    }
    float y = bout_;
#pragma GCC unroll 16
    for (int j = 0; j < H; ++j) {
      const float r = Sigmoid(in[j]), z = Sigmoid(in[H + j]);
      const float cand = AccurateTanh(in[2 * H + j] + r * rec_n[j]);
      h_[j] = cand + z * (h_[j] - cand);  // (1 - z) * cand + z * h
      y += wout_[j] * h_[j];
    }
    return y;
  }

 private:
  float wih_[3][3 * H];
  float whh_t_[H][3 * H];
  float bias_[3 * H], bhn_[H], wout_[H];
  float bout_ = 0.0f;
  float h_[H];
};

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "harmtrem_neural",
        "Neural harmonic tremolo: an 8-unit GRU trained on the brownface "
        "circuit model.",
        {"Speed (1 to 10 Hz)", "Intensity (0 to 100%)", nullptr,
         "Level (-9 to +9 dB)", nullptr, nullptr},
        {"LFO: up=tube oscillator mid=pure sine down=rounded square",
         "Stereo: up=mono mid=wide (90 deg) down=swap (180 deg); stereo "
         "runs a second network",
         nullptr},
        "Tap tempo (two taps set the speed; move Knob 1 to go back)",
        0.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    rate_hz_.Init(sr_, 50.0f, 4.0f);
    intensity_.Init(sr_, 20.0f, 0.5f);
    level_.Init(sr_, 20.0f, 1.0f);
    tap_.Init(sr_);
    net_l_.Init();
    net_r_.Init();
    dc_l_.Init(sr_);
    dc_r_.Init(sr_);
    env_ = gate_ = 0.0f;
    env_release_ = std::exp(-1.0f / (0.05f * sr_));  // 50 ms
    gate_coeff_ = 1.0f - std::exp(-1.0f / (0.005f * sr_));  // 5 ms
    phase_ = 0.0f;
  }

  void SetControls(const Controls& c) override {
    tap_.Tap(c.fs1_pressed, c.knob[0]);
    rate_hz_.SetTarget(tap_.Active() ? tap_.RateHz() : MapExp(c.knob[0], 1.0f, 10.0f));
    intensity_.SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    level_.SetTarget(MapDb(c.knob[3], -9.0f, 9.0f));
    shape_ = c.toggle[0];
    const float offset = c.toggle[1] == Toggle::Up ? 0.0f
                         : c.toggle[1] == Toggle::Middle ? 0.25f : 0.5f;
    if (offset > 0.0f && stereo_offset_ == 0.0f) {
      // Entering stereo: start the right network from the left one's
      // memory so it doesn't spend its first milliseconds settling.
      net_r_ = net_l_;
    }
    stereo_offset_ = offset;
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    tap_.Tick(n);
    const bool stereo = stereo_offset_ > 0.0f || in_l != in_r;
    for (size_t i = 0; i < n; ++i) {
      const float depth = intensity_.Next();
      const float level = level_.Next();
      phase_ += rate_hz_.Next() / sr_;
      if (phase_ >= 1.0f) phase_ -= 1.0f;
      // Gate: with no input the network still makes a faint wobble at the
      // LFO rate (about -51 dBFS: it learned the circuit with its biases,
      // and nothing in training said "silence in, exactly silence out").
      // Fade the output out only when the input is below -80 dBFS, far
      // under any guitar's noise floor, so it never touches playing.
      const float a = std::fmax(std::fabs(in_l[i]), std::fabs(in_r[i]));
      env_ = a > env_ ? a : env_ * env_release_;
      const float open = Clamp((env_ - kGateClosed) / (kGateOpen - kGateClosed), 0.0f, 1.0f);
      gate_ += gate_coeff_ * (open - gate_);
      if (gate_ < 1e-6f) gate_ = 0.0f;  // snap shut (no denormals)
      if (env_ < 1e-9f) env_ = 0.0f;
      const float g = level * gate_;
      const float yl = net_l_.Step(in_l[i], Lfo(phase_), depth);
      out_l[i] = SoftLimit(g * dc_l_.Process(yl));
      if (stereo) {
        float pr = phase_ + stereo_offset_;
        if (pr >= 1.0f) pr -= 1.0f;
        const float yr = net_r_.Step(in_r[i], Lfo(pr), depth);
        out_r[i] = SoftLimit(g * dc_r_.Process(yr));
      } else {
        out_r[i] = out_l[i];
      }
    }
  }

 private:
  float Lfo(float phase) const {
    switch (shape_) {
      case Toggle::Middle:
        return brownface::SinCycle(phase);
      case Toggle::Down:
        return FastTanh(3.0f * brownface::SinCycle(phase));
      case Toggle::Up:
      default:
        return brownface::PhaseShiftLfo(phase);
    }
  }

  static constexpr float kGateClosed = 1e-4f;  // -80 dBFS
  static constexpr float kGateOpen = 5e-4f;    // -66 dBFS

  float sr_ = 48000.0f;
  float env_ = 0.0f, env_release_ = 0.0f, gate_ = 0.0f, gate_coeff_ = 1.0f;
  Smoothed rate_hz_, intensity_, level_;
  TapTempo tap_;
  Gru net_l_, net_r_;
  DcBlocker dc_l_, dc_r_;
  float phase_ = 0.0f;
  float stereo_offset_ = 0.0f;
  Toggle shape_ = Toggle::Up;
};

}  // namespace fx::harmtrem_neural

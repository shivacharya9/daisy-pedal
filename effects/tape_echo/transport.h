// transport.h: the moving parts of a tape echo that make its pitch wander.
//
// A tape machine never moves tape at a perfectly steady speed. Every
// rotating part adds its own speed ripple, and each one has a signature:
//
//   part                      what you hear               rate (typical)
//   ------------------------  --------------------------  -----------------
//   reels / tape tension      slow, random "wow"          0.3 - 2 Hz
//   motor speed servo         very slow drift, "hunting"  0.05 - 0.3 Hz
//   pinch roller (eccentric)  periodic lurch, not a sine  1 - 3 Hz
//   capstan shaft             periodic "flutter"          5 - 12 Hz
//   tape rubbing heads/guides "scrape flutter": grainy    30 - 80 Hz, noisy
//   tape-loop splice          a bump once per loop pass   every few seconds
//   worn / shed oxide         dropouts: level and treble  random
//                             dips
//
// Wow is defined as speed variation below ~10 Hz and flutter as 10 to 100 Hz
// (Downing & Terjesen, "Real-time digital modeling of the Roland Space
// Echo", 2016, who measured the slow drift of a real RE-201 as noise with
// a ~1 Hz corner; we use that shape for the random wow).
//
// How it's used: Transport::Next() returns, per sample,
//   speed   fractional speed error of the whole tape path (shared by the
//           record and the playback head, so it bends delay time),
//   local   extra displacement, in samples, of the tape at the playback head
//           only (tension changes between the heads, scrape flutter),
//   gain    playback level (1 = no dropout),
//   dull    0..1, how much treble a dropout is taking away right now.
//
// Rotating parts turn faster when the tape runs faster, so the periodic
// parts' rates follow tape speed (Effect passes `speed_ratio`), the way
// they do on a real machine when you change its speed.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "fx/dsp.h"

namespace fx::tape_echo {

// Tiny fast random numbers (xorshift32). Not for crypto, fine for audio.
struct Rng {
  uint32_t s = 0x12345678u;
  uint32_t Next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  float Uni() { return float(Next() >> 8) * (1.0f / 16777216.0f); }  // [0, 1)
  float Bi() { return 2.0f * Uni() - 1.0f; }                          // [-1, 1)
};

// White noise through two identical one-pole low-passes, scaled to unit
// standard deviation. Smooth, random wandering with a corner at `hz`.
class SmoothNoise {
 public:
  void Init(float hz, float sample_rate, uint32_t seed) {
    rng_.s = seed;
    a_ = 1.0f - std::exp(-kTwoPi * hz / sample_rate);
    // Variance of white uniform noise (1/3) through H(z) = a^2/(1 - p z^-1)^2:
    // sum of h[n]^2 = a^4 (1 + p^2) / (1 - p^2)^3.
    const double a = a_, p = 1.0 - a_;
    const double var = (1.0 / 3.0) * a * a * a * a * (1 + p * p) /
                       ((1 - p * p) * (1 - p * p) * (1 - p * p));
    norm_ = float(1.0 / std::sqrt(var));
    z1_ = z2_ = 0.0f;
  }
  float Next() {
    z1_ += a_ * (rng_.Bi() - z1_);
    z2_ += a_ * (z1_ - z2_);
    return z2_ * norm_;
  }

 private:
  Rng rng_;
  float a_ = 0.0f, norm_ = 1.0f, z1_ = 0.0f, z2_ = 0.0f;
};

// One character of machine. Depths are percent of tape speed with the Wow
// knob fully up; the knob scales all of them together.
struct MachineSpec {
  float bandwidth_hz;   // tape treble limit (gap loss) at the reference speed
  float wow, wow_hz;    // random wow: depth, corner
  float drift, drift_hz;  // slow motor hunting / tape stretch
  float pinch, pinch_hz, pinch_lurch;  // roller: depth, rate, 0 = sine .. 1 = lurchy
  float capstan, capstan_hz, capstan_jitter;
  float scrape;         // grainy high-rate flutter at the playback head
  float splice;         // speed bump + level dip once per loop pass
  float dropout_rate;   // dropouts per second
  float dropout_depth;  // deepest dip, 0..1 of the level
  float local;          // share of wow/roller/capstan felt at the play head only
};

// Set() glides every field at once by walking the struct as an array of
// floats, so it must contain nothing else.
static_assert(sizeof(MachineSpec) == 16 * sizeof(float), "MachineSpec: floats only");

// Toggle 1. Numbers are judgement calls informed by flutter specs:
// a serviced studio deck measures ~0.05% weighted flutter, a tired echo
// unit 0.2-0.5%, a cheap or stretched cassette 1% or more. Full knob goes
// a few times past that, because a pedal should be able to get seasick.
constexpr MachineSpec kStudio = {
    11000.0f, 0.35f, 1.2f, 0.0f, 0.15f, 0.15f, 2.3f, 0.1f,
    0.12f, 9.5f, 0.02f, 0.04f, 0.0f, 0.0f, 0.0f, 0.35f};
constexpr MachineSpec kWornEcho = {
    7500.0f, 0.6f, 0.9f, 0.35f, 0.15f, 0.55f, 1.7f, 0.6f,
    0.3f, 7.8f, 0.08f, 0.10f, 1.0f, 0.6f, 0.35f, 0.35f};
constexpr MachineSpec kOldCassette = {
    5200.0f, 1.6f, 0.6f, 1.0f, 0.08f, 0.7f, 1.1f, 0.8f,
    0.35f, 6.0f, 0.10f, 0.15f, 0.0f, 2.0f, 0.7f, 0.45f};

class Transport {
 public:
  struct Out {
    float speed;  // fractional speed error, shared by both heads
    float local;  // playback-head displacement, samples
    float gain;   // dropout level, 1 = none
    float dull;   // dropout treble loss, 0..1
  };

  void Init(float sample_rate) {
    sr_ = sample_rate;
    wow_.Init(1.0f, sr_, 0x9e3779b9u);
    wow_local_.Init(1.0f, sr_, 0x7f4a7c15u);
    drift_.Init(0.15f, sr_, 0x2545f491u);
    scrape_lo_.Init(80.0f, sr_, 0x6c8e9cf5u);
    scrape_hi_.Init(25.0f, sr_, 0x6c8e9cf5u);  // same seed: hi - lo = band-pass
    jitter_.Init(3.0f, sr_, 0x1b873593u);
    pinch_ph_ = 0.0f;
    capstan_ph_ = 0.37f;
    splice_ph_ = 0.0f;
    splice_env_ = 0.0f;
    drop_left_ = 0;
    drop_len_ = 1;
    drop_depth_ = 0.0f;
    spec_ = kStudio;
    amount_ = 0.0f;
  }

  // Called once per block. Spec values glide (one-pole per block) so a toggle flip changes the
  // machine smoothly instead of jumping the tape speed.
  void Set(const MachineSpec& target, float speed_ratio,
           float delay_seconds, size_t block) {
    const float k = 1.0f - std::exp(-float(block) / (0.15f * sr_));
    float* s = &spec_.bandwidth_hz;
    const float* t = &target.bandwidth_hz;
    for (size_t i = 0; i < sizeof(MachineSpec) / sizeof(float); ++i)
      s[i] += k * (t[i] - s[i]);
    speed_ratio_ = speed_ratio;
    // A tape loop about seven head-spacings long passes its splice every
    // 7 x delay time (longer delay = slower tape = longer lap).
    splice_period_ = Clamp(7.0f * delay_seconds, 1.2f, 10.0f);
  }

  const MachineSpec& Spec() const { return spec_; }

  // amount: the Wow & flutter knob after its taper and smoothing, 0..1.
  Out Next(float amount) {
    amount_ = amount;
    const float pct = 0.01f * amount_;
    const MachineSpec& m = spec_;

    // Random wow and slow drift: smooth noise.
    const float wow = m.wow * wow_.Next();
    const float drift = m.drift * drift_.Next();

    // Pinch roller: an off-centre wheel. sin + some 2nd and 3rd harmonic
    // gives a lurch (fast push, slow return) instead of a smooth sine.
    const float jit = 1.0f + m.capstan_jitter * jitter_.Next();
    pinch_ph_ += m.pinch_hz * speed_ratio_ / sr_;
    if (pinch_ph_ >= 1.0f) pinch_ph_ -= 1.0f;
    const float pw = kTwoPi * pinch_ph_;
    const float lurch = m.pinch_lurch;
    const float pinch = m.pinch * (std::sin(pw) + 0.5f * lurch * std::sin(2 * pw + 0.7f) +
                                   0.25f * lurch * std::sin(3 * pw + 1.9f)) /
                        (1.0f + 0.45f * lurch);

    // Capstan: faster, nearly periodic, its rate wobbles a little.
    capstan_ph_ += m.capstan_hz * speed_ratio_ * jit / sr_;
    if (capstan_ph_ >= 1.0f) capstan_ph_ -= 1.0f;
    const float capstan = m.capstan * std::sin(kTwoPi * capstan_ph_);

    // Splice: a short dip in speed and level once per loop pass.
    float splice_speed = 0.0f, splice_gain = 1.0f;
    if (m.splice > 0.01f) {
      splice_ph_ += 1.0f / (splice_period_ * sr_);
      if (splice_ph_ >= 1.0f) {
        splice_ph_ -= 1.0f;
        splice_env_ = 1.0f;
      }
      if (splice_env_ > 0.0f) {
        // Raised cosine bump over ~30 ms.
        const float e = 0.5f - 0.5f * std::cos(kTwoPi * splice_env_);
        splice_speed = -0.8f * m.splice * e;
        splice_gain = 1.0f - 0.4f * m.splice * amount_ * e;
        splice_env_ -= 1.0f / (0.03f * sr_);
        if (splice_env_ < 0.0f) splice_env_ = 0.0f;
      }
    }

    // Dropouts: random events (Poisson), each a smooth dip 15-90 ms long.
    float drop = 0.0f;
    if (drop_left_ > 0) {
      const float x = float(drop_left_) / float(drop_len_);
      drop = drop_depth_ * (0.5f - 0.5f * std::cos(kTwoPi * x));
      --drop_left_;
    } else if (m.dropout_rate > 0.0f &&
               rng_.Uni() < m.dropout_rate * amount_ / sr_) {
      drop_len_ = size_t((0.015f + 0.075f * rng_.Uni()) * sr_);
      drop_left_ = drop_len_;
      drop_depth_ = m.dropout_depth * amount_ * (0.3f + 0.7f * rng_.Uni());
    }

    // Shared speed error, and the part felt only at the playback head.
    // Displacement for a speed error e at frequency f is e * fs / (2 pi f)
    // samples, so a local term gives the same pitch wobble as a shared one.
    const float shared = (1.0f - m.local) * (wow + pinch + capstan) + drift + splice_speed;
    const float sr2pi = sr_ / kTwoPi;
    const float local_disp =
        m.local * (m.wow * wow_local_.Next() * sr2pi / m.wow_hz +
                   pinch * sr2pi / (m.pinch_hz * speed_ratio_) +
                   capstan * sr2pi / (m.capstan_hz * speed_ratio_)) +
        m.scrape * (scrape_lo_.Next() - scrape_hi_.Next()) * sr2pi / 45.0f;

    Out o;
    o.speed = pct * shared;
    o.local = pct * local_disp;
    o.gain = (1.0f - drop) * splice_gain;
    o.dull = Clamp(2.0f * drop + (1.0f - splice_gain), 0.0f, 1.0f);
    return o;
  }

 private:
  float sr_ = 48000.0f;
  MachineSpec spec_ = kStudio;
  float amount_ = 0.0f, speed_ratio_ = 1.0f, splice_period_ = 3.0f;
  SmoothNoise wow_, wow_local_, drift_, scrape_lo_, scrape_hi_, jitter_;
  Rng rng_;
  float pinch_ph_ = 0.0f, capstan_ph_ = 0.0f, splice_ph_ = 0.0f, splice_env_ = 0.0f;
  size_t drop_left_ = 0, drop_len_ = 1;
  float drop_depth_ = 0.0f;
};

}  // namespace fx::tape_echo

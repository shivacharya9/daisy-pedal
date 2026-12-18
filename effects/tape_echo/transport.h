// transport.h: the moving parts of a worn tape machine that make its pitch
// wander.
//
// A tape machine never moves tape at a perfectly steady speed. Every
// rotating part adds its own speed ripple, each with a signature. The
// IEC 60386 bands, and what lives in them:
//
//   band             rate        heard as             comes from
//   ---------------  ----------  -------------------  ------------------------
//   drift            < 0.5 Hz    slow pitch sag       motor servo hunting, belt
//                                                     glaze, tape stretch
//   wow              0.5 - 6 Hz  vibrato-like pitch   reels (once per turn),
//                                                     pinch roller, tension
//   flutter          6 - 100 Hz  roughness, "dirt"    capstan (fundamental +
//                                                     harmonics), random flutter
//   scrape flutter   > 100 Hz    grit, sidebands      stick-slip friction at
//                                                     heads and guides
//
// Plus events: a tape-loop splice passing once per lap, oxide dropouts,
// and on belt-driven cassette decks, a glazed belt that slips for a moment
// and catches up.
//
// What a real machine's spectrum looks like (and why a sine LFO sounds
// fake): the capstan's line plus its harmonics (motor non-linearity),
// reel-related slow wow that drifts as the reels change size, and a
// broadband random floor. The capstan's harmonic shape below comes from
// Jatin Chowdhury's measurements for ChowTape (AnalogTapeModel,
// FlutterProcess): 2nd harmonic at 0.35 and 3rd at 0.43 of the
// fundamental, with fixed phase offsets. The random wow is a mean-reverting
// (Ornstein-Uhlenbeck-like) process: smooth noise with a ~1 Hz corner, the
// same shape Downing & Terjesen measured on a Roland RE-201. Echoplex
// rates (~1.5 Hz wow, ~4 Hz flutter) are from "Echoplexus" (Scientific
// Guitarist). Flutter specs set the scale: a serviced studio deck is
// ~0.04-0.05% weighted RMS, a hi-fi cassette up to 0.2%, a cheap one 0.4%,
// and a worn one more. "Above 0.2% it is obvious."
//
// Usage: Transport::Next(amount) returns, per sample,
//   speed   fractional speed error of the whole tape path (shared by the
//           record and playback heads, so it bends the delay time),
//   local   extra displacement, in samples, at the playback head only
//           (tension changing between the heads, scrape flutter),
//   gain    playback level (1 = no dropout),
//   dull    0..1, how much treble a dropout is taking away right now.
//
// Rotating parts turn faster when the tape runs faster, so periodic rates
// follow tape speed (`speed_ratio`), the way they do on a real machine.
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
// standard deviation: smooth, random, mean-reverting wandering with a
// corner at `hz`.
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

// A rotating part: a phase that advances at `hz`, with its rate wandering
// a little (worn bearings, belt), producing a fundamental plus 2nd and 3rd
// harmonics.
class Rotor {
 public:
  void Init(float sample_rate, uint32_t seed, float phase) {
    sr_ = sample_rate;
    ph_ = phase;
    wander_.Init(0.3f, sample_rate, seed);
  }
  // h2/h3: harmonic amplitudes; p2/p3: their phase offsets (radians).
  float Next(float hz, float jitter, float h2, float p2, float h3, float p3) {
    ph_ += hz * (1.0f + jitter * wander_.Next()) / sr_;
    if (ph_ >= 1.0f) ph_ -= 1.0f;
    if (ph_ < 0.0f) ph_ += 1.0f;
    const float w = kTwoPi * ph_;
    return (std::sin(w) + h2 * std::sin(2.0f * w + p2) + h3 * std::sin(3.0f * w + p3)) /
           (1.0f + 0.5f * (h2 + h3));
  }

 private:
  float sr_ = 48000.0f, ph_ = 0.0f;
  SmoothNoise wander_;
};

// One worn machine. Depths are percent of tape speed with the Wow knob
// fully up (the knob's taper puts noon at about a third of these, which
// lands near the published "worn" figures). Rates are at the reference
// tape speed.
struct MachineSpec {
  float bandwidth_hz;          // tape treble limit (gap loss), reference speed
  float wow, wow_hz;           // random, mean-reverting wow
  float drift, drift_hz;       // motor hunting / tape stretch, very slow
  float reel, reel_hz;         // once per reel turn (0 on loop machines)
  float pinch, pinch_hz, pinch_lurch;  // pinch roller; lurch 0 = sine .. 1
  float capstan, capstan_hz;   // capstan line + measured harmonics
  float jitter;                // how much the rotors' rates wander
  float flutter;               // broadband random flutter, 6-60 Hz
  float scrape;                // scrape flutter, 100-400 Hz, play head only
  float splice;                // tape-loop splice bump, once per lap
  float belt_slip_rate;        // belt slips per second (cassette)
  float dropout_rate;          // dropouts per second
  float dropout_depth;         // deepest dip, 0..1 of the level
  float local;                 // share of wow/roller/capstan at the play head only
};
// Set() glides every field at once by walking the struct as an array of
// floats, so it must contain nothing else.
static_assert(sizeof(MachineSpec) == 20 * sizeof(float), "MachineSpec: floats only");

// Toggle 1 up: a worn tape echo unit (Echoplex EP-3 / Space Echo style).
// An endless tape loop, no reels. The loop and roller give a lurching
// ~1.5 Hz wow, the capstan a ~4 Hz flutter whose rate follows the motor
// speed, and the splice bumps once per lap.
constexpr MachineSpec kTapeEcho = {
    /*bandwidth*/ 7000.0f, /*wow*/ 0.45f, 1.0f, /*drift*/ 0.25f, 0.12f,
    /*reel*/ 0.0f, 1.0f, /*pinch*/ 0.6f, 1.5f, 0.6f, /*capstan*/ 0.35f, 4.2f,
    /*jitter*/ 0.04f, /*flutter*/ 0.10f, /*scrape*/ 0.02f, /*splice*/ 1.0f,
    /*belt*/ 0.0f, /*dropouts*/ 0.4f, 0.3f, /*local*/ 0.35f};

// Toggle 1 middle: a worn reel-to-reel / broadcast tape station. Better
// bandwidth and steadier, but its reels add a once-per-turn wow whose rate
// drifts as the tape winds, the capstan line sits higher (~12 Hz), and the
// stationary guides add scrape.
constexpr MachineSpec kReelDeck = {
    /*bandwidth*/ 9500.0f, /*wow*/ 0.25f, 0.7f, /*drift*/ 0.15f, 0.08f,
    /*reel*/ 0.4f, 0.8f, /*pinch*/ 0.15f, 3.0f, 0.2f, /*capstan*/ 0.2f, 12.0f,
    /*jitter*/ 0.03f, /*flutter*/ 0.07f, /*scrape*/ 0.05f, /*splice*/ 0.0f,
    /*belt*/ 0.0f, /*dropouts*/ 0.25f, 0.2f, /*local*/ 0.3f};

// Toggle 1 down: a worn, belt-driven cassette deck. Slow tape (4.76 cm/s),
// so the darkest; slow hub wow, a lurchy pinch roller, a glazed belt that
// slips, lots of random flutter, and shedding tape.
constexpr MachineSpec kCassette = {
    /*bandwidth*/ 5200.0f, /*wow*/ 0.8f, 0.8f, /*drift*/ 0.6f, 0.06f,
    /*reel*/ 0.45f, 0.5f, /*pinch*/ 0.55f, 2.2f, 0.8f, /*capstan*/ 0.3f, 7.0f,
    /*jitter*/ 0.08f, /*flutter*/ 0.15f, /*scrape*/ 0.03f, /*splice*/ 0.0f,
    /*belt*/ 0.5f, /*dropouts*/ 1.5f, 0.6f, /*local*/ 0.45f};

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
    drift_.Init(0.12f, sr_, 0x2545f491u);
    flutter_lo_.Init(60.0f, sr_, 0x6c8e9cf5u);
    flutter_hi_.Init(6.0f, sr_, 0x6c8e9cf5u);  // same seed: lo - hi = band-pass
    scrape_lo_.Init(400.0f, sr_, 0x85ebca6bu);
    scrape_hi_.Init(100.0f, sr_, 0x85ebca6bu);
    reel_rate_.Init(0.02f, sr_, 0xc2b2ae35u);
    reel_.Init(sr_, 0x27d4eb2fu, 0.1f);
    pinch_.Init(sr_, 0x165667b1u, 0.6f);
    capstan_.Init(sr_, 0xd3a2646cu, 0.3f);
    splice_ph_ = 0.0f;
    splice_env_ = 0.0f;
    slip_left_ = 0;
    slip_len_ = 1;
    slip_depth_ = 0.0f;
    drop_left_ = 0;
    drop_len_ = 1;
    drop_depth_ = 0.0f;
    spec_ = kTapeEcho;
  }

  // Called once per block. Spec values glide (one-pole per block) so a
  // toggle flip changes the machine smoothly instead of jumping its speed.
  void Set(const MachineSpec& target, float speed_ratio, float delay_seconds, size_t block) {
    const float k = 1.0f - std::exp(-float(block) / (0.15f * sr_));
    float* s = &spec_.bandwidth_hz;
    const float* t = &target.bandwidth_hz;
    for (size_t i = 0; i < sizeof(MachineSpec) / sizeof(float); ++i) s[i] += k * (t[i] - s[i]);
    speed_ratio_ = speed_ratio;
    // A tape loop about seven head-spacings long passes its splice every
    // 7 x delay time (longer delay = slower tape = longer lap).
    splice_period_ = Clamp(7.0f * delay_seconds, 1.2f, 10.0f);
  }

  const MachineSpec& Spec() const { return spec_; }

  // amount: the Wow & flutter knob after its taper and smoothing, 0..1.
  Out Next(float amount) {
    const float pct = 0.01f * amount;
    const MachineSpec& m = spec_;
    const float sr = speed_ratio_;

    // Slow random parts.
    const float wow = m.wow * wow_.Next();
    const float drift = m.drift * drift_.Next();
    // Reel: once per turn. As tape winds from one reel to the other their
    // diameters change, so the rate slowly wanders (about +-30%).
    const float reel_hz =
        m.reel_hz * sr * (1.0f + 0.3f * Clamp(reel_rate_.Next(), -1.5f, 1.5f));
    const float reel = m.reel * reel_.Next(reel_hz, m.jitter, 0.3f, 0.5f, 0.1f, 2.0f);
    // Pinch roller: off-centre, so a lurch (fast push, slow return).
    const float l = m.pinch_lurch;
    const float pinch =
        m.pinch * pinch_.Next(m.pinch_hz * sr, m.jitter, 0.5f * l, 0.7f, 0.25f * l, 1.9f);
    // Capstan: the line with its measured 2nd and 3rd harmonics.
    const float capstan = m.capstan * capstan_.Next(m.capstan_hz * sr, m.jitter, 0.35f,
                                                    13.0f * kPi / 4.0f, 0.43f, -kPi / 10.0f);
    // Broadband random flutter, 6-60 Hz (band-pass = difference of two
    // low-passes fed the same noise).
    const float flutter = m.flutter * 2.0f * (flutter_lo_.Next() - flutter_hi_.Next());

    // Splice: a short dip in speed and level once per loop pass.
    float splice_speed = 0.0f, splice_gain = 1.0f;
    if (m.splice > 0.01f) {
      splice_ph_ += 1.0f / (splice_period_ * sr_);
      if (splice_ph_ >= 1.0f) {
        splice_ph_ -= 1.0f;
        splice_env_ = 1.0f;
      }
      if (splice_env_ > 0.0f) {
        const float e = 0.5f - 0.5f * std::cos(kTwoPi * splice_env_);  // ~30 ms bump
        splice_speed = -0.8f * m.splice * e;
        splice_gain = 1.0f - 0.4f * m.splice * amount * e;
        splice_env_ -= 1.0f / (0.03f * sr_);
        if (splice_env_ < 0.0f) splice_env_ = 0.0f;
      }
    }

    // Belt slip: the capstan loses grip for a moment. Speed drops fast
    // (first 10% of the event), then the belt catches and it recovers.
    float slip = 0.0f;
    if (slip_left_ > 0) {
      const float x = 1.0f - float(slip_left_) / float(slip_len_);  // 0 -> 1
      slip = -slip_depth_ * (x < 0.1f ? x / 0.1f : std::exp(-(x - 0.1f) * 5.0f));
      --slip_left_;
    } else if (m.belt_slip_rate > 0.0f && rng_.Uni() < m.belt_slip_rate * amount / sr_) {
      slip_len_ = size_t((0.1f + 0.1f * rng_.Uni()) * sr_);
      slip_left_ = slip_len_;
      slip_depth_ = 1.5f * (0.4f + 0.6f * rng_.Uni());  // percent of speed at full knob
    }

    // Dropouts: random events (Poisson), each a smooth dip 15-90 ms long.
    float drop = 0.0f;
    if (drop_left_ > 0) {
      const float x = float(drop_left_) / float(drop_len_);
      drop = drop_depth_ * (0.5f - 0.5f * std::cos(kTwoPi * x));
      --drop_left_;
    } else if (m.dropout_rate > 0.0f && rng_.Uni() < m.dropout_rate * amount / sr_) {
      drop_len_ = size_t((0.015f + 0.075f * rng_.Uni()) * sr_);
      drop_left_ = drop_len_;
      drop_depth_ = m.dropout_depth * amount * (0.3f + 0.7f * rng_.Uni());
    }

    // Shared speed error, and the part felt only at the playback head.
    // Displacement for a speed error e at frequency f is e * fs / (2 pi f)
    // samples, so a local term gives the same pitch wobble as a shared one.
    const float periodic = reel + pinch + capstan;
    const float shared =
        (1.0f - m.local) * (wow + periodic) + drift + flutter + splice_speed + slip;
    const float sr2pi = sr_ / kTwoPi;
    const float local_disp =
        m.local * (m.wow * wow_local_.Next() * sr2pi / m.wow_hz +
                   pinch * sr2pi / (m.pinch_hz * sr) + capstan * sr2pi / (m.capstan_hz * sr)) +
        m.scrape * 2.0f * (scrape_lo_.Next() - scrape_hi_.Next()) * sr2pi / 200.0f;

    Out o;
    o.speed = pct * shared;
    o.local = pct * local_disp;
    o.gain = (1.0f - drop) * splice_gain;
    o.dull = Clamp(2.0f * drop + (1.0f - splice_gain), 0.0f, 1.0f);
    return o;
  }

 private:
  float sr_ = 48000.0f;
  MachineSpec spec_ = kTapeEcho;
  float speed_ratio_ = 1.0f, splice_period_ = 3.0f;
  SmoothNoise wow_, wow_local_, drift_, flutter_lo_, flutter_hi_, scrape_lo_, scrape_hi_,
      reel_rate_;
  Rotor reel_, pinch_, capstan_;
  Rng rng_;
  float splice_ph_ = 0.0f, splice_env_ = 0.0f;
  size_t slip_left_ = 0, slip_len_ = 1;
  float slip_depth_ = 0.0f;
  size_t drop_left_ = 0, drop_len_ = 1;
  float drop_depth_ = 0.0f;
};

}  // namespace fx::tape_echo

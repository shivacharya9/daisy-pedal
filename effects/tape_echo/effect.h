// Tape echo: a tape delay in the spirit of the Strymon El Capistan.
//
// A tape echo is a loop of tape running past a record head and, a short
// distance later, a playback head. Whatever is recorded comes back when
// that piece of tape reaches the playback head:
//
//     delay time = (distance between heads) / (tape speed)
//
// This effect models the machine rather than a delay line with effects on
// top. The pieces, in the order the sound meets them:
//
//   in -+---------------------------------------------(dry)----> + -> out
//       |                                                        ^
//       +-> + -> [record head: saturation] -> TAPE -> [playback] -+-> x Repeats volume
//           ^                                        |   level  |
//           |                                        v          + hiss, crackle
//           +------ x How many repeats <- [tape EQ] -+
//
// 1. Tape transport (the heart of it). We keep two circular buffers: the
//    audio written by the record head, and the tape speed at the moment it
//    was written. The playback head is NOT simply "N samples behind": it is
//    wherever the tape that has travelled one head-spacing since recording
//    now is. Each sample, the record head lays down v(now) of tape, so the
//    playback point must advance through exactly that much tape:
//        step = v(now) / v(when that bit was recorded)
//    That one line gives all the real tape behaviours for free:
//      - Turning the Time knob changes the motor speed (like the El
//        Capistan's fixed-head mode). The motor has inertia, so the speed
//        glides, and the repeats already on the tape bend in pitch.
//      - Wow and flutter shift pitch by the *difference* between the speed
//        at record time and at playback time. Slow wow mostly cancels on
//        short delays (both heads see the same slow drift) and is strong on
//        long ones; flutter whose period fits the delay time exactly
//        cancels. Real machines do this too.
//    The speed ripple itself comes from transport.h, which models the
//    moving parts of a worn machine (reels, motor, pinch roller, capstan,
//    random flutter, scrape, splice, belt slip, dropouts). Toggle 1 picks
//    the machine; Knob 4 how worn it is.
//
// 2. Tape EQ on every pass: 45 Hz high-pass (repeats thin out a little
//    each time), a head bump (+1 dB resonance whose pitch rises with
//    tape speed) and gap loss (treble roll-off, lower for older tape and
//    for slower tape). Repeats get darker and smaller as they recirculate.
//
// 3. Record head saturation (saturation.h): Toggle 3 picks clean / tape
//    (magnetic hysteresis) / lo-fi deck and vinyl; Knob 6 sets how hard.
//
// 4. Hiss and crackle (noise.h), on the repeats only. Toggle 2 picks the
//    hiss flavour, Knob 5 its level. The noise rides with the echoes: it
//    is scaled by Repeats volume, sounds while repeats are playing, and
//    fades ~0.3 s after the last one. The dry signal stays clean, and an
//    idle pedal is silent.
//
// Footswitch 1: tap tempo (quarter notes), and hold for infinite repeats
// (the repeats self-oscillate while held, like the El Capistan's tap hold).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>

#include "effects/tape_echo/noise.h"
#include "effects/tape_echo/saturation.h"
#include "effects/tape_echo/transport.h"
#include "fx/biquad.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/platform.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::tape_echo {

constexpr float kMinTime = 0.05f;      // knob range, seconds
constexpr float kMaxKnobTime = 1.5f;
constexpr float kMaxTapTime = 2.0f;    // tap tempo can go a little longer
// Room for the longest delay plus ~4% wow, at up to 96 kHz.
constexpr size_t kTapeSize = size_t(2.2f * 96000.0f);
static FX_SDRAM float g_tape[kTapeSize];   // audio on the tape
static FX_SDRAM float g_speed[kTapeSize];  // tape speed when each sample was recorded

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "tape_echo",
        "Tape echo modelled on a real transport: wow/flutter from the "
        "machine's moving parts, hiss, tape or lo-fi saturation.",
        {"Repeats volume (0 to 100%)", "How many repeats (1 to self-oscillation)",
         "Time (50 ms to 1.5 s, glides like a motor)", "Wow & flutter amount",
         "Hiss level", "Saturation amount"},
        {"Machine: up=worn tape echo mid=worn reel-to-reel down=worn cassette deck",
         "Hiss: up=reel tape mid=off down=cassette + hum",
         "Saturation: up=tape mid=off down=lo-fi deck / vinyl"},
        "Tap tempo; hold for infinite repeats",
        8.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    std::memset(g_tape, 0, sizeof(g_tape));  // SDRAM is garbage at boot
    size_ = std::min(kTapeSize, size_t(2.2f * sr_));

    const float t0 = MapExp(0.5f, kMinTime, kMaxKnobTime);
    log_v_target_ = log_v_ = -std::log(t0);
    v0_ = 1.0f / t0;
    for (size_t i = 0; i < size_; ++i) g_speed[i] = v0_;
    write_ = 0;
    read_ = double(size_) - double(t0) * sr_;  // one head-spacing behind
    tape_len_ = 1.0;

    transport_.Init(sr_);
    tap_.Init(sr_);
    tape_sat_.Init(sr_);
    lofi_sat_.Init(sr_);
    hiss_.Init(sr_);
    crackle_.Init(sr_);

    mix_.Init(sr_, 20.0f, 0.5f);
    feedback_.Init(sr_, 30.0f, 0.5f);
    wow_.Init(sr_, 50.0f, 0.0f);
    reel_gain_.Init(sr_, 40.0f, 0.0f);
    cas_gain_.Init(sr_, 40.0f, 0.0f);
    crackle_amt_.Init(sr_, 40.0f, 0.0f);
    sat_amt_.Init(sr_, 30.0f, 0.5f);
    // Three saturation paths crossfade (15 ms) when Toggle 3 moves, so
    // the flip doesn't click in the repeats.
    for (auto& w : sat_w_) w.Init(sr_, 15.0f, 0.0f);
    sat_w_[1].Snap(1.0f);  // start clean until SetControls() says otherwise
    gate_.Init(sr_, 100.0f, 0.0f);
    gate_hold_ = 0;
    gate_hold_len_ = size_t(0.3f * sr_);
    echo_env_ = 0.0f;
    held_samples_ = 0;
    held_ = false;
    first_controls_ = true;

    for (auto& b : eq_) b = Biquad{};
    eq_hz_ = 0.0f;
    dull_.Reset();
    dull_.SetCutoff(1500.0f, sr_);
    UpdateTapeEq(t0, kTapeEcho.bandwidth_hz);
  }

  void SetControls(const Controls& c) override {
    mix_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    // 0 = one repeat; ~0.93 = the loop reaches unity (at the head bump) and
    // starts to sing; 1 = past unity, held in check by saturation. The
    // ^1.4 curve spends more of the knob on the useful 2-10 repeats range.
    feedback_.SetTarget(held_ ? 1.06f : std::pow(c.knob[1], 1.4f));

    tap_.Tap(c.fs1_pressed, c.knob[2]);
    float time = MapExp(c.knob[2], kMinTime, kMaxKnobTime);
    if (tap_.Active()) time = Clamp(1.0f / tap_.RateHz(), kMinTime, kMaxTapTime);
    log_v_target_ = -std::log(time);  // speed = 1 / delay (head spacings per second)
    if (first_controls_) {
      // Power-up: start the motor at the knob's speed instead of gliding
      // there from a default, and refill the speed history to match.
      first_controls_ = false;
      log_v_ = log_v_target_;
      v0_ = std::exp(log_v_);
      for (size_t i = 0; i < size_; ++i) g_speed[i] = v0_;
      read_ = double(write_) - double(time) * sr_;
      if (read_ < 0) read_ += double(size_);
      tape_len_ = 1.0;
    }
    held_now_ = c.fs1_held;

    // Wow & flutter: squared-ish taper, because small amounts matter most.
    wow_.SetTarget(c.knob[3] * std::sqrt(c.knob[3]));
    switch (c.toggle[0]) {
      case Toggle::Up: spec_ = &kTapeEcho; break;
      case Toggle::Middle: spec_ = &kReelDeck; break;
      case Toggle::Down: spec_ = &kCassette; break;
    }

    // Hiss: off at 0, then -72 to -36 dBFS RMS.
    const float hiss = c.knob[4] <= 0.001f ? 0.0f : MapDb(c.knob[4], -72.0f, -36.0f);
    reel_gain_.SetTarget(c.toggle[1] == Toggle::Up ? hiss : 0.0f);
    cas_gain_.SetTarget(c.toggle[1] == Toggle::Down ? hiss : 0.0f);

    sat_amt_.SetTarget(c.knob[5]);
    const int sat = c.toggle[2] == Toggle::Up ? 0 : (c.toggle[2] == Toggle::Middle ? 1 : 2);
    for (int i = 0; i < 3; ++i) sat_w_[i].SetTarget(i == sat ? 1.0f : 0.0f);
    crackle_amt_.SetTarget(sat == 2 ? c.knob[5] * std::sqrt(c.knob[5]) : 0.0f);
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    tap_.Tick(n);
    // Infinite repeats only after the switch has been held 0.4 s, so an
    // ordinary tap doesn't nudge the feedback.
    held_samples_ = held_now_ ? held_samples_ + n : 0;
    held_ = held_samples_ > size_t(0.4f * sr_);
    if (held_) feedback_.SetTarget(1.06f);

    // Motor: the speed glides toward its target with inertia (one-pole on
    // log speed, ~0.25 s), and can't change faster than a real motor
    // (about a factor of 2.7 per second). This glide is what bends the
    // pitch of the repeats when you turn Time.
    const float dt = float(n) / sr_;
    const float step = Clamp((log_v_target_ - log_v_) * (1.0f - std::exp(-dt / 0.25f)),
                             -1.0f * dt, 1.0f * dt);
    log_v_ += step;
    v0_ = std::exp(log_v_);
    const float delay_s = 1.0f / v0_;
    // Rotating parts spin faster with faster tape (sqrt: our speed range is
    // far wider than any real machine's, so keep their rates plausible).
    const float speed_ratio = Clamp(std::sqrt(0.35f * v0_), 0.5f, 2.0f);
    transport_.Set(*spec_, speed_ratio, delay_s, n);
    gate_hold_len_ = size_t((0.3f + 1.2f * delay_s) * sr_);
    UpdateTapeEq(delay_s, transport_.Spec().bandwidth_hz);

    const double size = double(size_);
    for (size_t i = 0; i < n; ++i) {
      const float dry = 0.5f * (in_l[i] + in_r[i]);
      const Transport::Out tr = transport_.Next(wow_.Next());

      // --- tape transport -------------------------------------------------
      const float v = v0_ * (1.0f + tr.speed);
      g_speed[write_] = v;
      const float v_rec = SpeedAt(read_);
      double adv = double(v) / double(v_rec);
      // Book-keeping correction: tape_len_ tracks how much tape sits between
      // the heads (target: exactly one head spacing). Nudge toward it so
      // rounding can never make the delay drift.
      adv *= 1.0 + 0.05 * (tape_len_ - 1.0);
      adv = std::clamp(adv, 0.05, 8.0);
      const float v_mid = SpeedAt(read_ + 0.5 * adv);
      tape_len_ += (double(v) - adv * double(v_mid)) / double(sr_);
      read_ += adv;
      if (read_ >= size) read_ -= size;
      // Keep the playback head safely behind the record head.
      double lag = double(write_) - read_;
      if (lag < 0) lag += size;
      if (lag < 8.0) read_ = double(write_) - 8.0 + (write_ < 8 ? size : 0.0);
      if (lag > size - 8.0) read_ = double(write_) + 8.0 - (write_ + 8 >= size_ ? size : 0.0);

      // --- playback head --------------------------------------------------
      double pos = read_ - double(tr.local);
      if (pos < 0) pos += size;
      if (pos >= size) pos -= size;
      float echo = ReadTape(pos) * tr.gain;
      // Tape EQ, then dropouts also take treble away.
      for (auto& b : eq_) echo = b.Process(echo);
      const float dulled = dull_.Process(echo);
      echo += tr.dull * (dulled - echo);
      echo = FlushDenormal(echo);

      // --- record head ----------------------------------------------------
      const float rec_in = dry + feedback_.Next() * echo;
      const float amt = sat_amt_.Next();
      const float w_tape = sat_w_[0].Next(), w_clean = sat_w_[1].Next(),
                  w_lofi = sat_w_[2].Next();
      float rec = w_clean * rec_in;
      if (w_tape > 1e-4f) rec += w_tape * tape_sat_.Process(rec_in, amt);
      if (w_lofi > 1e-4f) rec += w_lofi * lofi_sat_.Process(rec_in, amt);
      // Safety net in the loop: transparent below 0.8. With saturation off
      // this is what holds a self-oscillating loop at a sane level.
      g_tape[write_] = FlushDenormal(SoftLimit(rec, 0.8f));
      if (++write_ >= size_) write_ = 0;

      // --- hiss and crackle, on the repeats only -------------------------
      // The noise belongs to the echo, not the dry signal: it plays while
      // repeats are sounding, is scaled by Repeats volume with them, and
      // fades ~0.3 s after the last audible repeat. The hold bridges the
      // silent gap between one repeat and the next, so the hiss doesn't
      // chop on and off with each echo.
      const float ae = std::fabs(echo);
      echo_env_ += 0.002f * (ae - echo_env_);
      if (ae > 1e-3f) gate_hold_ = gate_hold_len_;
      else if (gate_hold_ > 0) --gate_hold_;
      gate_.SetTarget(gate_hold_ > 0 ? 1.0f : 0.0f);
      const float gate = gate_.Next();
      float noise = hiss_.Next(reel_gain_.Next() * gate, cas_gain_.Next() * gate, echo_env_);
      noise += gate * crackle_.Next(crackle_amt_.Next() * gate);

      // Loudness makeup for saturated repeats: only on what you hear, never
      // on what feeds back (that would make the loop gain > 1).
      const float makeup = w_clean + w_tape * TapeSaturation::OutputMakeup(amt) +
                           w_lofi * LofiSaturation::OutputMakeup(amt);
      const float wet = mix_.Next() * (makeup * echo + noise);
      out_l[i] = SoftLimit(in_l[i] + wet);
      out_r[i] = SoftLimit(in_r[i] + wet);
    }
  }

  // For tests: current delay time implied by the motor speed.
  float DelaySeconds() const { return 1.0f / v0_; }

 private:
  float SpeedAt(double pos) const {
    if (pos >= double(size_)) pos -= double(size_);
    const size_t i0 = size_t(pos);
    const size_t i1 = i0 + 1 >= size_ ? 0 : i0 + 1;
    const float f = float(pos - double(i0));
    return g_speed[i0] + f * (g_speed[i1] - g_speed[i0]);
  }

  // 4-point Hermite interpolation: smoother than linear when the playback
  // point slides around (wow), so fast flutter doesn't turn into grit.
  float ReadTape(double pos) const {
    const size_t i1 = size_t(pos);
    const float t = float(pos - double(i1));
    const size_t i0 = i1 == 0 ? size_ - 1 : i1 - 1;
    const size_t i2 = i1 + 1 >= size_ ? i1 + 1 - size_ : i1 + 1;
    const size_t i3 = i2 + 1 >= size_ ? i2 + 1 - size_ : i2 + 1;
    const float y0 = g_tape[i0], y1 = g_tape[i1], y2 = g_tape[i2], y3 = g_tape[i3];
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
  }

  // Tape EQ depends on tape speed. Gap loss: the playback head can't read
  // wavelengths shorter than its gap, and wavelength = speed / frequency,
  // so slower tape loses treble at a lower frequency. The head bump (a
  // low resonance from the head's size) moves the same way. Our speed
  // range is huge (30:1), so both follow speed only gently.
  void UpdateTapeEq(float delay_s, float bandwidth_hz) {
    const float rel = Clamp(0.35f / delay_s, 0.15f, 6.0f);
    const float lp = Clamp(bandwidth_hz * std::pow(rel, 0.25f), 2500.0f, 0.42f * sr_);
    if (std::fabs(lp - eq_hz_) < 0.003f * eq_hz_) return;  // no audible change
    eq_hz_ = lp;
    const float bump = Clamp(90.0f * std::pow(rel, 0.3f), 50.0f, 180.0f);
    SetKeepState(eq_[0], Biquad::kHighPass, 45.0, 0.0, 0.6);
    SetKeepState(eq_[1], Biquad::kPeak, bump, 1.0, 1.2);
    SetKeepState(eq_[2], Biquad::kLowPass, lp, 0.0, 0.6);
  }
  void SetKeepState(Biquad& b, Biquad::Type t, double f, double db, double q) {
    const float z1 = b.z1, z2 = b.z2;
    b.Set(t, f, db, q, sr_);
    b.z1 = z1;
    b.z2 = z2;
  }

  float sr_ = 48000.0f;
  size_t size_ = kTapeSize;
  size_t write_ = 0;
  double read_ = 0.0;      // playback head position (buffer index, fractional)
  double tape_len_ = 1.0;  // tape between the heads, in head spacings
  float log_v_ = 0.0f, log_v_target_ = 0.0f, v0_ = 1.0f;

  const MachineSpec* spec_ = &kTapeEcho;
  Transport transport_;
  TapTempo tap_;
  TapeSaturation tape_sat_;
  LofiSaturation lofi_sat_;
  Hiss hiss_;
  Crackle crackle_;
  Biquad eq_[3];
  float eq_hz_ = 0.0f;
  OnePoleLowpass dull_;

  Smoothed mix_, feedback_, wow_, reel_gain_, cas_gain_, crackle_amt_, sat_amt_, gate_;
  Smoothed sat_w_[3];
  size_t gate_hold_ = 0, gate_hold_len_ = 0;
  float echo_env_ = 0.0f;
  bool held_now_ = false, held_ = false, first_controls_ = true;
  size_t held_samples_ = 0;
};

}  // namespace fx::tape_echo

// pulse_wah: a tempo-synced filter pulse and an auto-wah, after the Roger
// Linn AdrenaLinn sounds on John Mayer's "I Don't Trust Myself (With Loving
// You)". README.md has the sources, the measurements and the settings.
//
// THE IDEA: ONE FILTER, TWO THINGS TO MOVE IT
// Everything here is a resonant low-pass filter whose cutoff keeps moving.
// Below the cutoff you hear the guitar, above it nothing, and right at it
// a small boost (resonance) that your ear follows as it slides: "wow".
// What makes the two sounds different is only WHO moves the cutoff:
//   - Pulse (the opening chords): a slow sine wave, an LFO, locked to the
//     song's tempo, one cycle per 1/8 note. Each chord opens and closes
//     like a mouth, in time with the drums, however you pick.
//   - Auto-wah (the melody): your picking. An "envelope follower" measures
//     how loud the guitar is, moment to moment, and that level pushes the
//     cutoff up. Dig in and it opens; let the note fade and it closes.
//
// WHY A 4-POLE LADDER
// Roger Linn's settings for the song use the AdrenaLinn's "4PO" mode, the
// Moog-style filter. A "pole" is one simple RC-type low-pass, which removes
// 6 dB per octave above its cutoff. Four in a row remove 24 dB per octave,
// so when the cutoff drops the brightness really goes away: that is what
// turns a chord into a soft synth-like thump. (A wah pedal is a band-pass:
// it also removes the lows, and sounds nasal instead.) Resonance comes from
// feeding the output back to the input, inverted: at the cutoff the four
// poles together have turned the wave by 180 degrees, so there, and only
// there, the feedback arrives in step and adds up.
//
// ZERO-DELAY FEEDBACK. In software, "feed the output back" has a problem:
// the output isn't known until the input has been processed. Using the
// previous output instead adds a sample of delay, which detunes the
// resonance and can blow up while the cutoff moves. But each pole is a
// linear equation, so the loop can be solved with algebra for the value it
// must have (see Ladder below). It stays stable however fast we sweep.
//
// LOCKING THE PULSE TO YOU. On the record the guitar follows a drum machine
// and so does the pedal. Alone, your picking and the LFO would slowly drift
// apart until chords land while the filter is closed. So when a pick lands
// near the start of a pulse, the pulse shifts part of the way towards it.
// Picks far from a pulse start (off-beats) are ignored.
//
//  in -> 4-pole filter -> (amp + speaker model) -> level -> limiter -> out
//            ^ cutoff = Knob 3 + LFO x Knob 2 and/or picking
//              (in octaves, because ears hear frequency ratios)
#pragma once
#include <cmath>
#include <cstddef>
#include <initializer_list>

#include "fx/biquad.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::pulse_wah {

// Four one-pole low-passes in a feedback loop, solved without delay.
//
// One trapezoidal pole with input x: y = G x + S, where G = g / (1 + g),
// S = s / (1 + g), g = tan(pi fc / fs) and s is the pole's memory. Chain
// four and the output is y4 = G^4 u + Sum, with Sum made only of memories.
// The loop says u = x - k y4. Put one in the other and solve:
//   u = (x - k Sum) / (1 + k G^4)
class Ladder {
 public:
  void Reset() { s_[0] = s_[1] = s_[2] = s_[3] = 0.0f; }

  // k = feedback, 0 (none) to 4 (where a real ladder starts to whistle).
  float Process(float x, float hz, float k, float sr) {
    // tan(w), by a rational approximation good to 0.1% below 0.4 sr.
    const float w = kPi * hz / sr, w2 = w * w;
    const float g = w * (1.0f + w2 * (-0.0952f + w2 * 0.00163f)) /
                    (1.0f + w2 * (-0.4286f + w2 * 0.0179f));
    const float r = 1.0f / (1.0f + g), G = g * r;
    const float sum = r * (G * (G * (G * s_[0] + s_[1]) + s_[2]) + s_[3]);
    float u = (x - k * sum) / (1.0f + k * G * G * G * G);
    // Transistors in a real ladder saturate; so does this. It leaves normal
    // levels alone and rounds off resonance peaks instead of letting them
    // jump out of the speaker.
    u = 2.0f * FastTanh(0.5f * u);
    for (float& s : s_) {
      const float v = (u - s) * G;
      u = v + s;
      s = FlushDenormal(u + v);
    }
    return u;
  }

 private:
  float s_[4] = {};
};

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "pulse_wah",
        "Tempo-synced filter pulse and auto-wah, after the AdrenaLinn sounds on "
        "\"I Don't Trust Myself\".",
        {"Tempo (42 to 168 BPM, 84 at noon)",
         "Depth (pulse: +/-2 octaves, auto-wah: 4 octaves)",
         "Filter frequency (80 Hz to 5 kHz)", "Resonance",
         "Touch: how easily picking opens the filter (auto-wah, pulse + touch)",
         "Level (-18 to +18 dB)"},
        {"Mode: up=pulse mid=auto-wah down=pulse + touch",
         "Speed: up=1/4 or slow wah mid=1/8 or medium wah down=1/16 or quick wah",
         "Amp: up=off (use your own amp) mid=clean Bassman-style down=pushed"},
        "Tap tempo (1/4 notes); also puts the pulse on the beat",
        0.8f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    tap_.Init(sr_);
    ladder_.Reset();
    beat_ = 0.0f;
    nudge_ = 0.0f;
    nudge_a_ = OnePole(12.0f);
    env_ = fast_ = slow_ = 0.0f;
    fast_att_ = OnePole(0.5f);
    fast_rel_ = OnePole(40.0f);
    slow_a_ = OnePole(30.0f);
    since_pick_ = 1e9f;
    oct_ = 3.0f;
    oct_a_ = OnePole(3.0f);
    depth_.Init(sr_, 20.0f, 0.5f);
    // Slower than the rest: a 6-octave jump of a resonant filter in 20 ms
    // is a loud "zip" of its own.
    freq_.Init(sr_, 60.0f, 0.5f);
    reso_.Init(sr_, 20.0f, 0.5f);
    touch_.Init(sr_, 20.0f, 6.0f);
    level_.Init(sr_, 20.0f, 1.0f);
    pulse_mix_.Init(sr_, 15.0f, 1.0f);
    wah_mix_.Init(sr_, 15.0f, 0.0f);
    amp_mix_.Init(sr_, 15.0f, 0.0f);
    drive_.Init(sr_, 15.0f, kCleanDrive);

    // The song's amp settings are bass 11, mid 0, treble 87 (of 99): a
    // scooped, bright amp, which gives a dark filtered guitar back some
    // edge. Half goes before the distortion, half is the speaker.
    static const EqStage kPre[] = {{Biquad::kHighPass, 70.0f, 0, 0.7f},
                                   {Biquad::kPeak, 450.0f, -4.0f, 0.6f},
                                   {Biquad::kHighShelf, 1800.0f, 5.0f, 0.7f}};
    // A guitar speaker: nothing below 80 Hz, a bump at 2-3 kHz, then a
    // steep fall. Without it an amp model sounds like a wasp.
    static const EqStage kCab[] = {{Biquad::kHighPass, 80.0f, 0, 0.8f},
                                   {Biquad::kPeak, 2500.0f, 4.0f, 0.9f},
                                   {Biquad::kLowPass, 4800.0f, 0, 0.8f},
                                   {Biquad::kLowPass, 5500.0f, 0, 0.6f}};
    pre_.Set(kPre, 3, sr_);
    cab_.Set(kCab, 4, sr_);
    pre_.Reset();
    cab_.Reset();
    dc_ = DcBlocker();
    dc_.Init(sr_);
    speed_ = -1;
    first_ = true;
  }

  void SetControls(const Controls& c) override {
    tap_.Tap(c.fs1_pressed, c.knob[0]);
    // 84 BPM, the song's tempo, sits at noon.
    beats_per_sample_ = (tap_.Active() ? tap_.RateHz() : MapExp(c.knob[0], 42.0f, 168.0f) / 60.0f) / sr_;
    // A tap IS the beat: move the pulse there, whichever way is shorter.
    if (c.fs1_pressed) nudge_ = beat_ > 0.5f ? 1.0f - beat_ : -beat_;

    depth_.SetTarget(c.knob[1]);
    freq_.SetTarget(6.0f * c.knob[2]);  // octaves above 80 Hz
    // Up to 3.6 of the 4 at which it would whistle by itself. The curve
    // gives the gentle settings (the song's are gentle) most of the knob.
    reso_.SetTarget(3.6f * c.knob[3] * std::sqrt(c.knob[3]));
    touch_.SetTarget(MapExp(c.knob[4], 1.2f, 30.0f));
    level_.SetTarget(MapDb(c.knob[5], -18.0f, 18.0f));

    const Toggle mode = c.toggle[0];
    pulse_mix_.SetTarget(mode == Toggle::Middle ? 0.0f : 1.0f);
    wah_mix_.SetTarget(mode == Toggle::Up ? 0.0f : mode == Toggle::Middle ? 1.0f : 0.5f);

    const int speed = int(c.toggle[1]);
    if (speed != speed_) {
      speed_ = speed;
      static constexpr float kPulses[3] = {1.0f, 2.0f, 4.0f};  // per beat
      static constexpr float kAttackMs[3] = {45.0f, 12.0f, 3.0f};
      static constexpr float kReleaseMs[3] = {320.0f, 180.0f, 100.0f};
      pulses_ = kPulses[speed];
      env_att_ = OnePole(kAttackMs[speed]);
      env_rel_ = OnePole(kReleaseMs[speed]);
    }
    amp_mix_.SetTarget(c.toggle[2] == Toggle::Up ? 0.0f : 1.0f);
    drive_.SetTarget(c.toggle[2] == Toggle::Down ? kPushedDrive : kCleanDrive);

    if (first_) {
      first_ = false;
      for (Smoothed* s : {&depth_, &freq_, &reso_, &touch_, &level_, &pulse_mix_, &wah_mix_,
                          &amp_mix_, &drive_})
        s->Snap(s->Target());
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    tap_.Tick(n);
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      const float ax = std::fabs(x);

      // --- Envelope follower: fast up, slow down ---
      env_ += (ax > env_ ? env_att_ : env_rel_) * (ax - env_);
      // Level to filter opening, 0..1. The curve flattens out, so a hard
      // pick opens the filter fully but never flings it past the top.
      const float open = 1.0f - FastExp2(-1.4427f * touch_.Next() * env_);

      // --- Tempo clock, and the pick lock ---
      FollowPicks(ax);
      const float step = nudge_a_ * nudge_;
      nudge_ -= step;
      beat_ += beats_per_sample_ + step;
      beat_ -= std::floor(beat_);
      // On the record each chord is brightest about 0.42 of the way into
      // its 1/8 note and darkest just before the next one, so the sine is
      // shifted to peak there (0.42 - 0.25 = 0.17 of a cycle late).
      const float lfo = Sine(beat_ * pulses_ - 0.17f);

      // --- Cutoff, in octaves above 80 Hz ---
      const float depth = depth_.Next(), wah = wah_mix_.Next();
      // Pulse + touch uses half of the wah's range at any Depth, so picking
      // decides how wide the pulse opens.
      const float pulse_mix = pulse_mix_.Next();
      const float wah_depth = 4.0f * wah * (depth + pulse_mix * (1.0f - depth));
      const float freq = freq_.Next();
      const float target = freq + 2.0f * depth * pulse_mix * lfo + wah_depth * open;
      // 3 ms of smoothing keeps note onsets and toggle flips from clicking.
      oct_ += oct_a_ * (target - oct_);
      const float hz = Clamp(80.0f * FastExp2(oct_), 40.0f, 9000.0f);

      // --- Filter ---
      const float k = reso_.Next();
      float y = ladder_.Process(x, hz, k, sr_);
      // A ladder loses bass as resonance goes up (its gain below the cutoff
      // is 1 / (1 + k)): give most of it back.
      y *= kFilterMakeup * (1.0f + 0.7f * k);
      // With Knob 3 below noon most of the guitar is above the cutoff and
      // the sound gets quiet as well as dark: add 3 dB per octave down. It
      // follows the knob, not the moving cutoff, so the pulse stays.
      y *= FastExp2(0.5f * Clamp(3.0f - freq, 0.0f, 3.0f));

      // --- Amp ---
      const float drive = drive_.Next(), mix = amp_mix_.Next();
      float a = drive * pre_.Process(y);
      // Off-centre tanh: the two halves of the wave clip differently, as in
      // a single tube, which adds the warm 2nd harmonic. Subtracting the
      // offset's own value keeps silence silent.
      a = FastTanh(a + kBias) - kBiasOut;
      // Undo most of the drive's gain so the toggle changes tone, not
      // volume (compared by RMS).
      a = cab_.Process(dc_.Process(a)) * kAmpLevel * AmpGain(drive);
      y += mix * (a - y);

      out_l[i] = out_r[i] = SoftLimit(level_.Next() * y);
    }
  }

  // LED 1 blinks on the beat.
  float Led1(bool) const override { return beat_ < 0.15f ? 1.0f : 0.0f; }

  // For tests: the current cutoff, and the clock's place in the beat.
  float CutoffHz() const { return 80.0f * FastExp2(oct_); }
  float BeatPhase() const { return beat_; }

 private:
  static constexpr float kFilterMakeup = 1.4f;
  static constexpr float kCleanDrive = 1.5f, kPushedDrive = 8.0f;
  static constexpr float kBias = 0.2f, kBiasOut = 0.197376f;  // ~tanh(0.2)
  static constexpr float kAmpLevel = 0.9f;

  float OnePole(float ms) const { return 1.0f - std::exp(-1.0f / (0.001f * ms * sr_)); }
  static float AmpGain(float drive) { return 1.0f / (0.55f + 0.3f * drive); }

  // sin(2 pi t) for any t, by a parabola with one correction step: within
  // 0.1%, and no library call.
  static float Sine(float t) {
    t -= std::floor(t + 0.5f);  // -0.5 .. 0.5
    const float y = t * (8.0f - 16.0f * std::fabs(t));
    return y * (0.775f + 0.225f * std::fabs(y));
  }

  // Spot a pick (the fast level jumps well above the recent average) and,
  // if it's near a pulse start, pull the clock towards it.
  void FollowPicks(float ax) {
    fast_ += (ax > fast_ ? fast_att_ : fast_rel_) * (ax - fast_);
    slow_ += slow_a_ * (fast_ - slow_);
    since_pick_ += 1.0f;
    if (fast_ > 0.01f && fast_ > 1.7f * slow_ && since_pick_ > 0.09f * sr_) {
      since_pick_ = 0.0f;
      const float p = beat_ * pulses_;
      const float late = p - std::floor(p + 0.5f);  // in pulses, -0.5..0.5
      if (std::fabs(late) < 0.25f) nudge_ = -0.5f * late / pulses_;
    }
  }

  float sr_ = 48000.0f;
  TapTempo tap_;
  Ladder ladder_;
  EqChain pre_, cab_;
  DcBlocker dc_;
  float beat_ = 0.0f;               // 0..1 through the current 1/4 note
  float beats_per_sample_ = 0.0f;
  float pulses_ = 2.0f;             // filter pulses per 1/4 note
  float nudge_ = 0.0f, nudge_a_ = 0.0f;  // clock correction still to apply
  float env_ = 0.0f, env_att_ = 0.0f, env_rel_ = 0.0f;
  float fast_ = 0.0f, slow_ = 0.0f, fast_att_ = 0.0f, fast_rel_ = 0.0f, slow_a_ = 0.0f;
  float since_pick_ = 1e9f;
  float oct_ = 3.0f, oct_a_ = 0.0f;
  Smoothed depth_, freq_, reso_, touch_, level_, pulse_mix_, wah_mix_, amp_mix_, drive_;
  int speed_ = -1;
  bool first_ = true;
};

}  // namespace fx::pulse_wah

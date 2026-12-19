// synth: a polyphonic guitar synthesizer. Every note of a chord becomes a
// sawtooth, square or pulse wave, an octave up, down or at pitch, through a
// resonant filter that the picking opens. Hold Footswitch 1 to freeze the
// chord as a pad. README.md has the controls and the measurements.
//
// WHY THIS IS NOT A NORMAL SYNTH
// A keyboard synth knows which notes are held: one oscillator per key. A
// guitar synth has to find the notes in the audio first. For one note at a
// time that is "pitch tracking" (measure the period, drive an oscillator),
// which is how most mono guitar synths work. For chords you would need to
// separate the notes, which is hard (it's why the Roland GR systems use a
// pickup with one output per string). We skip that problem entirely, with
// the same filter bank that makes the octave pedal polyphonic.
//
// THE IDEA: RESYNTHESIZE EVERY PARTIAL AS A WAVEFORM
// 1. 80 narrow complex band-pass filters (the Terrarium poly octave's bank,
//    60 Hz to 1.7 kHz at an 8 kHz rate; dev/octave/octave_terrarium
//    explains it from scratch). Each band's output y = |y| e^{i phi} is
//    roughly one partial of one note as a rotating arrow: |y| is its level,
//    phi its phase.
// 2. A partial usually spills into 2-3 neighbouring bands. We keep the band
//    that has it most: each band is weighted by m^4 / (sum of m^4 over it
//    and its two neighbours), m = |y|. This is a "soft peak pick": a band
//    at a clear peak gets ~1, its neighbours ~0, and when a partial sits
//    between two bands they share it smoothly (a hard pick would flicker
//    between them and click).
// 3. Turn each kept partial into a whole waveform. The unit arrow u = y/|y|
//    raised to the k-th power turns k times as fast: it is the k-th harmonic
//    of that partial, phase-locked to it. A sawtooth is the sum of
//    sin(k phi) / k, so  saw = sum_k Im(u^k) / k.  A square uses odd k
//    only, a 25% pulse weights k by |sin(pi k / 4)|. Each harmonic is made
//    only if it stays below 3.4 kHz: this is "band-limited" synthesis, so
//    there is no aliasing at all, which naive waveforms at an 8 kHz rate
//    would be full of.
// 4. Octaves come free: u^2 is the partial an octave up, and the square
//    root of u (with the Terrarium's sign tracking) an octave down; we then
//    build the waveform on that arrow instead.
// Why this works for chords: every band only ever works on its own arrow,
// so no product between two notes is ever formed. A distortion pedal on a
// chord makes sum and difference tones (intermodulation: the mud you hear
// when you fuzz a full chord); this cannot. Each note's partials become
// waveforms whose harmonics are all multiples of that note's pitch.
//
// The harmonics of a note's upper partials land on the same frequencies as
// the harmonics of its fundamental, with phases that drift slowly (a real
// string's partials are not exactly harmonic). That gives the sound a slow
// internal shimmer, a bit like two detuned oscillators.
//
// PHASE ALIGNMENT. Each band adds its own filter phase to the partial, and
// the k-th harmonic multiplies that phase by k, so the 2-3 bands sharing a
// partial would make harmonics that partly cancel. As in the octave's fast
// up (core/fx/terrarium_up.h), each band measures its partial's frequency
// (the turn per sample, y[n] conj(y[n-1]), averaged) and undoes its filter
// phase at that frequency before the harmonics are made.
//
// WHAT MAKES IT SOUND LIKE A SYNTH AND NOT A GUITAR
//   - Sustain: the loudness follows the input's envelope compressed 4:1,
//     so a note that decays 24 dB drops only 6 dB in the synth. (The bands
//     only set the balance between partials; see LEVEL in SynthStep: this
//     is also what makes notes start in ~10 ms instead of fading in over
//     the narrow bands' 20-60 ms ring-up.) A gate closes it below about
//     -63 dBFS so the lifted noise floor never sounds.
//   - Attack (Knob 6): a slow swell, re-triggered on every pick. The swell
//     gain is slow / fast, two envelope followers of the input: "fast"
//     jumps on each pick, "slow" catches up at the attack time (and falls
//     immediately). Each new pick makes fast > slow, so the gain dips and
//     swells again, even while the previous note still rings.
//   - The filter (a resonant state-variable filter at 48 kHz) and its
//     envelope (Knob 5): each pick opens the cutoff, which then closes as
//     the note decays. That "quack" or "bwow" is the classic guitar-synth
//     sound, and it's the main tone control.
//
// FREEZE (Footswitch 1, hold). On press each band's level and frequency
// are captured; from then on its arrow keeps turning at that frequency at
// a fixed level, so the chord holds as a pad until you let go (a 30 ms fade
// in, 300 ms fade out). You can play over it: the live synth keeps going,
// and the filter keeps following your picking.
//
//  in -+-------------------------------------------------------- x dry ---> + -> limit -> out
//      +-> 48k -> 8k -> 80 bands -> peak weights -> waveforms -+             ^
//      |                (octave)    (freeze)                   +-> x level, gate, swell
//      +-> envelopes ------------------------------------------+   -> 48k -> filter
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/resample6.h"
#include "fx/smooth.h"
#include "fx/stft_octave.h"  // FastSinCos, FastAtan2
#include "fx/upsample6_wide.h"

namespace fx::synth {

constexpr int kBands = 80;
constexpr int kMaxHarmonics = 16;
// Highest harmonic made: the wide interpolator is flat to 3.2 kHz and the
// 8 kHz rate's limit is 4 kHz.
constexpr float kTopHz = 3400.0f;
// Synth makeup gain: at Knob 2 noon (x1) the synth's RMS on Shiv's
// recording sits near the dry guitar's (measured, see README).
constexpr float kMakeup = 0.5f;  // (the level stage peaks at 1.2)

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "synth",
        "Polyphonic guitar synth: every note becomes a saw/square/pulse wave through an "
        "envelope filter; hold FS1 to freeze a pad.",
        {"Dry level (0 to 100%)", "Synth level (0 to 200%, unity at noon)",
         "Filter cutoff (80 Hz to 6 kHz)", "Filter resonance (Q 0.5 to 10)",
         "Filter envelope: how far picking sweeps the cutoff (0 to 4 octaves)",
         "Attack: swell time on each pick (instant to 1.5 s)"},
        {"Waveform: up=saw mid=square down=25% pulse",
         "Octave: up=one octave up mid=at pitch down=one octave down",
         "Filter: up=low-pass, picking opens it mid=band-pass, picking opens it "
         "down=low-pass, picking closes it"},
        "Hold: freeze the chord as a pad",
        0.6f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / Resample6::kFactor;
    for (int n = 0; n < kBands; ++n) {
      bands_[n].Design(CenterHz(n), fs_, BandwidthHz(n));
      center_hz_[n] = CenterHz(n);
    }
    rs_.Reset();
    wide_.Reset();
    wide_phase_ = 0;
    // Frequency average for the phase alignment: 32 ms. (The octave's fast
    // up found 64 ms cleaner than 2-32 ms on chords; 32 ms follows a new
    // note sooner, and a misaligned band only matters while it's loud.)
    freq_a_ = OnePole(4.0f, fs_);
    env_fast_ = env_slow_ = env_filter_ = 0.0f;
    fast_att_ = OnePole(1.0f, fs_);
    fast_rel_ = OnePole(60.0f, fs_);
    filter_att_ = OnePole(3.0f, fs_);
    filter_rel_ = OnePole(120.0f, fs_);
    gate_ = 0.0f;
    gate_a_ = OnePole(2.0f, fs_);
    freeze_mix_ = 0.0f;
    freeze_in_ = OnePole(30.0f, fs_);
    freeze_out_ = OnePole(300.0f, fs_);
    frozen_ = false;
    ic1_ = ic2_ = 0.0f;
    cutoff_oct_ = 0.0f;
    dry_.Init(sr_, 20.0f, 0.5f);
    level_.Init(sr_, 20.0f, 1.0f);
    cutoff_.Init(fs_, 30.0f, 0.5f);
    reso_.Init(fs_, 30.0f, 0.5f);
    env_amt_.Init(fs_, 30.0f, 0.5f);
    attack_.Init(fs_, 30.0f, 0.5f);
    wave_ = octave_ = filter_mode_ = -1;
    first_controls_ = true;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(c.knob[0]);
    level_.SetTarget(2.0f * c.knob[1]);
    cutoff_.SetTarget(c.knob[2]);
    reso_.SetTarget(c.knob[3]);
    env_amt_.SetTarget(c.knob[4]);
    attack_.SetTarget(c.knob[5]);
    const int wave = int(c.toggle[0]);
    if (wave != wave_) {
      wave_ = wave;
      SetWaveform(wave);
    }
    const int octave = int(c.toggle[1]);
    if (octave != octave_) {
      octave_ = octave;
      static constexpr float kScale[3] = {2.0f, 1.0f, 0.5f};
      for (int n = 0; n < kBands; ++n) {
        const int k = int(kTopHz / (kScale[octave] * center_hz_[n]));
        num_harmonics_[n] = k < kMaxHarmonics ? k : kMaxHarmonics;
      }
    }
    filter_mode_ = int(c.toggle[2]);
    freeze_request_ = c.fs1_held;
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      level_.Snap(level_.Target());
      cutoff_.Snap(cutoff_.Target());
      reso_.Snap(reso_.Target());
      env_amt_.Snap(env_amt_.Target());
      attack_.Snap(attack_.Target());
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      // Read this slot of the wide interpolator before a new 8 kHz sample
      // can arrive (as in effects/octave).
      float wet = wide_.Output(wide_phase_);
      if (rs_.PushInput(x)) {
        wide_.Push(SynthStep(rs_.Low()));
        rs_.PushOutput(0.0f);  // keeps Resample6's phase; its output is unused
        wide_phase_ = 0;
      } else if (wide_phase_ < 5) {
        ++wide_phase_;
      }
      wet = Filter(level_.Next() * wet);
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
    }
  }

  static float CenterHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float BandwidthHz(int n) {
    const float a = CenterHz(n + 1) - CenterHz(n), b = CenterHz(n) - CenterHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }

 private:
  static float OnePole(float ms, float fs) { return 1.0f - std::exp(-1.0f / (0.001f * ms * fs)); }

  // One band: the Terrarium's complex 2-pole band-pass, plus what the
  // synth needs: the frequency estimate, the phase correction, the
  // octave-down sign, and the frozen arrow.
  struct Band {
    float d0 = 0.0f;
    Complex d1, d2, c1, c2;  // filter coefficients
    Complex s1, s2, y;       // filter state, output
    Complex turn;            // averaged y[n] conj(y[n-1]): the frequency
    Complex rot = {1.0f, 0.0f};  // undoes the filter's phase at that frequency
    Complex prev_yc;
    float half_sign = 1.0f;  // octave-down sign tracking
    float mag = 0.0f;
    // Freeze: a unit arrow turning by a fixed step each sample, and a level.
    Complex frz_v = {1.0f, 0.0f}, frz_step = {1.0f, 0.0f};
    float frz_amp = 0.0f;

    // Unit-length phase of the band's response at w (rad/sample).
    Complex Phase(float w) const {
      float sw, cw;
      stft_octave::FastSinCos(w, sw, cw);
      const Complex e1 = {cw, -sw}, e2 = {cw * cw - sw * sw, -2.0f * sw * cw};
      const Complex num = Complex{d0, 0.0f} + d1 * e1 + d2 * e2;
      const Complex den = Complex{1.0f, 0.0f} + c1 * e1 + c2 * e2;
      const Complex h = num * Conj(den);
      const float m2 = Norm2(h);
      return m2 > 1e-30f ? (1.0f / std::sqrt(m2)) * h : Complex{1.0f, 0.0f};
    }

    // Audio EQ Cookbook low-pass (Q = 1/sqrt 2) with cutoff bw/2, with every
    // z^-1 replaced by e^(iw1) z^-1: it slides up to the centre and becomes
    // one-sided (complex). Same as core/fx/terrarium_up.h.
    void Design(float center, float fs, float bw) {
      const double pi = 3.14159265358979323846;
      const double w0 = pi * bw / fs, cw = std::cos(w0), sw = std::sin(w0);
      const double a0 = 1.0 + std::sqrt(2.0) * sw / 2.0;
      const double g = (1.0 - cw) / (2.0 * a0);
      const double w1 = 2.0 * pi * center / fs;
      const double e1r = std::cos(w1), e1i = std::sin(w1);
      const double e2r = std::cos(2 * w1), e2i = std::sin(2 * w1);
      d0 = float(g);
      d1 = {float(e1r * 2 * g), float(e1i * 2 * g)};
      d2 = {float(e2r * g), float(e2i * g)};
      const double k1 = -2.0 * cw / a0, k2 = (1.0 - std::sqrt(2.0) * sw / 2.0) / a0;
      c1 = {float(e1r * k1), float(e1i * k1)};
      c2 = {float(e2r * k2), float(e2i * k2)};
      s1 = s2 = y = turn = prev_yc = {};
      rot = frz_v = frz_step = {1.0f, 0.0f};
      half_sign = 1.0f;
      mag = frz_amp = 0.0f;
    }

    void Filter(float x, float freq_a) {
      const Complex prev = y;
      y = s2 + Complex{d0 * x, 0.0f};
      s2 = s1 + x * d1 - c1 * y;
      s1 = x * d2 - c2 * y;
      turn = turn + freq_a * (Conj(prev) * y - turn);
      mag = std::sqrt(Norm2(y));
    }
  };

  // The waveform's harmonic weights (Toggle 1). Normalised so each has
  // about the same loudness (equal sum of squares).
  void SetWaveform(int wave) {
    float sum2 = 0.0f;
    for (int k = 1; k <= kMaxHarmonics; ++k) {
      float w = 1.0f / float(k);                                   // saw
      if (wave == 1 && (k & 1) == 0) w = 0.0f;                     // square: odd only
      if (wave == 2) w *= std::fabs(std::sin(0.25f * kPi * k));    // 25% pulse
      harmonic_[k - 1] = w;
      sum2 += w * w;
    }
    const float norm = 1.0f / std::sqrt(sum2);
    for (float& w : harmonic_) w *= norm;
  }

  // Sum of weight_k * Im(v^k), k = 1..count: the waveform on arrow v.
  float Waveform(Complex v, int count) const {
    Complex p = v;
    float acc = harmonic_[0] * p.im;
    for (int k = 1; k < count; ++k) {
      p = p * v;
      acc += harmonic_[k] * p.im;
    }
    return acc;
  }

  // The arrow for the selected octave, from a unit arrow u.
  Complex Octave(Band& b, Complex u) const {
    if (octave_ == 0) return u * u;  // turns twice as fast: an octave up
    if (octave_ == 1) return u;
    // Octave down: the square root, angle halved. Every time u crosses the
    // negative real axis its angle jumps by 2 pi, so the half angle jumps
    // by pi: flip the sign to keep it continuous (the Terrarium's method).
    if (u.re < 0.0f && std::signbit(u.im) != std::signbit(b.prev_yc.im))
      b.half_sign = -b.half_sign;
    // Half-angle formulas: cos(a/2), sin(a/2) from cos(a), with no trig.
    const float c = std::sqrt(std::fmax(0.5f + 0.5f * u.re, 0.0f));
    const float s = (u.im < 0.0f ? -1.0f : 1.0f) * std::sqrt(std::fmax(0.5f - 0.5f * u.re, 0.0f));
    return Complex{b.half_sign * c, b.half_sign * s};
  }

  // One 8 kHz step: input sample in, synth sample out.
  float SynthStep(float x) {
    // --- Envelopes of the input (peak followers) ---
    const float ax = std::fabs(x);
    env_fast_ += (ax > env_fast_ ? fast_att_ : fast_rel_) * (ax - env_fast_);
    env_filter_ += (ax > env_filter_ ? filter_att_ : filter_rel_) * (ax - env_filter_);
    // Knob 6: attack time; below ~3% it's off (the swell is instant).
    const float atk = attack_.Next();
    const float atk_ms = 2.0f * std::pow(750.0f, atk);  // 2 ms .. 1.5 s
    const float slow_a = 1.0f - FastExp2(-1.4427f / (0.001f * atk_ms * fs_));
    if (env_fast_ < env_slow_) env_slow_ = env_fast_;  // falls immediately
    else env_slow_ += slow_a * (env_fast_ - env_slow_);
    const float swell = env_fast_ > 1e-9f ? env_slow_ / env_fast_ : 1.0f;
    // Gate: open above ~-63 dBFS, closed below -69 (the level stage below
    // would otherwise lift the noise floor between notes).
    gate_ += gate_a_ * (Clamp((env_fast_ - 0.00035f) * (1.0f / 0.0004f), 0.0f, 1.0f) - gate_);

    // --- Freeze (Footswitch 1 held) ---
    const bool capture = freeze_request_ && !frozen_;
    frozen_ = freeze_request_;
    freeze_mix_ += (frozen_ ? freeze_in_ : freeze_out_) * ((frozen_ ? 1.0f : 0.0f) - freeze_mix_);
    if (!frozen_ && freeze_mix_ < 1e-4f) freeze_mix_ = 0.0f;
    const float live_mix = 1.0f - freeze_mix_;

    // --- The filter bank: every band, every sample ---
    float max_mag = 0.0f;
    for (int n = 0; n < kBands; ++n) {
      bands_[n].Filter(x, freq_a_);
      if (bands_[n].mag > max_mag) max_mag = bands_[n].mag;
    }
    // Bands quieter than -40 dB below the loudest only add mush (and cost
    // CPU), so they are skipped.
    const float floor_mag = std::fmax(1e-6f, 0.01f * max_mag);
    const bool update_rot = (++tick_ & 7) == 0;

    // Soft peak pick: amp = m * m^4 / (m_left^4 + m^4 + m_right^4).
    float amp_sum = 0.0f;
    for (int n = 0; n < kBands; ++n) {
      const float m = bands_[n].mag;
      const float ml = n > 0 ? bands_[n - 1].mag : 0.0f;
      const float mr = n < kBands - 1 ? bands_[n + 1].mag : 0.0f;
      const float m2 = m * m, l2 = ml * ml, r2 = mr * mr;
      const float m4 = m2 * m2, sum4 = l2 * l2 + m4 + r2 * r2;
      amp_[n] = m > floor_mag ? m * m4 / (sum4 + 1e-30f) : 0.0f;
      amp_sum += amp_[n];
    }
    // LEVEL. The narrow bands take 20-60 ms to ring up to full level (the
    // price of separating close notes), so the bands' own levels would
    // make every note fade in. Instead the bands only set the SHAPE: each
    // band's share of the total, amp / sum. The loudness comes from the
    // input's envelope, which follows a pick within ~1 ms. It is
    // compressed 4:1 (level ~ env^0.25): a note that decays by 24 dB only
    // drops 6 dB in the synth. That steady sustain is a big part of what
    // makes it sound like a synth rather than a guitar.
    const float env = env_fast_ + 1e-6f;
    const float level = Clamp(FastExp2(0.25f * FastLog2(env * 4.0f)), 0.0f, 1.2f);
    const float live_gain = level * gate_ * swell / (amp_sum + 1e-9f);

    float live = 0.0f, frozen = 0.0f;
    for (int n = 0; n < kBands; ++n) {
      Band& b = bands_[n];
      const float m = b.mag;
      const float amp = amp_[n];

      if (capture) {
        // Freeze this band: its level now (with the live gains, so the
        // pad starts where the synth is), and its arrow's turn per sample.
        b.frz_amp = amp * live_gain;
        const float t2 = Norm2(b.turn);
        b.frz_step = t2 > 1e-30f ? (1.0f / std::sqrt(t2)) * b.turn : Complex{1.0f, 0.0f};
        if (octave_ == 0) b.frz_step = b.frz_step * b.frz_step;
        if (octave_ == 2) b.frz_step = stft_octave::Polar(1.0f, 0.5f * stft_octave::Arg(b.frz_step));
      }
      if (freeze_mix_ > 0.0f && b.frz_amp > 0.0f) {
        b.frz_v = b.frz_v * b.frz_step;
        // Rounding makes a repeatedly multiplied arrow drift off unit
        // length; one Newton step on 1/|v| puts it back.
        b.frz_v = (1.5f - 0.5f * Norm2(b.frz_v)) * b.frz_v;
        frozen += b.frz_amp * Waveform(b.frz_v, num_harmonics_[n]);
      }

      if (amp <= 0.0f) {
        b.prev_yc = b.y * b.rot;  // keep the octave-down crossing test current
        continue;
      }
      // Undo the filter's phase at the band's measured frequency, so the
      // bands sharing a partial make harmonics in step (every 8 samples:
      // the frequency average moves slowly).
      if (update_rot) b.rot = Conj(b.Phase(stft_octave::Arg(b.turn)));
      const Complex u = (1.0f / (m + 1e-30f)) * (b.y * b.rot);
      const Complex v = Octave(b, u);
      b.prev_yc = u;
      if (capture) b.frz_v = v;
      if (live_mix > 0.0f) live += amp * Waveform(v, num_harmonics_[n]);
    }

    // --- Filter envelope: cutoff in octaves relative to Knob 3 ---
    // The envelope is scaled so a firm pick (peak ~0.4) gives the full
    // sweep, and square-rooted so quieter playing still moves it.
    const float e = std::sqrt(Clamp(env_filter_ * 2.5f, 0.0f, 1.0f));
    const float sweep = 4.0f * env_amt_.Next() * e;
    const float base_oct = 6.229f * cutoff_.Next();  // log2(6000 / 80)
    cutoff_oct_ = filter_mode_ == 2 ? base_oct - sweep : base_oct + sweep;
    reso_value_ = reso_.Next();

    const float out = kMakeup * (live_mix * live_gain * live + freeze_mix_ * frozen);
    return FlushDenormal(out);
  }

  // Resonant state-variable filter at 48 kHz (Andy Simper's trapezoidal
  // SVF: stable while the cutoff moves fast, which an envelope filter
  // needs). Coefficients are recomputed per sample from the 8 kHz cutoff,
  // eased with a one-pole so its 8 kHz steps don't buzz.
  float Filter(float x) {
    cutoff_smooth_ += 0.15f * (cutoff_oct_ - cutoff_smooth_);
    const float hz = Clamp(80.0f * FastExp2(cutoff_smooth_), 30.0f, 16000.0f);
    // tan(pi f / fs), from a rational approximation good to 0.1% below 0.4 fs.
    const float w = kPi * hz / sr_, w2 = w * w;
    const float g = w * (1.0f + w2 * (-0.0952f + w2 * 0.00163f)) /
                    (1.0f + w2 * (-0.4286f + w2 * 0.0179f));
    // Resonance: Q 0.5 .. 10 on a log taper. k = 1/Q.
    const float q = 0.5f * FastExp2(4.32f * reso_value_);
    const float k = 1.0f / q;
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = x - ic2_;
    const float v1 = a1 * ic1_ + a2 * v3;
    const float v2 = ic2_ + a2 * ic1_ + a3 * v3;
    ic1_ = FlushDenormal(2.0f * v1 - ic1_);
    ic2_ = FlushDenormal(2.0f * v2 - ic2_);
    // The resonant peak is Q times the input; scale by ~1/sqrt(Q) so high
    // resonance gets louder at the peak but doesn't blow up the level.
    const float comp = 1.0f / std::sqrt(std::fmax(q, 1.0f));
    if (filter_mode_ == 1) return comp * k * v1 * 4.0f;  // band-pass: +12 dB, since it passes only a slice of the synth
    return comp * v2;
  }

  float sr_ = 48000.0f, fs_ = 8000.0f;
  Band bands_[kBands];
  float center_hz_[kBands] = {};
  float amp_[kBands] = {};
  int num_harmonics_[kBands] = {};
  float harmonic_[kMaxHarmonics] = {};
  Resample6 rs_;
  Upsample6Wide wide_;
  int wide_phase_ = 0;
  unsigned tick_ = 0;
  float freq_a_ = 0.0f;
  float env_fast_ = 0.0f, env_slow_ = 0.0f, env_filter_ = 0.0f;
  float fast_att_ = 0.0f, fast_rel_ = 0.0f, filter_att_ = 0.0f, filter_rel_ = 0.0f;
  float gate_ = 0.0f, gate_a_ = 0.0f;
  float freeze_mix_ = 0.0f, freeze_in_ = 0.0f, freeze_out_ = 0.0f;
  bool frozen_ = false, freeze_request_ = false;
  float cutoff_oct_ = 0.0f, cutoff_smooth_ = 3.0f, reso_value_ = 0.5f;
  float ic1_ = 0.0f, ic2_ = 0.0f;
  Smoothed dry_, level_, cutoff_, reso_, env_amt_, attack_;
  int wave_ = -1, octave_ = -1, filter_mode_ = -1;
  bool first_controls_ = true;
};

}  // namespace fx::synth

// octave_terrarium: a faithful port of Steven Schulteis's Terrarium Poly
// Octave (github.com/schult/terrarium-poly-octave, MIT licence, (c) 2024
// Steven Schulteis), the pedal from the PedalPCB forum demo. Version 6a of
// the poly-octave comparison: the reference that the other versions are
// judged against.
//
// THE IDEA (ERB-PS2, Thuillier 2016, which our v2 and v5 also follow)
// Split the guitar into 80 narrow complex band-pass filters. Each band's
// complex output y is roughly one partial as a rotating arrow. Doubling its
// angle (y^2 / |y|) gives the octave up; halving it gives the octave down.
// Add all the bands. That's all: no frequency measurement, no phase or
// level correction, no ownership. What makes it sound good is in the
// details, and they differ from our v2/v5 in five ways:
//
// 1. 8 kHz processing (48 kHz / 6), and nothing above ~1.8 kHz goes in.
// 2. Band layout: centre(n) = 480 * 2^(0.027 n) - 420 Hz, n = 0..79, so
//    60 Hz to ~1.7 kHz. That is nearly LINEAR spacing at the bottom (9 Hz
//    apart at 60 Hz, 27 Hz at 1 kHz). Each band is twice its spacing wide.
//    So the low bands are NARROW (~18 Hz): slow (~20+ ms) on low notes,
//    but they keep close low notes apart. Our v5 did the opposite.
// 3. Each band is a 2-pole Butterworth (Audio EQ Cookbook low-pass, shifted
//    up to the band's centre with e^(iw), after Noga 2001): a flatter top and
//    steeper skirts than our cascaded one-poles.
// 4. The octave down's sign is unwrapped exactly: every time the band's
//    arrow crosses the negative real axis (its angle jumps from +pi to -pi)
//    the square root's sign flips. No neighbour voting.
// 5. Heavy EQ on the octaves: a high shelf of -11 dB at 140 Hz and a low
//    shelf of +5 dB at 160 Hz. The octaves come out dark and warm; the
//    rough intermodulation (mostly high) is pushed down ~16 dB relative
//    to the lows. The dry signal is not EQ'd.
//
// It also offers two octaves down (the square root of the octave down).
//
// ADDITIONS (not in the original; the defaults keep it original):
// [F] Toggle 3: a phase-corrected octave up, which reaches full level
//     2-3x sooner (see Band::Update).
// [B] Knob 6 / Toggle 2: a band-pass on what feeds the octave downs. Each
//     band's octave-down output is weighted by the band's centre frequency
//     (core/fx/sub_band.h), so a 120 Hz high-pass means the bands below
//     120 Hz barely make a sub.
// [V] Toggle 1 middle: half the Terrarium EQ plus a "bass voicing" EQ on
//     the octave downs only, after octaving (core/fx/sub_band.h).
//
//   in -+------------------------------------------- x dry ----------> + -> limit -> out
//       |                                                              ^
//       +-> 48k -> 8k -> 80 bands -> up, down, down2 -> levels -> 48k  |
//                                   -> octave EQ (Toggle 1) -----------+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/smooth.h"
#include "fx/sub_band.h"

namespace fx::octave_terrarium {

constexpr int kFactor = 6;  // 48 kHz -> 8 kHz
constexpr int kBands = 80;

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_terrarium",
        "Polyphonic octaves: port of the Terrarium Poly Octave (v6a, reference).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)", nullptr,
         "Sub high-pass: 0 = off, 1 = 250 Hz (by band frequency)"},
        {"Octave EQ: up=Terrarium (-11 dB highs, +5 dB lows) mid=half + bass voicing on the sub down=flat",
         "Sub low-pass: up=off mid=1 kHz down=600 Hz",
         "Octave up: up=original mid=fast (phase-corrected) down=fast, slower frequency average"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    // The resampling filters are designed for 48 kHz (as on the Terrarium).
    sr_ = sample_rate;
    fs_ = sr_ / kFactor;
    for (int n = 0; n < kBands; ++n) {
      bands_[n].Design(CenterHz(n), fs_, BandwidthHz(n));
      center_hz_[n] = CenterHz(n);
    }
    for (float& v : dec1_) v = 0.0f;
    for (float& v : dec2_) v = 0.0f;
    for (float& v : int1_) v = 0.0f;
    for (float& v : int2_) v = 0.0f;
    for (float& v : out_buf_) v = 0.0f;
    phase_ = 0;
    for (int i = 0; i < 3; ++i) level_[i].Init(fs_, 20.0f, 0.0f);
    high_pass_.Init(fs_, 20.0f, 0.0f);
    voicing_.Init(fs_);
    weights_hp_ = weights_lp_ = -1.0f;
    for (float& w : down_weight_) w = 1.0f;
    dry_.Init(sr_, 20.0f, 1.0f);
    eq_mode_ = -1;
    first_controls_ = true;
  }

  void SetControls(const Controls& c) override {
    // The Terrarium maps its level knobs so that noon is unity; here 0..1
    // is linear 0..200%, which also puts unity at noon.
    dry_.SetTarget(2.0f * c.knob[0]);
    level_[0].SetTarget(2.0f * c.knob[1]);
    level_[1].SetTarget(2.0f * c.knob[2]);
    level_[2].SetTarget(2.0f * c.knob[3]);
    const int eq = int(c.toggle[0]);
    if (eq != eq_mode_) {
      eq_mode_ = eq;
      voicing_.Reset();
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      // EQ coefficients change instantly; the shelves are gentle, so a
      // flip makes at most a soft thump.
      high_shelf_.HighShelf(-11.0f * kScale[eq], 140.0f, sr_);
      low_shelf_.LowShelf(5.0f * kScale[eq], 160.0f, sr_);
    }
    // [F] Toggle 3: frequency averaging for the fast octave up (2 or 8 ms).
    static constexpr float kFastMs[3] = {0.0f, 2.0f, 8.0f};
    const float ms = kFastMs[int(c.toggle[2])];
    fast_a_ = ms > 0.0f ? 1.0f - std::exp(-1.0f / (0.001f * ms * fs_)) : 0.0f;
    // [B] The sub's input band. The weights are recomputed in OctaveStep
    // while the (smoothed) high-pass moves or the low-pass changes.
    high_pass_.SetTarget(c.knob[5]);
    low_pass_hz_ = kSubLowPassHz[int(c.toggle[1])];
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& l : level_) l.Snap(l.Target());
      high_pass_.Snap(high_pass_.Target());
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      // Decimate: 48k -> 16k (every 3rd sample), 16k -> 8k (every 6th).
      float wet = out_buf_[phase_];  // the previous chunk's output
      Push(dec1_, 32, x);
      if (phase_ == 2 || phase_ == 5) Push(dec2_, 16, Filter1Decim());
      if (phase_ == 5) {
        const float y = OctaveStep(Filter2Decim());
        Interpolate(y);  // fills out_buf_[0..5] for the next 6 samples
      }
      wet = low_shelf_.Process(high_shelf_.Process(wet));
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
      if (++phase_ == kFactor) phase_ = 0;
    }
  }

  static float CenterHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float BandwidthHz(int n) {
    const float a = CenterHz(n + 1) - CenterHz(n), b = CenterHz(n) - CenterHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }

 private:
  // One band: a complex 2-pole band-pass and the three phase-scaled voices.
  struct Band {
    float d0 = 0.0f;
    Complex d1, d2, c1, c2;  // filter coefficients
    Complex s1, s2, y;       // state, output
    Complex down1;
    float down1_sign = 1.0f, down2_sign = 1.0f;
    // [F] Fast up (Toggle 3, not in the original): the band's mean
    // frequency (from the 1-sample turn y[n] conj(y[n-1]), averaged over
    // ~2 ms) and the filter's phase there, which is undone before doubling.
    Complex lag1, rot = {1.0f, 0.0f};
    int tick = 0;

    // Unit-length phase of the band's response at w (rad/sample).
    Complex Phase(float w) const {
      const Complex e1 = {std::cos(w), -std::sin(w)}, e2 = {std::cos(2 * w), -std::sin(2 * w)};
      const Complex num = Complex{d0, 0.0f} + d1 * e1 + d2 * e2;
      const Complex den = Complex{1.0f, 0.0f} + c1 * e1 + c2 * e2;
      const Complex h = num * Conj(den);
      const float m2 = Norm2(h);
      return m2 > 1e-30f ? (1.0f / std::sqrt(m2)) * h : Complex{1.0f, 0.0f};
    }

    void Design(float center, float fs, float bw) {
      // Audio EQ Cookbook low-pass (Q = 1/sqrt 2) with cutoff bw/2, then
      // every z^-1 replaced by e^(iw1) z^-1: the response slides up to the
      // band's centre and becomes one-sided (complex).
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
      s1 = s2 = y = down1 = lag1 = {};
      rot = {1.0f, 0.0f};
      tick = 0;
      down1_sign = down2_sign = 1.0f;
    }

    // Square root of v with the angle halved into (-pi/2, pi/2], times
    // `sign`. cos and sin of half the angle come from the half-angle
    // formulas: no trig.
    static Complex HalfAngle(Complex v, float inv_mag) {
      const float x = 0.5f * v.re * inv_mag;  // cos(angle) / 2
      const float c = std::sqrt(std::fmax(0.5f + x, 0.0f));
      const float d = (v.im < 0.0f ? -1.0f : 1.0f) * std::sqrt(std::fmax(0.5f - x, 0.0f));
      return {v.re * c + v.im * d, v.im * c - v.re * d};  // v * conj(half)
    }

    void Update(float x, float& up, float& dn1, float& dn2, float dw, float fast_a) {
      const Complex prev_y = y;
      y = s2 + Complex{d0 * x, 0.0f};
      s2 = s1 + x * d1 - c1 * y;
      s1 = x * d2 - c2 * y;
      // The arrow crossed the negative real axis: its angle jumped by 2 pi,
      // so the half angle jumped by pi. Flip the sign to keep it continuous.
      if (y.re < 0.0f && std::signbit(y.im) != std::signbit(prev_y.im)) down1_sign = -down1_sign;
      const float m2 = Norm2(y);
      if (m2 < 1e-24f) return;
      const float inv = 1.0f / std::sqrt(m2);
      if (fast_a > 0.0f) {
        // [F] Each band near a partial sees it shifted by its own filter
        // phase. Doubling doubles those shifts, so in the original the
        // bands' octaves add up partly out of step, and it takes the
        // narrow filters' full ring-up before the sum settles. Undo the
        // phase first and they add in step from the start.
        lag1 = lag1 + fast_a * (Conj(prev_y) * y - lag1);
        if ((++tick & 3) == 0) rot = Conj(Phase(std::atan2(lag1.im, lag1.re)));
        const Complex yc = y * rot;
        up += (yc.re * yc.re - yc.im * yc.im) * inv;
      } else {
        up += (y.re * y.re - y.im * y.im) * inv;  // Re(y^2 / |y|)
      }
      const Complex prev_down1 = down1;
      down1 = down1_sign * HalfAngle(y, inv);
      if (down1.re < 0.0f && std::signbit(down1.im) != std::signbit(prev_down1.im))
        down2_sign = -down2_sign;
      dn1 += dw * down1.re;
      const float m1 = Norm2(down1);
      if (m1 < 1e-24f) return;
      dn2 += dw * down2_sign * HalfAngle(down1, 1.0f / std::sqrt(m1)).re;
    }
  };

  float OctaveStep(float x) {
    // [B] Refresh the sub band weights every 32 samples (4 ms) if needed:
    // small steps while the knob moves, nothing when it is still.
    high_pass_.Next();
    if ((++weight_tick_ & 31) == 0) {
      const float hp = kSubHighPassMaxHz * high_pass_.Value();
      if (std::fabs(hp - weights_hp_) > 0.05f || low_pass_hz_ != weights_lp_) {
        weights_hp_ = hp;
        weights_lp_ = low_pass_hz_;
        for (int n = 0; n < kBands; ++n)
          down_weight_[n] = SubBandWeight(center_hz_[n], hp, low_pass_hz_);
      }
    }
    float up = 0.0f, dn1 = 0.0f, dn2 = 0.0f;
    for (int n = 0; n < kBands; ++n) bands_[n].Update(x, up, dn1, dn2, down_weight_[n], fast_a_);
    float sub = level_[0].Next() * dn1 + level_[2].Next() * dn2;
    if (eq_mode_ == 1) sub = voicing_.Process(sub);  // [V] bass voicing
    return FlushDenormal(level_[1].Next() * up + sub);
  }

  // Newest-first history, as in the Terrarium's ring buffers: buf[0] is the
  // latest sample, buf[j] the j-th latest. The filters below read
  // buf[offset + i] exactly as the original does (the offsets skip the
  // newest few samples, which adds a little delay but keeps it identical).
  static void Push(float* buf, int size, float x) {
    for (int i = size - 1; i > 0; --i) buf[i] = buf[i - 1];
    buf[0] = x;
  }

  // The Terrarium's resampling filters, coefficients copied verbatim.
  // Decimation stage 1, at 48 kHz: 0-1800 Hz pass, 8 kHz+ stop (-80 dB).
  float Filter1Decim() const {
    const float* b = dec1_ + (32 - 21);
    return 0.000066177472224418f * (b[0] + b[20]) + 0.0009613901552378511f * (b[1] + b[19]) +
           0.003835090815380887f * (b[2] + b[18]) + 0.010496532623165526f * (b[3] + b[17]) +
           0.02272703591356282f * (b[4] + b[16]) + 0.041464390530886956f * (b[5] + b[15]) +
           0.06591039391505207f * (b[6] + b[14]) + 0.09309984953947406f * (b[7] + b[13]) +
           0.11829177835273737f * (b[8] + b[12]) + 0.13620590247679107f * (b[9] + b[11]) +
           0.14270010010002276f * b[10];
  }
  // Stage 2, half-band at 16 kHz.
  float Filter2Decim() const {
    const float* b = dec2_ + (16 - 15);
    return -0.00299995f * (b[0] + b[14]) + 0.01858487f * (b[2] + b[12]) +
           -0.06984829f * (b[4] + b[10]) + 0.30421664f * (b[6] + b[8]) + 0.5f * b[7];
  }

  void Interpolate(float s) {
    Push(int1_, 32, s);
    Push(int2_, 16, Filter1aInterp());
    out_buf_[0] = Filter2aInterp();
    out_buf_[1] = Filter2bInterp();
    out_buf_[2] = Filter2cInterp();
    Push(int2_, 16, Filter1bInterp());
    out_buf_[3] = Filter2aInterp();
    out_buf_[4] = Filter2bInterp();
    out_buf_[5] = Filter2cInterp();
  }
  // Interpolation stage 1, 8k -> 16k (gain 2), two polyphase branches.
  float Filter1aInterp() const {
    const float* b = int1_ + (32 - 25);
    return -0.0028536199247471473f * (b[0] + b[24]) + -0.040326725115203695f * (b[1] + b[23]) +
           -0.036134596458820015f * (b[2] + b[22]) + 0.033522051189265496f * (b[3] + b[21]) +
           -0.031442224275585025f * (b[4] + b[20]) + 0.03258337681750486f * (b[5] + b[19]) +
           -0.03538414864961937f * (b[6] + b[18]) + 0.038811868988079715f * (b[7] + b[17]) +
           -0.042204493894155204f * (b[8] + b[16]) + 0.045128824129776035f * (b[9] + b[15]) +
           -0.04736995557907843f * (b[10] + b[14]) + 0.048831901671617876f * (b[11] + b[13]) +
           0.9507771467941135f * b[12];
  }
  float Filter1bInterp() const {
    const float* b = int1_ + (32 - 25);
    return -0.015961858776449508f * (b[0] + b[23]) + -0.056128740058266235f * (b[1] + b[22]) +
           0.011026026040094625f * (b[2] + b[21]) + 0.003198795994721635f * (b[3] + b[20]) +
           -0.01108582057161854f * (b[4] + b[19]) + 0.01951384497860086f * (b[5] + b[18]) +
           -0.030860282826182514f * (b[6] + b[17]) + 0.04707993944078406f * (b[7] + b[16]) +
           -0.07155908583004919f * (b[8] + b[15]) + 0.1129220770668398f * (b[9] + b[14]) +
           -0.2033122562119347f * (b[10] + b[13]) + 0.6336728217960803f * (b[11] + b[12]);
  }
  // Stage 2, 16k -> 48k (gain 3), three polyphase branches.
  float Filter2aInterp() const {
    const float* b = int2_ + (16 - 11);
    return 0.00036440608905813593f * b[0] + 0.0005821260464558225f * b[1] +
           -0.043244023722481956f * b[2] + -0.10310036386076359f * b[3] +
           0.13604229993913602f * b[4] + 0.5503466630244301f * b[5] +
           0.4407091552750118f * b[6] + 0.009420000864297772f * b[7] +
           -0.09801301258361905f * b[8] + -0.019627176246818184f * b[9] +
           0.001762424830497545f * b[10];
  }
  float Filter2bInterp() const {
    const float* b = int2_ + (16 - 11);
    return 0.001112114188613258f * (b[0] + b[10]) + -0.005449383064836152f * (b[1] + b[9]) +
           -0.07276547446584428f * (b[2] + b[8]) + -0.0709695783332148f * (b[3] + b[7]) +
           0.2904591843823435f * (b[4] + b[6]) + 0.590541634315722f * b[5];
  }
  float Filter2cInterp() const {
    const float* b = int2_ + (16 - 11);
    return 0.001762424830497545f * b[0] + -0.019627176246818184f * b[1] +
           -0.09801301258361905f * b[2] + 0.009420000864297772f * b[3] +
           0.4407091552750118f * b[4] + 0.5503466630244301f * b[5] +
           0.13604229993913602f * b[6] + -0.10310036386076359f * b[7] +
           -0.043244023722481956f * b[8] + 0.0005821260464558225f * b[9] +
           0.00036440608905813593f * b[10];
  }

  // Audio EQ Cookbook shelves, in the form the Terrarium's Q library uses.
  struct Shelf {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(double db, double hz, double fs, bool high) {
      const double a = std::pow(10.0, db / 40.0), beta = std::sqrt(a + a);
      const double w = 2.0 * 3.14159265358979323846 * hz / fs, c = std::cos(w), s = std::sin(w);
      const double sg = high ? 1.0 : -1.0;  // high shelf flips the (a-1)cos terms
      const double B0 = a * ((a + 1) + sg * (a - 1) * c + beta * s);
      const double B1 = -sg * 2 * a * ((a - 1) + sg * (a + 1) * c);
      const double B2 = a * ((a + 1) + sg * (a - 1) * c - beta * s);
      const double A0 = (a + 1) - sg * (a - 1) * c + beta * s;
      const double A1 = sg * 2 * ((a - 1) - sg * (a + 1) * c);
      const double A2 = (a + 1) - sg * (a - 1) * c - beta * s;
      b0 = float(B0 / A0);
      b1 = float(B1 / A0);
      b2 = float(B2 / A0);
      a1 = float(A1 / A0);
      a2 = float(A2 / A0);
    }
    void HighShelf(float db, float hz, float fs) { Set(db, hz, fs, true); }
    void LowShelf(float db, float hz, float fs) { Set(db, hz, fs, false); }
    float Process(float x) {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return FlushDenormal(y);
    }
  };

  float sr_ = 48000.0f, fs_ = 8000.0f;
  Band bands_[kBands];
  float down_weight_[kBands] = {}, center_hz_[kBands] = {};
  float dec1_[32] = {}, dec2_[16] = {}, int1_[32] = {}, int2_[16] = {};
  float out_buf_[kFactor] = {};
  int phase_ = 0;
  Smoothed level_[3];  // down1, up1, down2
  Smoothed dry_;
  Shelf high_shelf_, low_shelf_;
  int eq_mode_ = -1;
  Smoothed high_pass_;  // [B] Knob 6, 0..1
  SubVoicing voicing_;  // [V] Toggle 1 middle
  float low_pass_hz_ = 0.0f, weights_hp_ = -1.0f, weights_lp_ = -1.0f;
  unsigned weight_tick_ = 0;
  float fast_a_ = 0.0f;  // 0 = original octave up
  bool first_controls_ = true;
};

}  // namespace fx::octave_terrarium

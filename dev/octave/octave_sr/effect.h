// octave_sr: polyphonic octaves with "super-resolution" bands. Version 6b
// of the poly-octave comparison.
//
// THE PROBLEM
// A filterbank octave (Terrarium, v2, v5) works when each band holds one
// partial. The Terrarium gets there with very narrow low bands (18 Hz at
// 60 Hz), which sounds clean but takes 20-60 ms to reach full level.
// Wider bands are fast, but then two partials share a band and the octave
// of the mix is rough (v5).
//
// THE IDEA: SPLIT THE BAND'S CONTENT INSTEAD OF NARROWING THE BAND
// Use wide, fast bands, and model what each band hears as at most two
// rotating arrows (complex exponentials):  y[n] = a1 p1^n + a2 p2^n.
// [LP] Such a signal obeys a 2-tap recursion  y[n] = c1 y[n-1] + c2 y[n-2]
//      ("linear prediction"). Fit c1, c2 by least squares over the last few
//      ms (a running 2x2 system), and the roots of z^2 - c1 z - c2 are p1, p2:
//      the two frequencies. This needs only a few cycles of the two
//      partials' *difference*, not 1 / spacing seconds of listening: that is
//      why it's called super-resolution. It is exact for clean sinusoids
//      and degrades gracefully with noise.
// [SEP] Given the two frequencies, each partial's current arrow comes from
//      two short resonators (one tuned to each frequency) and a 2x2 solve
//      that removes each one's leakage into the other.
// [OWN] A partial is played only by the band(s) whose centre is closest
//      to it (smooth hand-over between neighbours), after undoing the band
//      filter's gain and phase at that exact frequency.
// [OCT] Per partial: up = |a| (a/|a|)^2, down = |a| sqrt(a/|a|) with the
//      sign tracked against the expected phase, two down = the square root
//      again. No two partials are ever multiplied together, so there is no
//      intermodulation from partials that the model separated.
//
// [H] The bands get an analytic (positive-frequency only) input, so a real
//      sine's mirror image at -f doesn't count as a third arrow.
//
// RESULT (honest): on steady test tones this works as hoped. E2 + B2 come
// out as two clean octaves (stray sum tone -19 dB) with ~12-20 ms to half
// level. On a real strummed recording it is worse than the Terrarium:
// a band often holds more than two partials, plus pick noise and string
// wobble, and then the two-arrow model fits garbage. Kept as an
// experiment and a worked example of linear prediction.
//
// The Terrarium's parts are kept where they helped: 8 kHz processing and its
// resampling filters (MIT, (c) 2024 Steven Schulteis), complex Butterworth
// bands, and its dark octave EQ (Toggle 3).
//
//   in -+----------------------------------------------------- x dry -----> + -> limit -> out
//       |                                                                   ^
//       +-> 48k -> 8k -> bands -> [LP] freqs -> [SEP] partials -> [OWN]     |
//                     -> [OCT] up / down / down2 -> levels -> 48k -> EQ -----+
#pragma once
#include <cmath>
#include <cstddef>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/smooth.h"

namespace fx::octave_sr {

constexpr int kFactor = 6;  // 48 kHz -> 8 kHz
constexpr int kMaxBands = 96;
constexpr float kLowHz = 60.0f, kHighHz = 1700.0f;
constexpr int kHop = 4;  // frequency estimates refreshed every 4 samples (0.5 ms)
// [LP] lag: predict y[n] from y[n-D] and y[n-2D]. At 8 kHz two partials
// 41 Hz apart turn only 0.03 rad apart per sample, so a 1-sample lag gives
// two almost identical equations (and float rounding wins). 16 samples
// spreads them 0.5 rad apart. The fit then returns e^(i 16 w); the band's
// centre tells which of the 16 possible w it is.
constexpr int kLag = 16;
constexpr int kHist = 2 * kLag + 1;

// Toggle 1: minimum band width (Hz) and the two averaging times.
constexpr float kMinBw[3] = {50.0f, 35.0f, 25.0f};
constexpr float kLpMs[3] = {4.0f, 6.0f, 8.0f};
constexpr float kResMs[3] = {2.0f, 3.0f, 4.0f};

inline Complex Div(Complex a, Complex b) {
  const float n = Norm2(b);
  return (1.0f / n) * (a * Conj(b));
}
inline Complex CSqrt(Complex z) {  // principal square root
  const float m = std::sqrt(Norm2(z));
  const float re = std::sqrt(std::fmax(0.5f * (m + z.re), 0.0f));
  float im = std::sqrt(std::fmax(0.5f * (m - z.re), 0.0f));
  if (z.im < 0.0f) im = -im;
  return {re, im};
}
inline Complex Unit(Complex z) {
  const float m2 = Norm2(z);
  return m2 > 1e-30f ? (1.0f / std::sqrt(m2)) * z : Complex{1.0f, 0.0f};
}
inline Complex Expi(float w) { return {std::cos(w), std::sin(w)}; }

// One partial found inside a band.
struct Partial {
  bool on = false;
  float w = 0.0f;            // frequency, rad/sample
  // (All-zero defaults on purpose: the firmware's Effect object is then
  // zero-filled at boot instead of stored, band by band, in flash.)
  Complex rot;   // e^(i w): advances its arrow one sample
  Complex res;   // [SEP] resonator tuned to w
  Complex fix;   // 1 / H(w): undoes the band filter
  float own = 0.0f;  // [OWN] share this band plays (0..1)
  float amp = 0.0f;  // smoothed output level (fades in/out)
  Complex down, down2;  // [OCT] unit phasors (zero until it first plays)
};

struct Band {
  float hz = 0.0f, bw = 0.0f, lo = 0.0f, hi = 0.0f;  // centre, width, spacing to neighbours
  float d0 = 0.0f;
  Complex d1, d2, c1, c2;  // complex Butterworth band-pass
  Complex s1, s2, y;
  Complex hist[kHist];  // y, newest at hist[pos]
  int pos = 0;
  // [LP] running least-squares sums
  float r11 = 0.0f, r22 = 0.0f;
  Complex r12, b1, b2;
  Complex lag1;  // sum of conj(y[n-1]) y[n]: its angle is the mean frequency
  Partial part[2];
  Complex ginv[2][2];  // [SEP] inverse leakage matrix
  int count = 0;

  void Design(float center, float fs, float width) {
    const double pi = 3.14159265358979323846;
    const double w0 = pi * width / fs, cw = std::cos(w0), sw = std::sin(w0);
    const double a0 = 1.0 + std::sqrt(2.0) * sw / 2.0;
    const double g = (1.0 - cw) / (2.0 * a0);
    const double w1 = 2.0 * pi * center / fs;
    const double k1 = -2.0 * cw / a0, k2 = (1.0 - std::sqrt(2.0) * sw / 2.0) / a0;
    d0 = float(g);
    d1 = {float(std::cos(w1) * 2 * g), float(std::sin(w1) * 2 * g)};
    d2 = {float(std::cos(2 * w1) * g), float(std::sin(2 * w1) * g)};
    c1 = {float(std::cos(w1) * k1), float(std::sin(w1) * k1)};
    c2 = {float(std::cos(2 * w1) * k2), float(std::sin(2 * w1) * k2)};
    hz = center;
    bw = width;
  }
  // The band's response at frequency w (rad/sample).
  Complex Response(float w) const {
    const Complex e1 = Expi(-w), e2 = Expi(-2.0f * w);
    const Complex num = Complex{d0, 0.0f} + d1 * e1 + d2 * e2;
    const Complex den = Complex{1.0f, 0.0f} + c1 * e1 + c2 * e2;
    return Div(num, den);
  }
  void Clear() {
    s1 = s2 = y = r12 = b1 = b2 = lag1 = {};
    for (Complex& h : hist) h = {};
    pos = 0;
    r11 = r22 = 0.0f;
    for (Partial& p : part) p = Partial{};
    count = 0;
  }
};

// About 50 KB of band state: kept out of the Effect object (as the other
// effects do with big buffers), so the firmware zero-fills it at boot
// instead of storing it in flash. Internal SRAM, not SDRAM: it's read
// every sample.
static Band g_bands[kMaxBands];

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_sr",
        "Polyphonic octaves from fast bands split into partials (super-resolution, v6b).",
        {"Dry level (0 to 200%, unity at noon)", "Octave down level (unity at noon)",
         "Octave up level (unity at noon)", "Two octaves down level (unity at noon)", nullptr,
         nullptr},
        {"Speed: up=fastest (50 Hz bands) mid=35 Hz bands down=25 Hz bands (cleaner, slower)",
         "Sub low cut: up=off mid=120 Hz down=200 Hz",
         "Octave EQ: up=Terrarium (-11 dB highs, +5 dB lows) mid=half down=flat"},
        nullptr,
        0.3f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fs_ = sr_ / kFactor;
    for (float& v : dec1_) v = 0.0f;
    for (float& v : dec2_) v = 0.0f;
    for (float& v : int1_) v = 0.0f;
    for (float& v : int2_) v = 0.0f;
    for (float& v : out_buf_) v = 0.0f;
    phase_ = 0;
    hop_phase_ = 0;
    static constexpr float kA[4] = {0.6923878f, 0.9360654322959f, 0.9882295226860f,
                                    0.9987488452737f};
    static constexpr float kB[4] = {0.4021921162426f, 0.8561710882420f, 0.9722909545651f,
                                    0.9952884791278f};
    for (int i = 0; i < 4; ++i) {
      hil_a_[i] = Allpass{kA[i] * kA[i]};
      hil_b_[i] = Allpass{kB[i] * kB[i]};
    }
    hil_delay_ = 0.0f;
    for (int i = 0; i < 3; ++i) level_[i].Init(fs_, 20.0f, 0.0f);
    dry_.Init(sr_, 20.0f, 1.0f);
    switch_fade_.Init(fs_, 2.0f, 1.0f);
    mode_ = requested_mode_ = -1;
    eq_mode_ = -1;
    low_cut_hz_ = -1.0f;
    first_controls_ = true;
    SetMode(0);
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(2.0f * c.knob[0]);
    level_[0].SetTarget(2.0f * c.knob[1]);
    level_[1].SetTarget(2.0f * c.knob[2]);
    level_[2].SetTarget(2.0f * c.knob[3]);
    requested_mode_ = int(c.toggle[0]);
    switch_fade_.SetTarget(requested_mode_ == mode_ ? 1.0f : 0.0f);
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    low_cut_hz_ = kLowCut[int(c.toggle[1])];
    const int eq = int(c.toggle[2]);
    if (eq != eq_mode_) {
      eq_mode_ = eq;
      static constexpr float kScale[3] = {1.0f, 0.5f, 0.0f};
      high_shelf_.Set(-11.0f * kScale[eq], 140.0f, sr_, true);
      low_shelf_.Set(5.0f * kScale[eq], 160.0f, sr_, false);
    }
    if (first_controls_) {
      first_controls_ = false;
      dry_.Snap(dry_.Target());
      for (auto& l : level_) l.Snap(l.Target());
      if (requested_mode_ != mode_) SetMode(requested_mode_);
      switch_fade_.Snap(1.0f);
    }
  }

  void Process(const float* in_l, const float* in_r, float* out_l, float* out_r,
               size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      float wet = out_buf_[phase_];  // the previous chunk's output
      Push(dec1_, 32, x);
      if (phase_ == 2 || phase_ == 5) Push(dec2_, 16, Filter1Decim());
      if (phase_ == 5) Interpolate(LowRateStep(Filter2Decim()));
      wet = low_shelf_.Process(high_shelf_.Process(wet));
      const float dry = dry_.Next();
      out_l[i] = SoftLimit(dry * in_l[i] + wet);
      out_r[i] = SoftLimit(dry * in_r[i] + wet);
      if (++phase_ == kFactor) phase_ = 0;
    }
  }

  int NumBands() const { return num_g_bands; }
  int ModeIndex() const { return mode_; }

 private:
  void SetMode(int m) {
    mode_ = m;
    // Centres: the Terrarium's layout (480 * 2^(0.027 n) - 420), thinned
    // so that bands sit about half their width apart.
    num_g_bands = 0;
    float f = kLowHz;
    while (f <= kHighHz && num_g_bands < kMaxBands) {
      const float terr_spacing = 480.0f * 0.693147f * 0.027f * (f + 420.0f) / 480.0f;
      const float width = std::fmax(kMinBw[m], 2.0f * terr_spacing);
      g_bands[num_g_bands++].Design(f, fs_, width);
      f += 0.5f * width;
    }
    for (int k = 0; k < num_g_bands; ++k) {
      Band& b = g_bands[k];
      b.lo = k > 0 ? b.hz - g_bands[k - 1].hz : 0.5f * b.bw;
      b.hi = k + 1 < num_g_bands ? g_bands[k + 1].hz - b.hz : 0.5f * b.bw;
      b.Clear();
    }
    lp_a_ = 1.0f - std::exp(-1.0f / (0.001f * kLpMs[m] * fs_));
    res_w_ = std::exp(-1.0f / (0.001f * kResMs[m] * fs_));
    amp_a_ = 1.0f - std::exp(-1.0f / (0.001f * 1.0f * fs_));
  }

  // [LP] Fit y[n] = c1 y[n-1] + c2 y[n-2]; the roots of z^2 - c1 z - c2
  // are the partials' arrows-per-sample. Then [SEP] and [OWN] set-up.
  void Analyse(Band& b) {
    const float tr = b.r11 + b.r22;
    if (tr < 1e-14f) {
      for (Partial& p : b.part) p.own = 0.0f;
      return;
    }
    // Normal equations [r11 r12; conj(r12) r22] c = [b1; b2], with a little
    // diagonal loading so a single partial (a singular system) still gives
    // the minimum-norm answer: one root on the partial, one well inside.
    const float load = 1e-4f * tr;
    const float a11 = b.r11 + load, a22 = b.r22 + load;
    const float det = a11 * a22 - Norm2(b.r12);
    if (det <= 1e-30f) return;
    const float inv = 1.0f / det;
    const Complex c1 = inv * (a22 * b.b1 - b.r12 * b.b2);
    const Complex c2 = inv * (a11 * b.b2 - Conj(b.r12) * b.b1);
    // Roots of z^2 - c1 z - c2.
    const Complex disc = CSqrt(c1 * c1 + 4.0f * c2);
    Complex roots[2] = {0.5f * (c1 + disc), 0.5f * (c1 - disc)};
    float freq[2];
    int n = 0;
    const float wc = kTwoPi * b.hz / fs_, half_bw = kTwoPi * b.bw / fs_;
    const float mean_w = std::atan2(b.lag1.im, b.lag1.re);
    for (Complex r : roots) {
      // A real partial is an undamped arrow (|root| near 1) inside the band.
      if (Norm2(r) < 0.7f) continue;  // |r| = |z|^D: 0.84 ~ 1% decay per sample
      // r = e^(i D w): w is angle/D plus some multiple of 2 pi / D. Take
      // the one nearest the band's mean frequency (from the 1-sample lag),
      // which is coarse but never ambiguous.
      float w = std::atan2(r.im, r.re) / kLag;
      const float step = kTwoPi / kLag;
      w += step * std::round((mean_w - w) / step);
      if (std::fabs(w - wc) > half_bw) continue;
      freq[n++] = w;
    }
    if (n == 2 && freq[0] > freq[1]) std::swap(freq[0], freq[1]);
    // Keep each partial's resonator if its frequency barely moved.
    Partial old[2] = {b.part[0], b.part[1]};
    const float keep = kTwoPi * 12.0f / fs_;
    for (int i = 0; i < 2; ++i) {
      Partial& p = b.part[i];
      if (i >= n) {
        p.on = false;
        p.own = 0.0f;
        continue;
      }
      int best = -1;
      float dist = keep;
      for (int j = 0; j < 2; ++j)
        if (old[j].on && std::fabs(old[j].w - freq[i]) < dist) dist = std::fabs(old[j].w - freq[i]), best = j;
      if (best >= 0) {
        p = old[best];
      } else {
        p = Partial{};  // resonator, level and down phasors start at zero
      }
      p.on = true;
      p.w = freq[i];
      p.rot = Expi(p.w);
      p.fix = Div({1.0f, 0.0f}, b.Response(p.w));
      // [OWN] smooth hand-over between this band's centre and the next.
      const float off = (p.w - wc) * fs_ / kTwoPi;
      const float t = std::fabs(off) / (off < 0.0f ? b.lo : b.hi);
      p.own = t >= 1.0f ? 0.0f : 1.0f - t * t * (3.0f - 2.0f * t);
    }
    b.count = n;
    // [SEP] Resonator k sees partial j at gain (1-r) / (1 - r e^(i(wk-wj))).
    if (n == 2) {
      const float g = 1.0f - res_w_;
      const Complex g12 = Div({g, 0.0f}, Complex{1.0f, 0.0f} - res_w_ * Expi(b.part[0].w - b.part[1].w));
      const Complex g21 = Div({g, 0.0f}, Complex{1.0f, 0.0f} - res_w_ * Expi(b.part[1].w - b.part[0].w));
      const Complex d = Complex{1.0f, 0.0f} - g12 * g21;
      const Complex id = Div({1.0f, 0.0f}, d);
      b.ginv[0][0] = id;
      b.ginv[0][1] = -1.0f * (g12 * id);
      b.ginv[1][0] = -1.0f * (g21 * id);
      b.ginv[1][1] = id;
    }
  }

  // [H] Analytic input: a real signal is two arrows, +f and -f. The bands
  // only want +f, but a wide band still hears a little of -f, which the
  // two-partial model can't explain. So remove -f before the bands with a
  // Hilbert pair: two chains of allpass filters whose outputs stay 90
  // degrees apart from ~20 Hz to ~3.9 kHz (coefficients by Olli Niemitalo,
  // public domain). -f is 45-65 dB down, with no added latency to speak of.
  Complex Analytic(float x) {
    float u = x, v = x;
    for (int i = 0; i < 4; ++i) {
      u = hil_a_[i].Process(u);
      v = hil_b_[i].Process(v);
    }
    const Complex z = {hil_delay_, -v};
    hil_delay_ = u;
    return z;
  }

  float LowRateStep(float x_real) {
    float up = 0.0f, dn1 = 0.0f, dn2 = 0.0f;
    const Complex x = Analytic(x_real);
    const float g = 1.0f - res_w_;
    for (int k = 0; k < num_g_bands; ++k) {
      Band& b = g_bands[k];
      b.y = b.s2 + b.d0 * x;
      b.s2 = b.s1 + x * b.d1 - b.c1 * b.y;
      b.s1 = x * b.d2 - b.c2 * b.y;
      b.lag1 = b.lag1 + lp_a_ * (Conj(b.hist[b.pos]) * b.y - b.lag1);
      if (++b.pos == kHist) b.pos = 0;
      b.hist[b.pos] = b.y;
      int i1 = b.pos - kLag, i2 = b.pos - 2 * kLag;
      if (i1 < 0) i1 += kHist;
      if (i2 < 0) i2 += kHist;
      const Complex y1 = b.hist[i1], y2 = b.hist[i2];
      // [LP] running sums (exponentially weighted least squares).
      const float a = lp_a_;
      b.r11 += a * (Norm2(y1) - b.r11);
      b.r22 += a * (Norm2(y2) - b.r22);
      b.r12 = b.r12 + a * (Conj(y1) * y2 - b.r12);
      b.b1 = b.b1 + a * (Conj(y1) * b.y - b.b1);
      b.b2 = b.b2 + a * (Conj(y2) * b.y - b.b2);
      if (((k + hop_phase_) & (kHop - 1)) == 0) Analyse(b);

      // [SEP] Resonators, then remove the leakage between the two.
      Complex est[2];
      for (int i = 0; i < 2; ++i) {
        Partial& p = b.part[i];
        p.res = g * b.y + res_w_ * (p.rot * p.res);
      }
      if (b.count == 2) {
        est[0] = b.ginv[0][0] * b.part[0].res + b.ginv[0][1] * b.part[1].res;
        est[1] = b.ginv[1][0] * b.part[0].res + b.ginv[1][1] * b.part[1].res;
      } else {
        est[0] = b.part[0].res;
        est[1] = b.part[1].res;
      }
      for (int i = 0; i < 2; ++i) {
        Partial& p = b.part[i];
        const float target = p.on ? p.own : 0.0f;
        const Complex z = p.fix * est[i];  // a sine of amplitude A -> |z| = A
        const float mag = std::sqrt(Norm2(z));
        p.amp += amp_a_ * (target * mag - p.amp);
        if (p.amp < 1e-7f) {
          p.amp = 0.0f;
          continue;
        }
        const Complex u = mag > 1e-12f ? (1.0f / mag) * z : p.rot;
        // [OCT] up: doubled angle.
        up += p.amp * (u.re * u.re - u.im * u.im);
        // down: half angle, the sign that continues the last output.
        // Reference: a louder neighbouring band playing the same partial
        // (so the bands sharing a partial never cancel), else this band's
        // own last output advanced by half the partial's step.
        Complex h = HalfAngle(u);
        const Complex ref = DownReference(k, p);
        if (h.re * ref.re + h.im * ref.im < 0.0f) h = -1.0f * h;
        p.down = h;
        const float lc = LowCut(p.w);
        dn1 += lc * p.amp * h.re;
        // two down: half of the half.
        const Complex expect2 = p.down2 * HalfRot(HalfRot(p.rot));
        Complex h2 = HalfAngle(h);
        if (Norm2(p.down2) < 0.5f) {
          // first time: any sign (two-down has no neighbour reference)
        } else if (h2.re * expect2.re + h2.im * expect2.im < 0.0f) {
          h2 = -1.0f * h2;
        }
        p.down2 = h2;
        dn2 += lc * p.amp * h2.re;
      }
    }
    hop_phase_ = (hop_phase_ + 1) & (kHop - 1);
    const float out =
        switch_fade_.Next() * (level_[0].Next() * dn1 + level_[1].Next() * up + level_[2].Next() * dn2);
    if (requested_mode_ != mode_ && switch_fade_.Value() < 1e-4f) {
      SetMode(requested_mode_);
      switch_fade_.SetTarget(1.0f);
    }
    return FlushDenormal(out);
  }

  Complex DownReference(int k, const Partial& p) const {
    const Partial* lead = nullptr;
    float lead_amp = p.amp;
    for (int j = k - 1; j <= k + 1; j += 2) {
      if (j < 0 || j >= num_g_bands) continue;
      for (const Partial& o : g_bands[j].part)
        if (o.on && o.amp > lead_amp && Norm2(o.down) > 0.5f &&
            std::fabs(o.w - p.w) < kTwoPi * 6.0f / fs_)
          lead = &o, lead_amp = o.amp;
    }
    // The lead's output is one sample old if it comes later in the loop:
    // either way it is within half a step of now, far from the 90 degrees
    // that would flip the choice.
    if (lead) return lead->down;
    return p.down * HalfRot(p.rot);
  }

  float LowCut(float w) const {
    if (low_cut_hz_ <= 0.0f) return 1.0f;
    const float x = w * fs_ / kTwoPi / low_cut_hz_, x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }

  // e^(i w/2) from e^(i w) (|w| < pi): the bisector of 1 and e^(i w).
  static Complex HalfRot(Complex r) { return Unit(Complex{1.0f + r.re, r.im}); }
  static Complex HalfAngle(Complex u) {
    const float len2 = 2.0f + 2.0f * u.re;
    return len2 > 1e-6f ? (1.0f / std::sqrt(len2)) * Complex{1.0f + u.re, u.im}
                        : Complex{0.0f, 1.0f};
  }

  // Newest-first history, as in the Terrarium's ring buffers: buf[0] is the
  // latest sample, buf[j] the j-th latest. The filters below read
  // buf[offset + i] exactly as the original does (the offsets skip the
  // newest few samples, which adds a little delay but keeps it identical).
  static void Push(float* buf, int size, float x) {
    for (int i = size - 1; i > 0; --i) buf[i] = buf[i - 1];
    buf[0] = x;
  }

  // Resampling filters from the Terrarium Poly Octave (MIT, (c) 2024 Steven
  // Schulteis), coefficients verbatim. 48k -> 16k -> 8k, 1.8 kHz pass band.
  float Filter1Decim() const {
    const float* b = dec1_ + (32 - 21);
    return 0.000066177472224418f * (b[0] + b[20]) + 0.0009613901552378511f * (b[1] + b[19]) +
           0.003835090815380887f * (b[2] + b[18]) + 0.010496532623165526f * (b[3] + b[17]) +
           0.02272703591356282f * (b[4] + b[16]) + 0.041464390530886956f * (b[5] + b[15]) +
           0.06591039391505207f * (b[6] + b[14]) + 0.09309984953947406f * (b[7] + b[13]) +
           0.11829177835273737f * (b[8] + b[12]) + 0.13620590247679107f * (b[9] + b[11]) +
           0.14270010010002276f * b[10];
  }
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

  struct Shelf {  // Audio EQ Cookbook shelf, as in the Terrarium's Q library
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(double db, double hz, double fs, bool high) {
      const double a = std::pow(10.0, db / 40.0), beta = std::sqrt(a + a);
      const double w = 2.0 * 3.14159265358979323846 * hz / fs, c = std::cos(w), s = std::sin(w);
      const double sg = high ? 1.0 : -1.0;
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
    float Process(float x) {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return FlushDenormal(y);
    }
  };

  struct Allpass {  // y[n] = a2 (x[n] + y[n-2]) - x[n-2]
    float a2 = 0.0f, x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
    float Process(float x) {
      const float y = a2 * (x + y2) - x2;
      x2 = x1;
      x1 = x;
      y2 = y1;
      y1 = FlushDenormal(y);
      return y1;
    }
  };
  Allpass hil_a_[4], hil_b_[4];
  float hil_delay_ = 0.0f;

  float sr_ = 48000.0f, fs_ = 8000.0f;
  int num_g_bands = 0;
  int mode_ = -1, requested_mode_ = -1, eq_mode_ = -1;
  float lp_a_ = 0.0f, res_w_ = 0.0f, amp_a_ = 0.0f;
  float low_cut_hz_ = -1.0f;
  float dec1_[32] = {}, dec2_[16] = {}, int1_[32] = {}, int2_[16] = {};
  float out_buf_[kFactor] = {};
  int phase_ = 0, hop_phase_ = 0;
  Smoothed level_[3];  // down, up, down2
  Smoothed dry_, switch_fade_;
  Shelf high_shelf_, low_shelf_;
  bool first_controls_ = true;
};

}  // namespace fx::octave_sr

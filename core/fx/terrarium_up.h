// terrarium_up.h: the octave-up half of the Terrarium Poly Octave, as a
// reusable engine for hybrids (see dev/octave/octave_hybrid).
//
// From Steven Schulteis's Terrarium Poly Octave (github.com/schult/
// terrarium-poly-octave, MIT licence, (c) 2024 Steven Schulteis), via our
// port in dev/octave/octave_terrarium (read its header for the whole idea).
// This is the same filter bank and the same octave-up formula, with the
// octave-down code removed. dev/octave/octave_terrarium keeps its own copy on
// purpose: it is the reference and should not change when this does.
//
// In short: 80 narrow complex band-pass filters from 60 Hz to ~1.7 kHz,
// run at 8 kHz. Each band's output y is roughly one partial as a rotating
// arrow; y^2 / |y| turns twice as fast at the same size, so it is that
// partial an octave up. Sum the real parts of all bands.
//
// Fast mode (`fast_ms` > 0, our addition, as Toggle 3 of the port): each
// band sees a partial with its own filter phase added, and doubling
// doubles that phase, so neighbouring bands' octaves start out of step
// and only line up after the narrow filters have rung up. Measuring the
// band's frequency (averaged over fast_ms) and undoing the filter's phase
// there before doubling makes them add in step from the start: about 2x
// sooner to full level, at a small cost in cleanliness.
#pragma once
#include <cmath>

#include "fx/dsp.h"
#include "fx/fft.h"  // fx::Complex
#include "fx/stft_octave.h"  // FastSinCos, FastAtan2

namespace fx {

class TerrariumUp {
 public:
  static constexpr int kBands = 80;

  static float CenterHz(int n) { return 480.0f * std::pow(2.0f, 0.027f * float(n)) - 420.0f; }
  static float BandwidthHz(int n) {
    const float a = CenterHz(n + 1) - CenterHz(n), b = CenterHz(n) - CenterHz(n - 1);
    return 2.0f * (a * b) / (a + b);
  }

  // fs: the low rate (8 kHz). Not real-time safe (uses cos/sin/pow).
  void Init(float fs) {
    fs_ = fs;
    for (int n = 0; n < kBands; ++n) bands_[n].Design(CenterHz(n), fs, BandwidthHz(n));
  }
  // 0 = the original octave up; 2 or 8 = fast mode with that averaging.
  void SetFast(float fast_ms) {
    fast_a_ = fast_ms > 0.0f ? 1.0f - std::exp(-1.0f / (0.001f * fast_ms * fs_)) : 0.0f;
  }
  // One 8 kHz sample in, the octave up (at unity level) out.
  float Process(float x) {
    float up = 0.0f;
    for (auto& b : bands_) up += b.Update(x, fast_a_);
    return FlushDenormal(up);
  }

 private:
  struct Band {
    float d0 = 0.0f;
    Complex d1, d2, c1, c2;  // filter coefficients
    Complex s1, s2, y;       // state, output
    Complex lag1, rot = {1.0f, 0.0f};
    int tick = 0;

    // Unit-length phase of the band's response at w (rad/sample).
    Complex Phase(float w) const {
      // e^(-iw) and e^(-2iw), with the fast polynomial trig (this runs for
      // every band every 8 samples in fast mode, so libm trig was costly).
      float sw, cw;
      stft_octave::FastSinCos(w, sw, cw);
      const Complex e1 = {cw, -sw}, e2 = {cw * cw - sw * sw, -2.0f * sw * cw};
      const Complex num = Complex{d0, 0.0f} + d1 * e1 + d2 * e2;
      const Complex den = Complex{1.0f, 0.0f} + c1 * e1 + c2 * e2;
      const Complex h = num * Conj(den);
      const float m2 = Norm2(h);
      return m2 > 1e-30f ? (1.0f / std::sqrt(m2)) * h : Complex{1.0f, 0.0f};
    }

    // Audio EQ Cookbook low-pass (Q = 1/sqrt 2) with cutoff bw/2, with
    // every z^-1 replaced by e^(iw1) z^-1: it slides up to the centre and
    // becomes one-sided (complex).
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
      s1 = s2 = y = lag1 = {};
      rot = {1.0f, 0.0f};
      tick = 0;
    }

    float Update(float x, float fast_a) {
      const Complex prev_y = y;
      y = s2 + Complex{d0 * x, 0.0f};
      s2 = s1 + x * d1 - c1 * y;
      s1 = x * d2 - c2 * y;
      const float m2 = Norm2(y);
      if (m2 < 1e-24f) return 0.0f;
      const float inv = 1.0f / std::sqrt(m2);
      if (fast_a > 0.0f) {
        lag1 = lag1 + fast_a * (Conj(prev_y) * y - lag1);
        if ((++tick & 7) == 0) rot = Conj(Phase(stft_octave::FastAtan2(lag1.im, lag1.re)));
        const Complex yc = y * rot;
        return (yc.re * yc.re - yc.im * yc.im) * inv;
      }
      return (y.re * y.re - y.im * y.im) * inv;  // Re(y^2 / |y|)
    }
  };

  Band bands_[kBands];
  float fs_ = 8000.0f, fast_a_ = 0.0f;
};

}  // namespace fx

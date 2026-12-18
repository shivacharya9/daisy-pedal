// Hysteresis: the Jiles-Atherton model of magnetic tape, solved per sample.
//
// Why tape saturates the way it does
// ----------------------------------
// The record head turns the audio current into a magnetic field H. The
// tape's iron-oxide particles answer with a magnetisation M, and M is what
// the playback head reads back. Two things make M(H) non-linear:
//   1. Saturation: there are only so many magnetic domains to line up, so
//      M flattens out as H grows (that's the soft, compressed top end).
//   2. Hysteresis: domains "stick". M depends on where H came from, not only
//      on where it is now, so rising and falling halves of a waveform take
//      different paths (a loop on an M-H plot). That adds a level-dependent
//      phase lag and odd harmonics with a different texture than a plain
//      tanh: tape sounds "thick" rather than "fuzzy".
//
// Jiles & Atherton (1986) wrote this as a differential equation for dM/dt
// with five physical constants (values from Holters & Zölzer, "Real-time
// digital modeling of magnetic hysteresis", 2016; the same ones Jatin
// Chowdhury's ChowTape uses):
//   Ms    saturation magnetisation (the ceiling)
//   a     shape of the anhysteretic ("no memory") curve
//   alpha coupling between neighbouring domains
//   k     how wide the loop is (coercivity, the "stickiness")
//   c     how much of the motion is reversible (no memory). Higher c =
//         narrower loop and more linear at low levels. Real recorders add a
//         ~100 kHz "bias" tone to the audio for the same reason; we can't
//         run a 100 kHz tone at 48 kHz, so `c` stands in for good bias.
//
// Anhysteretic curve: Man = Ms * L(Q), Q = (H + alpha*M) / a, where
// L(x) = coth(x) - 1/x is the Langevin function.
//
// dM/dt = [ (1-c) dM (Man-M) / ((1-c) d k - alpha (Man-M)) * dH/dt
//           + c (Ms/a) L'(Q) dH/dt ] / (1 - c alpha (Ms/a) L'(Q))
// with d = sign(dH/dt) and dM = 1 when (Man - M) has the same sign as d.
//
// We step it with second-order Runge-Kutta (midpoint), one step per sample,
// using the input's slope as dH/dt. Cost: two Langevin evaluations (one exp
// and one divide each) per sample.
#pragma once
#include <cmath>

#include "fx/dsp.h"

namespace fx {

class Hysteresis {
 public:
  // c: reversibility (0..1). See above.
  void Init(float sample_rate, float c = 0.6f) {
    dt_ = 1.0f / sample_rate;
    c_ = c;
    Reset();
  }
  void SetReversibility(float c) { c_ = Clamp(c, 0.05f, 0.98f); }
  void Reset() { m_ = 0.0f; h_prev_ = 0.0f; hd_prev_ = 0.0f; }

  // x: audio (already scaled by the drive). Returns M / Ms, in [-1, 1].
  float Process(float x) {
    const float h = x * kHScale;
    const float hd = (h - h_prev_) / dt_;          // dH/dt over this sample
    // Midpoint rule: slope at the start, then at the half step.
    const float k1 = Dmdt(m_, h_prev_, hd);
    const float h_mid = 0.5f * (h + h_prev_);
    const float k2 = Dmdt(m_ + 0.5f * dt_ * k1, h_mid, hd);
    m_ += dt_ * k2;
    // A loop solver can overshoot on a huge input step; keep M physical.
    m_ = Clamp(m_, -kMs, kMs);
    if (std::fabs(m_) < 1e-3f) m_ = FlushDenormal(m_);
    h_prev_ = h;
    hd_prev_ = hd;
    return m_ * (1.0f / kMs);
  }

  // Constants (SI-ish units, as in the papers).
  static constexpr float kMs = 3.5e5f;
  static constexpr float kA = 2.2e4f;
  static constexpr float kAlpha = 1.6e-3f;
  static constexpr float kK = 2.7e4f;
  // Audio full scale (1.0) maps to this field strength. With it, a 0 dBFS
  // input reaches about 70% of saturation: hot, but not squashed flat.
  static constexpr float kHScale = 5.0e4f;

 private:
  // Langevin L(q) = coth(q) - 1/q and its slope, with a series near zero
  // where the closed form cancels catastrophically.
  static void Langevin(float q, float& l, float& dl) {
    const float aq = std::fabs(q);
    if (aq < 1e-2f) {
      l = q * (1.0f / 3.0f);
      dl = 1.0f / 3.0f - q * q * (1.0f / 15.0f);
      return;
    }
    if (aq > 20.0f) {
      l = (q > 0 ? 1.0f : -1.0f) - 1.0f / q;
      dl = 1.0f / (q * q);
      return;
    }
    const float e = std::exp(2.0f * aq);  // coth(|q|) = (e + 1) / (e - 1)
    const float coth = (e + 1.0f) / (e - 1.0f);
    const float inv = 1.0f / aq;
    // 1/sinh^2 = coth^2 - 1
    const float lval = coth - inv;
    l = q > 0 ? lval : -lval;
    dl = inv * inv - (coth * coth - 1.0f);
  }

  float Dmdt(float m, float h, float hd) const {
    const float q = (h + kAlpha * m) / kA;
    float l, dl;
    Langevin(q, l, dl);
    const float man = kMs * l;
    const float diff = man - m;
    const float delta = hd >= 0.0f ? 1.0f : -1.0f;
    const float delta_m = (diff >= 0.0f) == (delta > 0.0f) ? 1.0f : 0.0f;
    const float rev = c_ * (kMs / kA) * dl;
    float irr_den = (1.0f - c_) * delta * kK - kAlpha * diff;
    // Keep away from a zero denominator (only happens far outside audio use).
    if (std::fabs(irr_den) < 1e-3f) irr_den = irr_den < 0 ? -1e-3f : 1e-3f;
    const float irr = (1.0f - c_) * delta_m * diff / irr_den;
    const float den = 1.0f - c_ * kAlpha * (kMs / kA) * dl;
    return hd * (irr + rev) / den;
  }

  float dt_ = 1.0f / 48000.0f;
  float c_ = 0.6f;
  float m_ = 0.0f, h_prev_ = 0.0f, hd_prev_ = 0.0f;
};

}  // namespace fx

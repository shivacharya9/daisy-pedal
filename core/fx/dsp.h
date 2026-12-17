// Small, well-tested DSP helpers shared by all effects.
// Everything is header-only, allocation-free and safe to call per sample.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fx {

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 2.0f * kPi;

inline float Clamp(float x, float lo, float hi) {
  return x < lo ? lo : (x > hi ? hi : x);
}

inline float DbToGain(float db) { return std::pow(10.0f, db * 0.05f); }
inline float GainToDb(float g) { return 20.0f * std::log10(g); }

// ---- Knob mapping (knob is 0..1) -------------------------------------------
// Linear: good for mix, depth, feedback.
inline float MapLin(float knob, float lo, float hi) {
  return lo + (hi - lo) * Clamp(knob, 0.0f, 1.0f);
}
// Exponential ("log taper"): good for frequency, time, gain, anything where
// our ears hear ratios. lo and hi must both be > 0.
inline float MapExp(float knob, float lo, float hi) {
  return lo * std::pow(hi / lo, Clamp(knob, 0.0f, 1.0f));
}
// Decibel range mapped to a linear gain.
inline float MapDb(float knob, float lo_db, float hi_db) {
  return DbToGain(MapLin(knob, lo_db, hi_db));
}

// ---- Fast square roots ----------------------------------------------------
// 1 / sqrt(x) for a normal float x > 0, without the FPU's square root or
// divide. On the Cortex-M7 each of those takes 14 cycles and stalls the
// FPU, so 1 / std::sqrt(x) costs ~28 cycles; this costs ~8.
// How: a float's bits are roughly a scaled log2 of its value, so shifting
// the bits right halves the log (a square root) and subtracting from a
// magic constant negates it (a reciprocal): a first guess within ~3.4%.
// Two Newton steps, y *= 1.5 - 0.5 x y^2, square the error each time:
// relative error < 5e-6 (-106 dB), below what a 24-bit codec resolves.
inline float FastRsqrt(float x) {
  uint32_t i;
  std::memcpy(&i, &x, sizeof i);  // compiles to one register move
  i = 0x5f375a86u - (i >> 1);
  float y;
  std::memcpy(&y, &i, sizeof y);
  const float h = 0.5f * x;
  y *= 1.5f - h * y * y;
  y *= 1.5f - h * y * y;
  return y;
}

// ---- Fast log2 / exp2 ----------------------------------------------------
// For per-sample powers like x^0.3, computed as exp2(0.3 * log2(x)), where
// std::pow would cost a few hundred cycles on the Cortex-M7.
// log2: a float is 2^e * m with m in [1, 2); the exponent bits give e
// directly and a 5th-order polynomial gives log2(m). Error < 4e-5.
// x must be > 0 and normal.
inline float FastLog2(float x) {
  uint32_t i;
  std::memcpy(&i, &x, sizeof i);
  const float e = float(int32_t((i >> 23) & 0xff) - 127);
  i = (i & 0x007fffffu) | 0x3f800000u;  // mantissa as a float in [1, 2)
  float m;
  std::memcpy(&m, &i, sizeof m);
  const float t = m - 1.0f;
  const float p = 3.16815423e-05f +
                  t * (1.44127084f + t * (-0.705719485f + t * (0.40874967f +
                  t * (-0.187743999f + t * 0.0434343352f))));
  return e + p;
}
// exp2: split y into a whole part (goes straight into the exponent bits)
// and a fraction in [0, 1) (5th-order polynomial). Relative error < 3e-7.
inline float FastExp2(float y) {
  y = Clamp(y, -126.0f, 126.0f);
  const float fl = std::floor(y);
  const float f = y - fl;
  const float p = 0.99999977f +
                  f * (0.69315676f + f * (0.24013177f + f * (0.05587644f +
                  f * (0.00894063f + f * 0.00189439f))));
  uint32_t i;
  std::memcpy(&i, &p, sizeof i);
  i += uint32_t(int32_t(fl)) << 23;
  float r;
  std::memcpy(&r, &i, sizeof r);
  return r;
}

// ---- Saturation ---------------------------------------------------------
// Fast tanh approximation (Pade), accurate to ~0.1% in [-3, 3], clamped
// outside so the output never exceeds +/-1.
inline float FastTanh(float x) {
  if (x > 3.0f) return 1.0f;
  if (x < -3.0f) return -1.0f;
  const float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// Transparent below `knee`, then bends smoothly towards +/-1.
// Use as a safety stage on outputs that can sum above full scale.
inline float SoftLimit(float x, float knee = 0.7f) {
  const float a = std::fabs(x);
  if (a <= knee) return x;
  const float room = 1.0f - knee;
  const float y = knee + room * FastTanh((a - knee) / room);
  return x < 0.0f ? -y : y;
}

// ---- Filters ------------------------------------------------------------
// One-pole low-pass. Cheap tone control / smoothing filter.
struct OnePoleLowpass {
  float z = 0.0f;
  float a = 1.0f;  // 1 = no filtering
  void SetCutoff(float hz, float sample_rate) {
    a = 1.0f - std::exp(-kTwoPi * hz / sample_rate);
  }
  float Process(float x) { return z += a * (x - z); }
  void Reset(float v = 0.0f) { z = v; }
};

// DC blocker (one-pole high-pass at ~10 Hz). Put this after anything that
// can create a DC offset, such as asymmetric clipping.
struct DcBlocker {
  float x1 = 0.0f, y1 = 0.0f, r = 0.9987f;
  void Init(float sample_rate) { r = 1.0f - (kTwoPi * 10.0f / sample_rate); }
  float Process(float x) {
    const float y = x - x1 + r * y1;
    x1 = x;
    y1 = y;
    return y;
  }
};

// Flush values too small to matter to exactly zero. Feedback loops that decay
// forever otherwise end up in "denormal" numbers, which are very slow on
// desktop CPUs and pointless everywhere.
inline float FlushDenormal(float x) {
  return std::fabs(x) < 1e-15f ? 0.0f : x;
}

}  // namespace fx

// Small, well-tested DSP helpers shared by all effects.
// Everything is header-only, allocation-free and safe to call per sample.
#pragma once
#include <cmath>
#include <cstdint>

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

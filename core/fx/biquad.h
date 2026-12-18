// biquad.h: Audio EQ Cookbook biquads (Robert Bristow-Johnson's formulas)
// and a small fixed cascade. Coefficients are computed in double when a
// setting changes (never per sample); processing is float.
#pragma once
#include <cmath>

#include "fx/dsp.h"

namespace fx {

// One Audio EQ Cookbook biquad.
struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  enum Type { kPeak, kHighPass, kLowPass, kLowShelf, kHighShelf };
  void Set(Type t, double f0, double db, double q, double fs) {
    const double pi = 3.14159265358979323846;
    const double a = std::pow(10.0, db / 40.0), w = 2 * pi * f0 / fs;
    const double c = std::cos(w), s = std::sin(w), al = s / (2 * q);
    double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
    switch (t) {
      case kPeak:
        B0 = 1 + al * a, B1 = -2 * c, B2 = 1 - al * a, A0 = 1 + al / a, A1 = -2 * c, A2 = 1 - al / a;
        break;
      case kHighPass:
        B0 = (1 + c) / 2, B1 = -(1 + c), B2 = (1 + c) / 2, A0 = 1 + al, A1 = -2 * c, A2 = 1 - al;
        break;
      case kLowPass:
        B0 = (1 - c) / 2, B1 = 1 - c, B2 = (1 - c) / 2, A0 = 1 + al, A1 = -2 * c, A2 = 1 - al;
        break;
      case kLowShelf:
      case kHighShelf: {
        const double sg = t == kHighShelf ? 1.0 : -1.0, beta = 2 * std::sqrt(a) * al;
        B0 = a * ((a + 1) + sg * (a - 1) * c + beta);
        B1 = -sg * 2 * a * ((a - 1) + sg * (a + 1) * c);
        B2 = a * ((a + 1) + sg * (a - 1) * c - beta);
        A0 = (a + 1) - sg * (a - 1) * c + beta;
        A1 = sg * 2 * ((a - 1) - sg * (a + 1) * c);
        A2 = (a + 1) - sg * (a - 1) * c - beta;
        break;
      }
    }
    b0 = float(B0 / A0), b1 = float(B1 / A0), b2 = float(B2 / A0);
    a1 = float(A1 / A0), a2 = float(A2 / A0);
  }
  float Process(float x) {
    // Flush before updating the state: if only the returned value were
    // flushed, the state would keep decaying into denormals on silence.
    const float y = FlushDenormal(b0 * x + z1);
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  double MagDb(double f, double fs) const {
    const double w = 2 * 3.14159265358979323846 * f / fs;
    const double c1 = std::cos(w), s1 = -std::sin(w), c2 = std::cos(2 * w), s2 = -std::sin(2 * w);
    const double nr = b0 + b1 * c1 + b2 * c2, ni = b1 * s1 + b2 * s2;
    const double dr = 1 + a1 * c1 + a2 * c2, di = a1 * s1 + a2 * s2;
    return 10 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di));
  }
};

// A cascade of up to 8 biquads, described by a table.
struct EqStage {
  Biquad::Type type;
  float hz, db, q;
};
class EqChain {
 public:
  void Set(const EqStage* stages, int n, float fs, float gain_db = 0.0f) {
    n_ = n;
    gain_ = DbToGain(gain_db);
    for (int i = 0; i < n; ++i) s_[i].Set(stages[i].type, stages[i].hz, stages[i].db, stages[i].q, fs);
    fs_ = fs;
  }
  void Reset() {
    for (auto& s : s_) s.z1 = s.z2 = 0.0f;
  }
  float Process(float x) {
    for (int i = 0; i < n_; ++i) x = s_[i].Process(x);
    return gain_ * x;
  }
  double MagDb(double f) const {
    double m = 20 * std::log10(gain_);
    for (int i = 0; i < n_; ++i) m += s_[i].MagDb(f, fs_);
    return m;
  }

 private:
  Biquad s_[8];
  int n_ = 0;
  float fs_ = 8000.0f, gain_ = 1.0f;
};

}  // namespace fx

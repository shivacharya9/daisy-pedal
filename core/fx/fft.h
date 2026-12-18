// Real FFT (and inverse) for power-of-two sizes, written to be read.
//
// Why write our own instead of CMSIS-DSP's arm_rfft_fast_f32?
//   - The exact same code runs in the desktop tests and on the pedal.
//   - It can be run in small *steps*. A 2048-point FFT is ~0.2 ms of work on
//     the Daisy. Doing two of those plus the effect's own work inside one
//     1 ms audio block would eat most of that block in a single burst, so
//     the effect spreads the work over several blocks (see
//     dev/octave/octave_pv). That needs an FFT you can pause between steps.
//   CMSIS is ~2-3x faster per FFT; swapping it in later is an optimisation.
//
// How a real FFT of size N is done with a complex FFT of size M = N/2:
//   1. Pack the N real samples as M complex ones: z[n] = x[2n] + i x[2n+1].
//      In memory that is the same float array, so packing is free.
//   2. Complex FFT of z (bit-reverse the order, then log2(M) "passes" of
//      butterflies, the classic radix-2 decimation-in-time algorithm).
//   3. Untangle the spectra of the even and odd samples (E and O) from the
//      result and combine them: X[k] = E[k] + e^(-2 pi i k/N) O[k].
// The inverse runs the same steps backwards. An inverse complex FFT is a
// forward one on conjugated data: ifft(Z) = conj(fft(conj(Z))) / M.
//
// Layout: `buf` holds M complex numbers as interleaved floats (re, im, ...).
// Spectra X[0..N/2] are kept separately as N/2 + 1 complex numbers.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "fx/dsp.h"

namespace fx {

struct Complex {
  float re = 0.0f, im = 0.0f;
};
inline Complex operator+(Complex a, Complex b) { return {a.re + b.re, a.im + b.im}; }
inline Complex operator-(Complex a, Complex b) { return {a.re - b.re, a.im - b.im}; }
inline Complex operator*(Complex a, Complex b) {
  return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}
inline Complex operator*(float s, Complex a) { return {s * a.re, s * a.im}; }
inline Complex Conj(Complex a) { return {a.re, -a.im}; }
inline float Norm2(Complex a) { return a.re * a.re + a.im * a.im; }

// kMaxN: the largest real FFT size this instance supports. Smaller power-of-
// two sizes reuse the same twiddle table with a stride.
template <size_t kMaxN>
class RealFft {
  static_assert((kMaxN & (kMaxN - 1)) == 0 && kMaxN >= 8, "power of two");
  static_assert(kMaxN <= 131072, "bit-reversal table is uint16_t");

 public:
  // Call once (not in the audio callback: it uses sin/cos 2N times).
  void InitTables() {
    for (size_t k = 0; k < kMaxN / 2; ++k) {
      const double a = -2.0 * 3.14159265358979323846 * double(k) / double(kMaxN);
      twiddle_[k] = {float(std::cos(a)), float(std::sin(a))};
    }
  }

  // Select the working size N (power of two, 8..kMaxN). Cheap.
  void SetSize(size_t n) {
    n_ = n;
    m_ = n / 2;
    log2m_ = 0;
    while ((size_t(1) << log2m_) < m_) ++log2m_;
    stride_ = kMaxN / n_;
    // Bit-reversal table for this size (a few thousand cheap operations):
    // looking it up is much faster than reversing bits on every swap.
    for (size_t i = 0; i < m_; ++i) {
      size_t r = 0, v = i;
      for (size_t b = 0; b < log2m_; ++b) {
        r = (r << 1) | (v & 1);
        v >>= 1;
      }
      reverse_[i] = uint16_t(r);
    }
  }
  size_t Size() const { return n_; }
  size_t Half() const { return m_; }
  int Passes() const { return int(log2m_); }

  // e^(-2 pi i k / N) for 0 <= k < N/2.
  Complex Twiddle(size_t k) const { return twiddle_[k * stride_]; }

  // ---- Step functions (each works on a sub-range so it can be paced) ----

  // Bit-reversal permutation of the M complex values in buf, for indices
  // [begin, end). Every pair is swapped once (by its smaller index).
  void PermuteStep(float* buf, size_t begin, size_t end) const {
    for (size_t i = begin; i < end; ++i) {
      const size_t r = reverse_[i];
      if (r > i) {
        Swap(buf[2 * i], buf[2 * r]);
        Swap(buf[2 * i + 1], buf[2 * r + 1]);
      }
    }
  }

  // Butterflies [begin, end) of pass `p` (0 .. Passes()-1). Each pass has
  // M/2 butterflies. Pass p combines pairs of FFTs of size 2^p into 2^(p+1).
  void PassStep(float* buf, int p, size_t begin, size_t end) const {
    const size_t half = size_t(1) << p;
    // Twiddle for butterfly j of a 2*half-point FFT: e^(-2 pi i j / (2 half)).
    const size_t tw_step = (kMaxN / 2) >> p;  // in units of the kMaxN table
    for (size_t b = begin; b < end; ++b) {
      const size_t j = b & (half - 1);
      const size_t i0 = ((b >> p) << (p + 1)) + j;
      const size_t i1 = i0 + half;
      const Complex w = twiddle_[j * tw_step];
      const Complex a = {buf[2 * i0], buf[2 * i0 + 1]};
      const Complex x = {buf[2 * i1], buf[2 * i1 + 1]};
      const Complex t = w * x;
      buf[2 * i0] = a.re + t.re;
      buf[2 * i0 + 1] = a.im + t.im;
      buf[2 * i1] = a.re - t.re;
      buf[2 * i1 + 1] = a.im - t.im;
    }
  }

  // After a forward complex FFT of the packed real signal: write the real
  // signal's spectrum X[k] for k in [begin, end) (k runs 0 .. M inclusive).
  void ForwardUnpackStep(const float* buf, Complex* spec, size_t begin,
                         size_t end) const {
    for (size_t k = begin; k < end; ++k) {
      const size_t k0 = k % m_;
      const size_t k1 = (m_ - k) % m_;
      const Complex zk = {buf[2 * k0], buf[2 * k0 + 1]};
      const Complex zc = Conj({buf[2 * k1], buf[2 * k1 + 1]});
      const Complex e = 0.5f * (zk + zc);            // spectrum of x[even]
      const Complex d = 0.5f * (zk - zc);
      const Complex o = {d.im, -d.re};               // d / i: spectrum of x[odd]
      const Complex w = k < m_ ? Twiddle(k) : Complex{-1.0f, 0.0f};
      spec[k] = e + w * o;
    }
  }

  // Before the inverse: turn the spectrum X[0..M] back into the conjugated
  // packed complex spectrum, for k in [begin, end) (k runs 0 .. M-1).
  void InversePackStep(const Complex* spec, float* buf, size_t begin,
                       size_t end) const {
    for (size_t k = begin; k < end; ++k) {
      const Complex xk = spec[k];
      const Complex xc = Conj(spec[m_ - k]);
      const Complex e = 0.5f * (xk + xc);
      const Complex o = 0.5f * ((xk - xc) * Conj(Twiddle(k)));
      // Z = E + iO; store conj(Z) so a *forward* FFT computes the inverse.
      const Complex z = {e.re - o.im, e.im + o.re};
      buf[2 * k] = z.re;
      buf[2 * k + 1] = -z.im;
    }
  }

  // After the forward FFT of conj(Z): real output sample i (0 .. N-1).
  // Includes the 1/M scaling and the final conjugate.
  float InverseSample(const float* buf, size_t i) const {
    const float v = buf[i] / float(m_);
    return (i & 1) ? -v : v;
  }

  // ---- Whole transforms in one call ----
  // These do not need pacing, so they use AllPasses(): the same
  // butterflies as PassStep, with the loops arranged so the index maths
  // and the trivial twiddles (1 and -i) of the first two passes cost
  // nothing. About half the instructions of calling PassStep.
  void Forward(float* buf, Complex* spec) const {
    PermuteStep(buf, 0, m_);
    AllPasses(buf);
    ForwardUnpackStep(buf, spec, 0, m_ + 1);
  }
  // spec -> buf; afterwards read samples with InverseSample(buf, i).
  void Inverse(const Complex* spec, float* buf) const {
    InversePackStep(spec, buf, 0, m_);
    PermuteStep(buf, 0, m_);
    AllPasses(buf);
  }

  // Every butterfly pass over bit-reversed data, unpaced.
  void AllPasses(float* buf) const {
    // Passes 0 and 1 together (a radix-4 step): each group of 4 values
    // combines with twiddles 1 and -i only, so no multiplies.
    if (m_ >= 4) {
      for (size_t g = 0; g < m_; g += 4) {
        float* z = buf + 2 * g;
        const float a0r = z[0] + z[2], a0i = z[1] + z[3];  // pass 0, pair (0,1)
        const float a1r = z[0] - z[2], a1i = z[1] - z[3];
        const float a2r = z[4] + z[6], a2i = z[5] + z[7];  // pass 0, pair (2,3)
        const float a3r = z[4] - z[6], a3i = z[5] - z[7];
        z[0] = a0r + a2r, z[1] = a0i + a2i;  // pass 1, twiddle 1
        z[4] = a0r - a2r, z[5] = a0i - a2i;
        z[2] = a1r + a3i, z[3] = a1i - a3r;  // pass 1, twiddle -i: -i(x) = (x.im, -x.re)
        z[6] = a1r - a3i, z[7] = a1i + a3r;
      }
    } else {
      for (int p = 0; p < Passes(); ++p) PassStep(buf, p, 0, m_ / 2);
      return;
    }
    for (size_t p = 2; p < log2m_; ++p) {
      const size_t half = size_t(1) << p;
      const size_t tw_step = (kMaxN / 2) >> p;
      for (size_t g = 0; g < m_; g += 2 * half) {
        float* lo = buf + 2 * g;
        float* hi = lo + 2 * half;
        const Complex* w = twiddle_;
        for (size_t j = 0; j < half; ++j, w += tw_step) {
          const float xr = hi[2 * j], xi = hi[2 * j + 1];
          const float tr = w->re * xr - w->im * xi, ti = w->re * xi + w->im * xr;
          const float ar = lo[2 * j], ai = lo[2 * j + 1];
          lo[2 * j] = ar + tr, lo[2 * j + 1] = ai + ti;
          hi[2 * j] = ar - tr, hi[2 * j + 1] = ai - ti;
        }
      }
    }
  }

 private:
  static void Swap(float& a, float& b) {
    const float t = a;
    a = b;
    b = t;
  }
  Complex twiddle_[kMaxN / 2];
  uint16_t reverse_[kMaxN / 2];
  size_t n_ = kMaxN, m_ = kMaxN / 2, log2m_ = 0, stride_ = 1;
};

}  // namespace fx

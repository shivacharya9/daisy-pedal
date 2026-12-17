// ssm_shift.h: the Signalsmith Stretch-style octave shifter of octave_ssm
// (v8b), as a reusable engine. See dev/octave/octave_ssm/effect.h for the
// idea and what had to change for our low-delay window.
//
// Signalsmith Stretch: Geraint Luff, MIT licence, (c) 2022 Signalsmith
// Audio Ltd., github.com/Signalsmith-Audio/signalsmith-stretch. Ideas
// re-implemented here, no code copied verbatim.
#pragma once
#include "fx/stft_octave.h"

namespace fx::stft_octave {

// N: FFT size. Tag: makes the static buffers unique to one effect.
template <size_t N, class Tag>
class SsmShifter {
 public:
  static constexpr size_t kBins = N / 2 + 1;
  static constexpr float kPeakFloor = 1e-6f;  // -60 dB (energy)

  void Reset() { std::memset(voice_, 0, sizeof(voice_)); }

  // Level of the octave downs made from upper harmonics (1 = all partials
  // are shifted, as before; 0 = only each note's fundamental). See
  // MarkHarmonics().
  void SetHarmonicLevel(float h) { harm_level_ = h; }
  // false = the octave-up voice is not made (another engine makes it).
  void EnableUp(bool on) { up_on_ = on; }

  // cur: this frame's spectrum (possibly masked); prev: last frame's
  // (only its phase is used). gain[v][b]: level of voice v at output bin b
  // is gain_of(v, u * bin_hz) with u the input bin; passed as levels plus
  // a callable sub_cut(input_hz, output_hz) giving the octave downs'
  // weight (by the input partial and/or the output frequency, e.g. an EQ).
  // Adds all voices into out[].
  template <class SubCut>
  void Process(const Complex* cur, const Complex* prev, size_t hop, size_t top, const float* level,
               float bin_hz, const SubCut& sub_cut, Complex* out) {
    const float bin_adv = kTwoPi * float(hop) / float(N);  // phase per frame per bin of frequency
    // Only bins up to `top` carry input (the rest are zero), so the
    // per-bin analysis stops there.
    const size_t last = std::min(top + 1, kBins - 1);
    // Everything below only looks at bins up to `last` (+1 for
    // interpolation); the rest of the spectrum is silent by construction.
    const size_t lim = std::min(last + 1, kBins - 1);
    for (size_t k = 0; k <= lim; ++k) {
      const bool keep = k >= 1 && k <= top;
      energy_[k] = keep ? Norm2(cur[k]) : 0.0f;
      const float amp = std::sqrt(energy_[k]);
      // The input's phase as a unit arrow (interpolated between bins
      // below, which is cheaper than interpolating angles).
      unit_[k] = amp > 0.0f ? (1.0f / amp) * cur[k] : Complex{1.0f, 0.0f};
    }
    for (size_t k = lim + 1; k < kBins; ++k) energy_[k] = 0.0f, unit_[k] = {1.0f, 0.0f};
    for (size_t k = 0; k < kBins; ++k) out[k] = {};
    // The measured frequency (an atan2 per bin) is only needed next to
    // peaks, so it is worked out on demand (IFreqAt) instead of for every
    // bin: this was the biggest cost of the shifter.
    cur_ = cur;
    prev_ = prev;
    bin_adv_ = bin_adv;
    last_ = last;
    ++stamp_;
    SmoothEnergy(float(N) / float(hop), lim);
    const size_t n = FindPeaks(lim);
    MarkHarmonics(n);
    if (n == 0) harm_[0] = 1.0f;
    for (int v = 0; v < kVoices; ++v) {
      if (v == 1 && !up_on_) continue;
      const float r = kRatio[v];
      // Output bins above r x the input limit can only hold leakage.
      const size_t bmax = std::min(kBins - 1, size_t(r * float(top)) + 8);
      MakeMap(n, r, bmax + 1);
      Complex* s = voice_[v];
      for (size_t b = 0; b <= bmax; ++b)
        pred_energy_[b] = Lerp(energy_, map_[b]) * std::fmax(0.0f, grad_[b]);
      // 1. Each peak's reference phase. Time prediction: last frame's
      //    output at bins near the peak, advanced at their output
      //    frequency (measured input frequency at u, plus the map's
      //    offset b - u), each turned back by the input's phase there and
      //    summed (louder bins count more). The octave downs squeeze the
      //    peaks closer together, so there only the peak's own bin is used.
      const long half = r < 1.0f ? 0 : 2;
      for (size_t p = 0; p < n; ++p) {
        Complex ref = {};
        const long c = std::lround(peak_out_[p]);
        for (long b = c - half; b <= c + half; ++b) {
          if (b < 0 || b > long(bmax) || pred_energy_[b] <= 0.0f || Norm2(s[b]) <= 0.0f) continue;
          const float u = map_[b];
          const Complex t = s[b] * Polar(1.0f, bin_adv * (IFreqAt(u) + float(b) - u));
          ref = ref + MulConj(t, UnitAt(u));
        }
        const float m = Norm2(ref);
        ref_[p] = m > 1e-30f ? (1.0f / std::sqrt(m)) * ref : Complex{1.0f, 0.0f};
      }
      // 2. Phase locking (after Laroche & Dolson's "identity" locking, as
      //    in v1/v7): each output bin takes its nearest peak's reference
      //    phase plus the input's own phase at its input position, so a
      //    note's bins stay in step. (Letting every bin run on its own
      //    time prediction, as Signalsmith Stretch does with its votes,
      //    let the bins of one note drift apart and partly cancel with our
      //    low-delay window, worse the smaller the hop.)
      size_t p = 0;
      for (size_t b = 0; b <= bmax; ++b) {
        while (p + 1 < n && float(b) > 0.5f * (peak_out_[p] + peak_out_[p + 1])) ++p;
        if (pred_energy_[b] <= 0.0f) {
          s[b] = {};
          continue;
        }
        const float u = map_[b];
        const Complex z = n > 0 ? ref_[p] * UnitAt(u) : UnitAt(u);
        s[b] = std::sqrt(pred_energy_[b]) * z;
        const float g = level[v] * (v == 1 ? 1.0f : sub_cut(u * bin_hz, float(b) * bin_hz) * harm_[p]);
        out[b] = out[b] + g * s[b];
      }
      for (size_t b = bmax + 1; b < kBins; ++b) s[b] = {};
    }
    out[0] = out[kBins - 1] = {};
  }

 private:
  // The input's phase at fractional bin u, as a unit arrow (normalised
  // linear interpolation of the neighbouring bins' arrows).
  static Complex UnitAt(float u) {
    if (u < 0.0f || u >= float(kBins - 1)) return {1.0f, 0.0f};
    const size_t i = size_t(u);
    const float f = u - float(i);
    const Complex z = (1.0f - f) * unit_[i] + f * unit_[i + 1];
    const float m = Norm2(z);
    return m > 1e-30f ? (1.0f / std::sqrt(m)) * z : unit_[i];
  }

  // Measured frequency (in bins) at bin k, from the phase advance since
  // the last frame; cached for the rest of this frame.
  float IFreq(size_t k) {
    if (seen_[k] != stamp_) {
      seen_[k] = stamp_;
      ifreq_[k] = k <= last_ ? float(k) + WrapPi(Arg(MulConj(cur_[k], prev_[k])) -
                                                 bin_adv_ * float(k)) / bin_adv_
                             : float(k);
    }
    return ifreq_[k];
  }
  float IFreqAt(float u) {
    if (u < 0.0f || u >= float(kBins - 1)) return 0.0f;
    const size_t i = size_t(u);
    const float f = u - float(i);
    const float a = IFreq(i);
    return a + f * (IFreq(i + 1) - a);
  }

  static float Lerp(const float* a, float u) {
    if (u < 0.0f || u >= float(kBins - 1)) return 0.0f;
    const size_t i = size_t(u);
    const float f = u - float(i);
    return a[i] + f * (a[i + 1] - a[i]);
  }

  // Two passes (down then up) of a one-pole smoother across bins.
  // Bins above `lim` have no energy, so starting the downward pass there
  // gives the same result as starting at the top.
  static void SmoothEnergy(float smoothing_bins, size_t lim) {
    const float slew = 1.0f / (1.0f + 0.5f * smoothing_bins);
    float e = 0.0f;
    for (size_t b = lim + 1; b-- > 0;) smooth_[b] = e += (energy_[b] - e) * slew;
    for (size_t b = 0; b <= lim; ++b) smooth_[b] = e += (smooth_[b] - e) * slew;
  }

  // Peaks = runs of bins above the smoothed energy; centre = the run's
  // energy-weighted average bin. Our low-delay window has high sidelobes,
  // which would make many tiny false peaks, so a run only counts if it
  // reaches 60 dB below the loudest bin (not in Signalsmith Stretch).
  static size_t FindPeaks(size_t lim) {
    float loudest = 0.0f;
    for (size_t b = 0; b <= lim; ++b) loudest = std::fmax(loudest, energy_[b]);
    const float floor = kPeakFloor * loudest;
    size_t n = 0;
    for (size_t b = 0; b <= lim;) {
      if (energy_[b] > smooth_[b] && energy_[b] > 0.0f) {
        float bsum = 0.0f, esum = 0.0f, emax = 0.0f;
        while (b <= lim && energy_[b] > smooth_[b]) {
          bsum += float(b) * energy_[b];
          esum += energy_[b];
          emax = std::fmax(emax, energy_[b]);
          ++b;
        }
        if (emax > floor) peak_e_[n] = emax, peak_in_[n++] = bsum / esum;
      }
      ++b;
    }
    return n;
  }

  // Which peaks are upper harmonics of a lower peak (frequency within 2.5%
  // of 2x, 3x, ... 8x a peak no more than 30 dB below the loudest).
  // Octave-down of a harmonic lands on or between the note's own lower
  // harmonics (h/2 x f0), which thickens and muddies the sub; an analog
  // octave divider only ever divides the fundamental. harm_[p] is the gain
  // for the octave downs made from peak p.
  void MarkHarmonics(size_t n) {
    float loudest = 0.0f;
    for (size_t p = 0; p < n; ++p) loudest = std::fmax(loudest, peak_e_[p]);
    for (size_t p = 0; p < n; ++p) {
      harm_[p] = 1.0f;
      if (harm_level_ >= 1.0f) continue;
      for (size_t q = 0; q < p; ++q) {
        if (peak_e_[q] < 1e-3f * loudest || harm_[q] < 1.0f) continue;  // q must be a fundamental
        const float ratio = peak_in_[p] / peak_in_[q];
        if (ratio > 8.5f) continue;
        const float k = std::nearbyint(ratio);
        if (k >= 2.0f && std::fabs(ratio - k) < 0.025f * k) {
          harm_[p] = harm_level_;
          break;
        }
      }
    }
  }

  // Output bin -> fractional input bin: r x each peak at the peaks,
  // smoothstep between them, constant offset beyond the first and last.
  // Only output bins below `end` are filled (the voice stops at bmax).
  static void MakeMap(size_t n, float r, size_t end) {
    end = std::min(end, kBins);
    for (size_t p = 0; p < n; ++p) peak_out_[p] = r * peak_in_[p];
    if (n == 0) {
      for (size_t b = 0; b < end; ++b) map_[b] = float(b), grad_[b] = 1.0f;
      return;
    }
    const float bottom = peak_in_[0] - peak_out_[0];
    for (size_t b = 0; b < end && float(b) < peak_out_[0]; ++b)
      map_[b] = float(b) + bottom, grad_[b] = 1.0f;
    for (size_t p = 1; p < n; ++p) {
      const float range = 1.0f / (peak_out_[p] - peak_out_[p - 1]);
      const float off = peak_in_[p - 1] - peak_out_[p - 1];
      const float scale = peak_in_[p] - peak_out_[p] - off;
      const size_t b0 = size_t(std::ceil(peak_out_[p - 1]));
      const size_t b1 = std::min(end, size_t(std::ceil(peak_out_[p])));
      for (size_t b = b0; b < b1; ++b) {
        const float x = (float(b) - peak_out_[p - 1]) * range;
        map_[b] = float(b) + off + x * x * (3.0f - 2.0f * x) * scale;
        grad_[b] = 1.0f + 6.0f * x * (1.0f - x) * scale * range;
      }
    }
    const float last = peak_in_[n - 1] - peak_out_[n - 1];
    for (size_t b = size_t(std::max(0.0f, peak_out_[n - 1])); b < end; ++b)
      map_[b] = float(b) + last, grad_[b] = 1.0f;
  }

  static inline float energy_[kBins], ifreq_[kBins];
  static inline float smooth_[kBins], pred_energy_[kBins], map_[kBins], grad_[kBins];
  static inline Complex unit_[kBins];
  static inline float peak_in_[kBins / 2 + 1], peak_out_[kBins / 2 + 1];
  static inline Complex voice_[kVoices][kBins], ref_[kBins / 2 + 1];
  static inline uint32_t seen_[kBins];
  static inline float peak_e_[kBins / 2 + 1], harm_[kBins / 2 + 1];
  float harm_level_ = 1.0f;
  bool up_on_ = true;
  const Complex *cur_ = nullptr, *prev_ = nullptr;
  float bin_adv_ = 1.0f;
  size_t last_ = 0;
  uint32_t stamp_ = 0;
};

}  // namespace fx::stft_octave

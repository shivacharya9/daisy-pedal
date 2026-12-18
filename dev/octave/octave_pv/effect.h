// octave_pv: polyphonic octave down + octave up with a phase vocoder.
// Version 1 of the poly-octave comparison (see README.md for the others).
//
// THE IDEA
// A phase vocoder (PV) chops the guitar into overlapping windows ("frames"),
// takes the FFT of each one, edits the spectrum, inverse-FFTs it and adds
// the frames back together ("overlap-add"). Every note in a chord shows up
// as its own peak in the spectrum, so moving each peak to half or double its
// frequency gives octaves for chords, not just single notes. That is what
// makes it "polyphonic" without any pitch detection.
//
//   in --+------------------------------------------- x dry ------> + -> limit -> out
//        |                                                         ^
//        +-> [ring] -> window -> FFT -> find peaks -> shift each --+
//                                        peak region to f/2 and 2f
//                                        -> IFFT -> window -> overlap-add
//
// Frame size N is set by Toggle 1 (1024 / 2048 / 4096), the hop is N/4
// ("4x overlap": every input sample is in 4 frames). Toggle 2 is a low cut
// on what feeds the octave-down voice (see SubLowCut()).
//
// WHY PEAKS, NOT BINS (Laroche & Dolson 1999, "New phase-vocoder techniques
// for pitch-shifting, harmonizing and other exotic effects")
// The textbook PV re-computes the phase of every bin on its own. Bins that
// belong to the same note then drift apart in phase, which sounds "phasey",
// like it is underwater. Here we instead:
//   1. find the peaks (local maxima of |X|), one per partial of each note;
//   2. give each peak a "region of influence": the bins halfway to its
//      neighbouring peaks;
//   3. copy the whole region, unchanged in shape, to its new place
//      (f -> f/2 for the sub, f -> 2f for the up octave);
//   4. rotate the region by a phase theta that grows by (r - 1) * w * H per
//      frame (r = 0.5 or 2, w = the peak's true frequency, H = hop). The
//      region's own phase already advances by w * H per frame, so the copy
//      advances by r * w * H: exactly the right speed for the new pitch.
// The peak's true frequency w comes from how much its phase moved since the
// previous frame (the "phase vocoder" part): a bin only says "somewhere
// near k * 48000 / N Hz", the phase change pins it down.
// Only peaks need trig (one atan2, two sin/cos), so this is also cheaper.
//
// THE COSTS (why later versions exist)
// - Latency: a frame must be complete before it can be analysed, so the
//   octaves come out N + H samples late: 27 / 53 / 107 ms. The dry signal is
//   not delayed. Small N is quicker but cannot separate low notes (bins are
//   47 / 23 / 12 Hz apart and a peak is ~4 bins wide).
// - Transients are smeared over a whole frame: pick attacks get softer.
// - CPU comes in bursts: one frame (2 FFTs + peak work) every hop. Doing it
//   all at once would take most of a 1 ms audio block, so the work is split
//   into ~100 small steps and *paced* across the hop. That pacing is why the
//   latency is N + H instead of N.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/fft.h"
#include "fx/platform.h"
#include "fx/smooth.h"

namespace fx::octave_pv {

constexpr size_t kMaxN = 4096;
constexpr size_t kMaxBins = kMaxN / 2 + 1;
constexpr size_t kRing = 2 * kMaxN;  // >= N + H: input history and output OLA
constexpr size_t kRingMask = kRing - 1;
constexpr size_t kMaxPeaks = kMaxBins / 3 + 1;  // peaks are >= 3 bins apart
// Peaks quieter than this (relative to a full-scale sine) are ignored.
constexpr float kPeakFloor = 1e-9f;  // power, i.e. -90 dB
// Two shifts, the "voices": index 0 = octave down, 1 = octave up.
constexpr int kVoices = 2;
constexpr float kRatio[kVoices] = {0.5f, 2.0f};

// Big, sequentially accessed buffers live in SDRAM (see core/fx/platform.h).
static FX_SDRAM float g_in_ring[kRing];     // input history
static FX_SDRAM float g_ola[kRing];         // overlap-add output accumulator
static FX_SDRAM Complex g_spec_a[kMaxBins]; // this frame's / last frame's
static FX_SDRAM Complex g_spec_b[kMaxBins]; //   spectrum (swapped each hop)
static FX_SDRAM Complex g_out_spec[kMaxBins];  // the shifted spectrum
// Per-bin phase rotation theta of the region each bin belonged to, for this
// and the last frame, per voice. Lets a peak continue its predecessor's theta.
static FX_SDRAM float g_theta[2][kVoices][kMaxBins];

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "octave_pv",
        "Polyphonic octave down + up, phase vocoder (v1). Octaves lag N+H.",
        {"Dry level (0 to 100%)", "Octave down level (0 to 100%)",
         "Octave up level (0 to 100%)", nullptr, nullptr, nullptr},
        {"Frame: up=1024 (27 ms) mid=2048 (53 ms) down=4096 (107 ms)",
         "Sub low cut: up=off mid=120 Hz down=200 Hz", nullptr},
        nullptr,
        0.3f,  // the last frame drains out of the overlap-add within ~0.2 s
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    fft_.InitTables();
    dry_.Init(sr_, 20.0f, 0.5f);
    gain_[0].Init(sr_, 20.0f, 0.5f);
    gain_[1].Init(sr_, 20.0f, 0.5f);
    switch_fade_.Init(sr_, 2.0f, 1.0f);
    Configure(2048);
    requested_n_ = n_;
  }

  void SetControls(const Controls& c) override {
    dry_.SetTarget(MapLin(c.knob[0], 0.0f, 1.0f));
    gain_[0].SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    gain_[1].SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    static constexpr size_t kSizes[3] = {1024, 2048, 4096};
    requested_n_ = kSizes[int(c.toggle[0])];
    static constexpr float kLowCut[3] = {0.0f, 120.0f, 200.0f};
    sub_low_cut_hz_ = kLowCut[int(c.toggle[1])];
    // Changing N means starting the PV over. Fade the octaves out first
    // (a few ms) so the restart does not click.
    switch_fade_.SetTarget(requested_n_ == n_ ? 1.0f : 0.0f);
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    for (size_t i = 0; i < n; ++i) {
      const float x = 0.5f * (in_l[i] + in_r[i]);
      g_in_ring[t_ & kRingMask] = x;
      ++t_;

      // Every H samples a new frame is complete: finish the previous
      // frame's work (normally already done by the pacing) and start one.
      if (++hop_count_ == hop_) {
        FinishJob();
        StartJob();
        hop_count_ = 0;
      } else {
        Pace();
      }

      const size_t o = (t_ - 1) & kRingMask;
      const float octaves = g_ola[o] * switch_fade_.Next();
      g_ola[o] = 0.0f;  // consumed: ready for frames to add into again

      if (requested_n_ != n_ && switch_fade_.Value() < 1e-4f) Configure(requested_n_);

      const float dry = dry_.Next();
      gain_[0].Next();
      gain_[1].Next();
      out_l[i] = SoftLimit(dry * in_l[i] + octaves);
      out_r[i] = SoftLimit(dry * in_r[i] + octaves);
    }
  }

  // For tests: how many samples the octaves lag the input.
  size_t LatencySamples() const { return n_ + hop_ - 1; }
  size_t FrameSize() const { return n_; }

 private:
  // ---- The frame job, as a list of small paced steps --------------------
  enum class Task : uint8_t {
    kWindow,        // ring -> window -> zero-phase shift -> buf    (per sample)
    kPermute,       // FFT bit-reversal                             (per index)
    kPass,          // FFT butterflies                              (per butterfly)
    kUnpack,        // FFT -> spectrum, also clears out_spec        (per bin)
    kFindPeaks,     //                                              (per bin)
    kShiftPeaks,    // copy each region to f/2 and 2f               (per peak)
    kInvPack,       // out_spec -> buf for the inverse FFT          (per bin)
    kInvPermute,
    kInvPass,
    kOverlapAdd,    // buf -> window -> add into g_ola              (per sample)
  };
  struct Stage {
    Task task;
    int pass;     // which FFT pass (kPass / kInvPass)
    size_t count; // units of work
    size_t chunk; // units per step: each step is roughly 3-6k CPU cycles
  };

  void Configure(size_t n) {
    n_ = n;
    hop_ = n / 4;
    bins_ = n / 2 + 1;
    fft_.SetSize(n);
    // 4x overlap of a Hann analysis window and a Hann synthesis window adds
    // up to a constant 1.5, so divide by that to get unity gain.
    ola_gain_ = 1.0f / 1.5f;
    std::memset(g_in_ring, 0, sizeof(g_in_ring));
    std::memset(g_ola, 0, sizeof(g_ola));
    for (size_t k = 0; k < kMaxBins; ++k) g_spec_a[k] = g_spec_b[k] = {};
    std::memset(g_theta, 0, sizeof(g_theta));
    cur_ = g_spec_a;
    prev_ = g_spec_b;
    theta_cur_ = 0;
    t_ = 0;
    hop_count_ = 0;
    job_active_ = false;

    const size_t m = n / 2;
    num_stages_ = 0;
    auto add = [&](Task t, int pass, size_t count, size_t chunk) {
      stages_[num_stages_++] = {t, pass, count, chunk};
    };
    add(Task::kWindow, 0, n, 256);
    add(Task::kPermute, 0, m, 256);
    for (int p = 0; p < fft_.Passes(); ++p) add(Task::kPass, p, m / 2, 256);
    add(Task::kUnpack, 0, bins_, 64);
    add(Task::kFindPeaks, 0, bins_, 64);
    add(Task::kShiftPeaks, 0, kMaxPeaks, 4);  // count set once peaks are known
    add(Task::kInvPack, 0, m, 128);
    add(Task::kInvPermute, 0, m, 256);
    for (int p = 0; p < fft_.Passes(); ++p) add(Task::kInvPass, p, m / 2, 256);
    add(Task::kOverlapAdd, 0, n, 256);
    // Upper bound on steps per frame (the peak stage is counted at its
    // maximum), used to pace the work evenly across the hop.
    total_steps_ = 0;
    for (size_t s = 0; s < num_stages_; ++s)
      total_steps_ += (stages_[s].count + stages_[s].chunk - 1) / stages_[s].chunk;
    if (requested_n_ == n_) switch_fade_.SetTarget(1.0f);
  }

  void StartJob() {
    frame_end_ = t_;
    stage_ = 0;
    unit_ = 0;
    steps_done_ = 0;
    stages_[StageIndex(Task::kShiftPeaks)].count = kMaxPeaks;
    // Knob gains are sampled once per frame; overlap-add crossfades frames,
    // so a gain change still glides over ~N samples instead of clicking.
    for (int v = 0; v < kVoices; ++v) frame_gain_[v] = gain_[v].Value();
    job_active_ = true;
  }

  // Do enough steps that the job is (steps/total) as far along as the hop
  // is (hop_count/hop). Integer cross-multiplication avoids a division.
  void Pace() {
    while (job_active_ && steps_done_ * hop_ < hop_count_ * total_steps_) Step();
  }
  void FinishJob() {
    while (job_active_) Step();
  }

  size_t StageIndex(Task t) const {
    for (size_t s = 0; s < num_stages_; ++s)
      if (stages_[s].task == t) return s;
    return 0;
  }

  void Step() {
    Stage& st = stages_[stage_];
    const size_t b = unit_;
    const size_t e = b + st.chunk < st.count ? b + st.chunk : st.count;
    switch (st.task) {
      case Task::kWindow: WindowStep(b, e); break;
      case Task::kPermute:
      case Task::kInvPermute: fft_.PermuteStep(buf_, b, e); break;
      case Task::kPass:
      case Task::kInvPass: fft_.PassStep(buf_, st.pass, b, e); break;
      case Task::kUnpack:
        fft_.ForwardUnpackStep(buf_, cur_, b, e);
        for (size_t k = b; k < e; ++k) g_out_spec[k] = {};
        break;
      case Task::kFindPeaks: FindPeaksStep(b, e); break;
      case Task::kShiftPeaks: ShiftPeaksStep(b, e); break;
      case Task::kInvPack: fft_.InversePackStep(g_out_spec, buf_, b, e); break;
      case Task::kOverlapAdd: OverlapAddStep(b, e); break;
    }
    ++steps_done_;
    unit_ = e;
    if (unit_ >= st.count) {
      unit_ = 0;
      if (st.task == Task::kFindPeaks)
        stages_[stage_ + 1].count = num_peaks_;  // now we know
      if (++stage_ == num_stages_) EndJob();
    }
  }

  void EndJob() {
    job_active_ = false;
    // This frame's spectrum and thetas become "previous" for the next one.
    Complex* t = prev_;
    prev_ = cur_;
    cur_ = t;
    theta_cur_ ^= 1;
  }

  // Hann window value w[i] = 0.5 - 0.5 cos(2 pi i / N), from the FFT's
  // twiddle table instead of calling cos() for every sample.
  float Hann(size_t i) const {
    const size_t half = n_ / 2;
    const size_t k = i < half ? i : n_ - i;
    const float c = k < half ? fft_.Twiddle(k).re : -1.0f;
    return 0.5f - 0.5f * c;
  }

  // Window the newest N input samples into buf_. The frame is rotated by
  // N/2 ("zero-phase windowing") so that phases are measured at the frame
  // *centre*: then a peak's neighbouring bins all share its phase, and a
  // region can be moved to other bins without fixing up each bin's phase.
  void WindowStep(size_t b, size_t e) {
    const size_t start = frame_end_ - n_;
    for (size_t i = b; i < e; ++i) {
      const float x = g_in_ring[(start + i) & kRingMask] * Hann(i);
      buf_[(i + n_ / 2) & (n_ - 1)] = x;
    }
  }

  // A peak is a bin louder than its two neighbours on each side.
  void FindPeaksStep(size_t b, size_t e) {
    if (b == 0) num_peaks_ = 0;
    // A full-scale sine has |X| = N/4 at its peak; scale power to that.
    const float norm = 16.0f / float(n_ * n_);
    for (size_t k = b < 2 ? 2 : b; k < e && k + 2 < bins_; ++k) {
      const float p = Norm2(cur_[k]);
      if (p * norm < kPeakFloor) continue;
      if (p > Norm2(cur_[k - 1]) && p >= Norm2(cur_[k + 1]) &&
          p > Norm2(cur_[k - 2]) && p >= Norm2(cur_[k + 2]))
        peaks_[num_peaks_++] = uint16_t(k);
    }
  }

  void ShiftPeaksStep(size_t b, size_t e) {
    const float two_pi_over_n = kTwoPi / float(n_);
    const float hop = float(hop_);
    float* theta_prev[kVoices] = {g_theta[theta_cur_ ^ 1][0], g_theta[theta_cur_ ^ 1][1]};
    float* theta_now[kVoices] = {g_theta[theta_cur_][0], g_theta[theta_cur_][1]};

    for (size_t p = b; p < e; ++p) {
      const size_t kp = peaks_[p];
      // Region of influence: halfway to the neighbouring peaks.
      const size_t lo = p == 0 ? 1 : (peaks_[p - 1] + kp) / 2 + 1;
      const size_t hi = p + 1 == num_peaks_ ? bins_ - 2 : (kp + peaks_[p + 1]) / 2;

      // True frequency from the phase advance since the last frame.
      // Expected advance for bin kp is 2 pi kp H / N; the remainder, wrapped
      // to +-pi, says how far the real frequency is from the bin centre.
      const Complex x = cur_[kp];
      const float dphi = std::atan2(x.im * prev_[kp].re - x.re * prev_[kp].im,
                                    x.re * prev_[kp].re + x.im * prev_[kp].im);
      const float dev = WrapPi(dphi - two_pi_over_n * float(kp) * hop);
      const float w = two_pi_over_n * float(kp) + dev / hop;  // rad/sample
      const float f_bins = w / two_pi_over_n;

      for (int v = 0; v < kVoices; ++v) {
        const float r = kRatio[v];
        const long target = std::lround(f_bins * r);
        if (target < 1 || target > long(bins_) - 2) continue;
        const long shift = target - long(kp);
        const float theta = WrapPi(theta_prev[v][kp] + (r - 1.0f) * w * hop);
        float g = frame_gain_[v] * ola_gain_;
        if (v == 0) g *= SubLowCut(f_bins * sr_ / float(n_));
        const Complex rot = {g * std::cos(theta), g * std::sin(theta)};
        for (size_t k = lo; k <= hi; ++k) {
          theta_now[v][k] = theta;
          const long j = long(k) + shift;
          if (j < 1 || j > long(bins_) - 2) continue;
          g_out_spec[j] = g_out_spec[j] + rot * cur_[k];
        }
      }
    }
  }

  // Inverse FFT output -> undo the N/2 rotation -> synthesis window -> add
  // into the output ring, H samples ahead of now (the pacing allowance).
  void OverlapAddStep(size_t b, size_t e) {
    const size_t start = frame_end_ - 1 + hop_;
    for (size_t i = b; i < e; ++i) {
      const float y = fft_.InverseSample(buf_, (i + n_ / 2) & (n_ - 1));
      g_ola[(start + i) & kRingMask] += y * Hann(i);
    }
  }

  // Low cut for the octave-down voice, applied to each peak by its *input*
  // frequency f: the magnitude of a 4th-order Butterworth high-pass,
  // |H| = (f/fc)^4 / sqrt(1 + (f/fc)^8). For a steady note this is the same
  // as high-passing the input before octaving, but costs nothing (one
  // multiply per peak) and leaves the octave-up voice untouched.
  // Why: the sub of a low E fundamental lands at 41 Hz, which is mostly
  // felt, not heard, and is where the PV is least accurate (its peaks are
  // only a few bins from DC and from each other). The sub of the 2nd and
  // 3rd harmonics (82, 123 Hz) still makes the ear hear the octave down:
  // the "missing fundamental" effect.
  float SubLowCut(float f_hz) const {
    if (sub_low_cut_hz_ <= 0.0f) return 1.0f;
    const float x = f_hz / sub_low_cut_hz_;
    const float x4 = x * x * x * x;
    return x4 / std::sqrt(1.0f + x4 * x4);
  }

  static float WrapPi(float a) {
    return a - kTwoPi * std::floor((a + kPi) / kTwoPi);
  }

  float sr_ = 48000.0f;
  size_t n_ = 2048, hop_ = 512, bins_ = 1025, requested_n_ = 2048;
  float ola_gain_ = 1.0f;
  float sub_low_cut_hz_ = 0.0f;

  // FFT scratch and twiddles stay in internal RAM (this object is a global
  // in the firmware): the FFT jumps around in memory, which is slow from
  // SDRAM. Together they are 32 KB of the 512 KB internal SRAM.
  RealFft<kMaxN> fft_;
  float buf_[kMaxN];
  uint16_t peaks_[kMaxPeaks];
  size_t num_peaks_ = 0;

  Complex* cur_ = g_spec_a;
  Complex* prev_ = g_spec_b;
  int theta_cur_ = 0;

  Stage stages_[32];
  size_t num_stages_ = 0, stage_ = 0, unit_ = 0;
  size_t steps_done_ = 0, total_steps_ = 1;
  bool job_active_ = false;
  uint32_t t_ = 0;          // samples processed since Configure()
  uint32_t frame_end_ = 0;  // t_ when the current job's frame was complete
  size_t hop_count_ = 0;
  float frame_gain_[kVoices] = {0.0f, 0.0f};

  Smoothed dry_, gain_[kVoices], switch_fade_;
};

}  // namespace fx::octave_pv

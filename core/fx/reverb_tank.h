// reverb_tank.h: the reverberator shared by effects/plate and
// effects/shimmer. A 16-line feedback delay network (FDN) with a
// multichannel diffuser in front, running at 24 kHz.
//
// WHAT A REVERB HAS TO DO
// Clap in a hall and you hear a few echoes, then thousands per second, then
// a smooth noise-like decay. Two numbers say whether a digital imitation
// sounds real:
//   - echo density: how soon the separate echoes merge into a wash. Too
//     slow sounds grainy, like a rattle.
//   - modal density: how many resonances per Hz ring on. Too few and the
//     tail collapses into a handful of ringing tones: "metallic".
//
// HOW AN FDN DOES IT
// Run 16 delay lines of different lengths side by side, mix all their
// outputs together and feed the result back into all their inputs. Each
// trip multiplies the number of echoes by 16. The mixer is a Hadamard
// matrix (all entries +1 or -1, scaled by 1/4): it only shuffles energy
// between the lines, never adds or removes any, so by itself the tail would
// ring forever. (Gerzon 1971; Stautner & Puckette 1982; Jot & Chaigne 1991.)
//
// Modal density has a very simple law here: the network has exactly as many
// resonances per Hz as its delay lines add up to in SECONDS. 1.3 s of total
// delay = 1.3 resonances per Hz. That is why memory, not CPU, decides how
// good a reverb can be, and why this one runs at 24 kHz: the same RAM holds
// twice the delay. (Nothing is lost: recordings of a BigSky show nothing
// but noise above ~10 kHz in its tails, and neither does a guitar cab.)
//
// DECAY (Jot's rule)
// For a decay time T60(f), a line of length L must lose 60 L / T60(f) dB
// per trip: long lines more, short lines less. Then every resonance at a
// frequency dies at the same rate and no single tone is left ringing at the
// end. Each line gets a gain, a one-pole low-pass (highs die sooner) and a
// low shelf (lows live longer or shorter), all computed from that rule.
//
// DIFFUSER
// The lines are 30-120 ms long, so on their own the first echoes would be
// sparse. The input first goes through three rounds of "8 short delays,
// then an 8x8 Hadamard mix": 8 x 8 x 8 = 512 paths, spread over ~30 ms.
// Unlike the allpass chains of classic designs, this has no feedback, so it
// can't ring by itself. (After Geraint Luff / Signalsmith's "Let's Write a
// Reverb"; the same idea as Schlecht & Habets' scattering matrices.)
//
//  inA, inB -> [8 delays -> H8] x3 -+-> early out
//                                   +-> (+) -> 16 delays -> damping -+-> late out
//                                        ^                           |
//                                        +-------- H16 / 4 ----------+
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx/dsp.h"
#include "fx/mod_delay.h"

namespace fx {

// All delay memory in one block, shared by every reverb effect: only one
// effect runs at a time, and Init() clears it. 60000 floats = 240 KB.
// Internal RAM (the 1 MB Seed3 has no SDRAM). A build with its own memory
// map can define FX_REVERB_RAM to place it.
#ifndef FX_REVERB_RAM
#define FX_REVERB_RAM
#endif
constexpr int kReverbMemory = 60000;
inline FX_REVERB_RAM float g_reverb_memory[kReverbMemory];

struct TankDesign {
  float min_ms, max_ms;    // shortest and longest delay line
  float diffuse_ms;        // total spread of the diffuser
  float early;             // level of the diffuser's own output
  float mod_hz;            // speed of the delay modulation
};

class ReverbTank {
 public:
  static constexpr int kLines = 16;
  static constexpr int kCh = 8;     // diffuser channels
  static constexpr int kSteps = 3;  // diffuser rounds

  // Uses g_reverb_memory from `offset` on (the start is free for a
  // pre-delay). Clears it, so what was ringing is gone.
  void Init(float fs, const TankDesign& d, int offset) {
    fs_ = fs;
    d_ = d;
    int at = offset;
    // Line lengths: spread evenly on a log scale (so their ratios are all
    // alike) and moved to prime numbers, so no two lines share a rhythm.
    for (int i = 0; i < kLines; ++i) {
      const float ms = d.min_ms * std::pow(d.max_ms / d.min_ms, (float(i) + kJitter[i]) / (kLines - 1));
      line_[i].len = NextPrime(int(ms * 0.001f * fs));
      at = Place(line_[i], at, line_[i].len + kModRoom);
    }
    // Diffuser rounds: 1/7, 2/7 and 4/7 of the spread. In each, channel c
    // gets a delay in its own c-th slice, so all eight are always apart.
    for (int s = 0; s < kSteps; ++s) {
      const float span = d.diffuse_ms * 0.001f * fs * float(1 << s) / 7.0f;
      for (int c = 0; c < kCh; ++c) {
        Ring& r = diff_[s][c];
        r.len = 1 + int(span * (float(kOrder[s][c]) + 0.15f + 0.7f * Hash(8 * s + c)) / kCh);
        at = Place(r, at, r.len + 1);
      }
    }
    used_ = at;
    for (int i = 0; i < kLines / 2; ++i) {
      lfo_[i].Reset(0.7f * float(i * i));
      lfo_[i].SetRate(d.mod_hz * (0.55f + 0.13f * float(i)), fs);
    }
    std::memset(g_reverb_memory + offset, 0, sizeof(float) * size_t(at - offset));
    for (auto& l : line_) l.lp = l.low = 0.0f;
  }
  int Used() const { return used_; }
  // Total delay in the loop, in seconds = resonances per Hz.
  float ModalDensity() const {
    int n = 0;
    for (const auto& l : line_) n += l.len;
    return float(n) / fs_;
  }

  // Decay time in the middle, and how much of it the lows (below ~200 Hz)
  // and the highs (at 6 kHz) get. hold = nothing is lost at all.
  void SetDecay(float t60, float low_ratio, float high_ratio, bool hold) {
    constexpr float kRefHz = 6000.0f;
    const float c = std::cos(kTwoPi * kRefHz / fs_);
    for (auto& l : line_) {
      if (hold) {
        l.g = 1.0f;
        l.p = 0.0f;
        l.shelf = 0.0f;
        continue;
      }
      // log2(1000) = 9.966: a gain of 2^(-9.966 L / T60) is -60 dB L / T60.
      const float k = -9.965784f * float(l.len) / fs_;
      l.g = FastExp2(k / t60);
      // Low-pass y = (1-p) x + p y1, with p solved so that its gain at the
      // reference frequency is r, the extra loss the highs need.
      const float r = FastExp2(k / t60 * (1.0f / high_ratio - 1.0f)), r2 = r * r;
      const float a = 1.0f - r2, b = 1.0f - r2 * c;
      l.p = a < 1e-6f ? 0.0f : (b - std::sqrt(b * b - a * a)) / a;
      l.shelf = FastExp2(k / t60 * (1.0f / low_ratio - 1.0f)) - 1.0f;
    }
    low_a_ = 1.0f - std::exp(-kTwoPi * 200.0f / fs_);
  }

  // One 24 kHz sample. a and b are two versions of the input (they feed
  // the even and odd channels, which lean left and right). mod: how far the
  // delay lines move, in samples (0 to kMaxMod).
  void Process(float a, float b, float mod, float& out_l, float& out_r) {
    float x[kCh];
    for (int c = 0; c < kCh; c += 2) x[c] = a, x[c + 1] = b;
    float early_l = 0.0f, early_r = 0.0f;
    for (int s = 0; s < kSteps; ++s) {
      for (int c = 0; c < kCh; ++c) {
        x[c] = diff_[s][c].Swap(x[c]);
        if (kFlip[s] >> c & 1) x[c] = -x[c];
      }
      // Tapping every round, not just the last, makes the start immediate.
      // Later rounds are more spread out in time, so they need more level
      // to keep the build-up even until the delay lines take over.
      constexpr float kTap[kSteps] = {0.6f, 1.0f, 1.5f};
      early_l += kTap[s] * (x[0] + x[2] - x[4] - x[6]);
      early_r += kTap[s] * (x[1] - x[3] + x[5] - x[7]);
      Hadamard<kCh>(x, 0.35355339f);
    }

    float y[kLines];
    float late_l = 0.0f, late_r = 0.0f;
    for (int i = 0; i < kLines; i += 2) {
      Rotor& o = lfo_[i >> 1];
      o.Step();
      y[i] = line_[i].Read(mod * (1.0f + o.Cos()), low_a_);
      y[i + 1] = line_[i + 1].Read(mod * (1.0f + o.Sin()), low_a_);
      const float sign = (i >> 1) & 1 ? -1.0f : 1.0f;
      late_l += sign * y[i];
      late_r += sign * y[i + 1];
    }
    Hadamard<kLines>(y, 0.25f);
    for (int i = 0; i < kLines; ++i) line_[i].Write(y[i] + x[(i * 5 + (i >> 3)) & 7]);

    out_l = 0.35355339f * (late_l + d_.early * early_l);
    out_r = 0.35355339f * (late_r + d_.early * early_r);
  }

  static constexpr float kMaxMod = 14.0f;

 private:
  static constexpr int kModRoom = 34;  // 2 * kMaxMod + interpolation

  // A ring buffer inside g_reverb_memory.
  struct Ring {
    float* buf = g_reverb_memory;
    int size = 1, w = 0, len = 1;
    // Write x, return what was written len samples ago (len < size).
    float Swap(float x) {
      buf[w] = x;
      int r = w - len;
      if (r < 0) r += size;
      if (++w == size) w = 0;
      return buf[r];
    }
  };
  struct Line : Ring {
    float g = 0, p = 0, shelf = 0, lp = 0, low = 0;
    // The sample from len + extra ago, through this line's damping.
    float Read(float extra, float low_a) {
      const int e = int(extra);
      const float f = extra - float(e);
      int r = w - len - e;
      if (r < 0) r += size;
      const float x0 = buf[r];
      float v;
      if (extra == 0.0f) {
        v = x0;
      } else {
        // Cubic (Hermite) interpolation; see ModDelay in mod_delay.h. A
        // linear one would dull the tail a little on every trip.
        const float xm1 = buf[r + 1 == size ? 0 : r + 1];
        const int r1 = r == 0 ? size - 1 : r - 1, r2 = r1 == 0 ? size - 1 : r1 - 1;
        const float x1 = buf[r1], x2 = buf[r2];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        v = ((c3 * f + c2) * f + c1) * f + x0;
      }
      lp = FlushDenormal(v + p * (lp - v));
      low = FlushDenormal(low + low_a * (lp - low));
      return g * (lp + shelf * low);
    }
    void Write(float x) {
      buf[w] = FlushDenormal(x);
      if (++w == size) w = 0;
    }
  };

  // Hadamard matrix by butterflies: log2(N) rounds of sums and differences.
  template <int N>
  static void Hadamard(float* x, float scale) {
    for (int h = 1; h < N; h *= 2)
      for (int i = 0; i < N; i += 2 * h)
        for (int j = i; j < i + h; ++j) {
          const float u = x[j], v = x[j + h];
          x[j] = u + v;
          x[j + h] = u - v;
        }
    for (int i = 0; i < N; ++i) x[i] *= scale;
  }

  static int Place(Ring& r, int at, int size) {
    // Never reached with the designs in this repo (the tests check Used()).
    if (at + size > kReverbMemory) size = r.len = 1, at = 0;
    r.buf = g_reverb_memory + at;
    r.size = size;
    r.w = 0;
    return at + size;
  }
  static int NextPrime(int n) {
    for (n |= 1;; n += 2) {
      bool prime = true;
      for (int k = 3; k * k <= n && prime; k += 2) prime = n % k != 0;
      if (prime) return n;
    }
  }
  static float Hash(int i) {
    const uint32_t h = uint32_t(i + 1) * 2654435761u;
    return float(h >> 8) * (1.0f / 16777216.0f);
  }

  static constexpr float kJitter[kLines] = {0.0f,  0.21f, -0.13f, 0.17f, -0.24f, 0.08f, 0.27f, -0.19f,
                                            0.11f, -0.07f, 0.23f, -0.26f, 0.15f, 0.03f, -0.2f, 0.0f};
  static constexpr uint8_t kOrder[kSteps][kCh] = {{0, 1, 4, 5, 2, 3, 6, 7}, {3, 2, 6, 0, 1, 7, 4, 5}, {5, 4, 0, 1, 7, 6, 3, 2}};
  static constexpr uint8_t kFlip[kSteps] = {0x2c, 0x95, 0x63};

  Line line_[kLines];
  Ring diff_[kSteps][kCh];
  Rotor lfo_[kLines / 2];
  TankDesign d_{};
  float fs_ = 24000.0f, low_a_ = 0.05f;
  int used_ = 0;
};

}  // namespace fx

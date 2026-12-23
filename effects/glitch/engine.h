// engine.h: the sampler that every mode of `glitch` is built on.
//
// All of the modes do the same three things and differ only in timing:
//   1. keep recording the guitar into a circular buffer (Tape),
//   2. decide WHEN to replay a piece of it, WHICH piece, and HOW (rate,
//      direction, length, envelope): that part is the "algorithm",
//   3. play that piece back as a Grain.
//
// Memory. The 1 MB Daisy Seed3 has no external SDRAM, so the tape has to
// live inside the chip. We store 16-bit samples at 24 kHz (half the codec
// rate): 48 KB per second, against 192 KB/s for 48 kHz floats. A guitar has
// next to nothing above the 10 kHz we keep. 240 KB buys 5.12 s, and also
// fits the 256 KB block that is free in a bootloader (multi-effect) build.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx/dsp.h"

// Where the tape lives. Empty = the default RAM, right for a single-effect
// build. A build that runs its code from RAM can point this elsewhere.
#ifndef FX_GLITCH_RAM
#define FX_GLITCH_RAM
#endif

namespace fx::glitch {

constexpr int kTapeLen = 122880;  // 5.12 s at 24 kHz
static FX_GLITCH_RAM int16_t g_tape[kTapeLen];

// tan(x) for 0 <= x < 1.4 (a filter coefficient up to 0.44 of the sample
// rate), as a ratio of polynomials (Pade). Within 0.1%, no library call.
inline float FastTan(float x) {
  const float x2 = x * x;
  return x * (105.0f - 10.0f * x2) / (105.0f + x2 * (x2 - 45.0f));
}

// ---- Random numbers ---------------------------------------------------------
struct Rng {
  uint32_t s = 0x2545F491u;
  uint32_t Next() {  // xorshift32: three shifts, good enough for dice
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  float Uni() { return float(Next() >> 8) * (1.0f / 16777216.0f); }  // [0, 1)
  float Bi() { return 2.0f * Uni() - 1.0f; }
  int Int(int n) { return int(Uni() * float(n)); }  // 0 .. n-1
  bool Chance(float p) { return Uni() < p; }
};

// ---- 48 kHz <-> 24 kHz ------------------------------------------------------
// A half-band FIR: a low-pass at a quarter of the sample rate. Every second
// coefficient of such a filter is zero except the middle one (0.5), so 47
// taps cost only 12 multiply pairs. Flat to 10.5 kHz, -58 dB at 14 kHz.
class HalfBand {
 public:
  static constexpr int kPairs = 12;
  void Init() {
    std::memset(x_, 0, sizeof(x_));
    w_ = 0;
  }
  // Decimator: push every 48 kHz sample, call Down() after every second one.
  void Push(float v) {
    w_ = (w_ + 1) & kMask;
    x_[w_] = v;
  }
  float Down() const {
    constexpr int kMid = 2 * kPairs - 1;
    float y = 0.5f * At(kMid);
    for (int i = 0; i < kPairs; ++i) y += c_[i] * (At(kMid - 2 * i - 1) + At(kMid + 2 * i + 1));
    return y;
  }
  // Interpolator: push every 24 kHz sample, then read the two 48 kHz
  // samples. One of them is just the delayed input (the 0.5 tap).
  float UpFirst() const {
    float y = 0;
    for (int i = 0; i < kPairs; ++i) y += c_[i] * (At(kPairs - 1 - i) + At(kPairs + i));
    return 2.0f * y;
  }
  float UpSecond() const { return At(kPairs - 1); }

 private:
  static constexpr int kMask = 63;
  float At(int ago) const { return x_[(w_ - ago) & kMask]; }
  // Windowed sinc: sin(pi m / 2) / (pi m) times a Kaiser window (beta 5.6),
  // for the offsets m = 1, 3, 5 ... 23, scaled so all taps sum to 1. Kept as
  // a table: computing it at start-up would cost 5 KB of flash in maths code.
  static constexpr float c_[kPairs] = {
      0.31706926f, -0.10201819f, 0.05699374f, -0.03651234f,
      0.02447826f, -0.01653325f, 0.01100418f, -0.00709347f,
      0.00434977f, -0.00247705f, 0.00125743f, -0.00051834f};
  float x_[kMask + 1] = {};
  int w_ = 0;
};

// ---- The tape ---------------------------------------------------------------
class Tape {
 public:
  void Clear() {
    std::memset(g_tape, 0, sizeof(g_tape));
    w_ = 0;
    now_ = 0;
    gain_ = 1.0f;
  }
  static int Wrap(int i) {
    if (i >= kTapeLen) return i - kTapeLen;
    if (i < 0) return i + kTapeLen;
    return i;
  }
  static float Get(int i) { return float(g_tape[Wrap(i)]) * (1.0f / 32768.0f); }
  static void Put(int i, float v) {
    g_tape[Wrap(i)] = int16_t(Clamp(v * 32768.0f, -32767.0f, 32767.0f));
  }
  // Record one sample, or do nothing while frozen. Stopping and restarting
  // leaves a splice between new sound and sound from 5 s ago, so the record
  // level fades over 5 ms, blending into what was already on the tape.
  void Write(float v, bool frozen) {
    const float step = 1.0f / 128.0f;
    gain_ = frozen ? std::max(0.0f, gain_ - step) : std::min(1.0f, gain_ + step);
    if (gain_ <= 0.0f) return;
    Put(w_, gain_ >= 1.0f ? v : Get(w_) + gain_ * (v - Get(w_)));
    w_ = Wrap(w_ + 1);
    ++now_;
  }
  bool Moving() const { return gain_ > 0.0f; }
  int WriteIndex() const { return w_; }
  // Samples recorded so far. It stops while frozen, so "now - t" is always
  // how far back on the tape the moment t is.
  uint32_t Now() const { return now_; }
  int Ago(uint32_t t) const { return int(now_ - t); }

  // Fractional read, 4-point Hermite. Playing faster than 1x squeezes the
  // spectrum upwards, past what 24 kHz can hold, so fast reads average two
  // points around the position: a cheap low-pass whose null sits where the
  // folding would be worst. The spacing grows smoothly from zero at 1x.
  // (It used to switch on at 1.01x, off-centre: a small jump in time, and a
  // tick in every grain that glided through that speed.)
  static float Read(int i, float f, float rate) {
    const float a = std::fabs(rate);
    if (a <= 1.0f) return f == 0.0f ? Get(i) : Hermite(i, f);
    const float half = 0.5f * (a < 2.0f ? a - 1.0f : 0.5f * a);
    return 0.5f * (At(i, f - half) + At(i, f + half));
  }

 private:
  static float At(int i, float f) {
    const int k = int(std::floor(f));
    return Hermite(i + k, f - float(k));
  }
  static float Hermite(int i, float t) {
    const float y0 = Get(i - 1), y1 = Get(i), y2 = Get(i + 1), y3 = Get(i + 2);
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
  }
  int w_ = 0;
  uint32_t now_ = 0;
  float gain_ = 1.0f;
};

// ---- Grains -----------------------------------------------------------------
// One playback of one piece of tape. Everything you hear is a handful of these
// overlapping.
struct GrainSpec {
  float delay = 0;       // where to start: samples behind the record head
  float rate = 1;        // 1 = as recorded, 2 = octave up, -1 = reversed
  float rate_end = 0;    // 0 = same as rate; otherwise glide there ...
  float slide = 1;       // ... during this last part of the grain (1 = all of it)
  float dur = 2400;      // samples
  float gain = 1;
  float pan = 0;         // -1 left .. +1 right
  float shape = 0.33f;   // 0 pluck, 0.33 flat, 0.67 rounded, 1 swell
  bool hann = false;     // use a Hann-like window (for clouds and drones)
  // Shortest attack and release. A splice in the middle of a ringing chord
  // needs time: a fade shorter than one cycle of the lowest string (12 ms)
  // is heard as a tick, and many of those as crackle. Only grains that
  // begin on a pick can start fast, because the pick hides it.
  float fade_in = 360;   // 15 ms
  float fade_out = 480;  // 20 ms
  float lp_from = 0;     // > 0: low-pass (or band-pass) cutoff sweep, Hz
  float lp_to = 0;       // 0 = no sweep
  float q = 0.8f;
  bool band = false;     // band-pass instead of low-pass
  int crush = 0;         // > 0: hold every n-th sample and round to ~6 bits
};

class Grains {
 public:
  static constexpr int kVoices = 20;
  static constexpr int kGuard = 700;  // keep-out zone around the record head

  void Init(float fs) {
    fs_ = fs;
    for (auto& v : v_) v.on = false;
  }
  void KillAll() {
    for (auto& v : v_) if (v.on && v.kill == 0) v.kill = kKill;
  }
  int Active() const {
    int n = 0;
    for (const auto& v : v_) n += v.on;
    return n;
  }

  // Start a grain. The read point moves at `rate` while the record head
  // moves at 1 (or stands still when frozen); they must never meet, or the
  // grain would jump between the newest and the oldest sound with a click.
  // So the start point is nudged until the whole grain is clear of it.
  bool Start(const GrainSpec& g, const Tape& tape) {
    Voice* v = nullptr;
    for (auto& c : v_) if (!c.on) { v = &c; break; }
    if (!v || g.dur < 48.0f) return false;
    const float r1 = g.rate_end == 0.0f ? g.rate : g.rate_end;
    const float w = tape.Moving() ? g.dur : 0.0f;
    const float ahead = std::max(g.rate, r1) * g.dur, back = std::min(g.rate, r1) * g.dur;
    const float lo = kGuard + std::max(0.0f, ahead - w);
    const float hi = kTapeLen - kGuard - std::max(0.0f, w - back);
    if (hi < lo) return false;
    const float d = Clamp(g.delay, lo, hi);

    *v = Voice{};
    v->on = true;
    const int whole = int(d);
    v->i = Tape::Wrap(tape.WriteIndex() - whole);
    // A whole-sample start keeps 1x playback bit-exact (no interpolation).
    v->f = 0.0f;
    v->rate = g.rate;
    v->left = v->dur = int(g.dur);
    v->slide = int(Clamp(g.slide, 0.05f, 1.0f) * g.dur);
    v->ratio = r1 == g.rate ? 0.0f : (r1 - g.rate) / float(v->slide);
    v->dp = 1.0f / g.dur;
    v->hann = g.hann;
    v->fade_in = 1.0f / std::min(g.fade_in, 0.4f * g.dur);
    v->fade_out = 1.0f / std::min(g.fade_out, 0.5f * g.dur);
    SetShape(*v, g.shape);
    // Constant-power-ish pan, unity in the centre.
    v->gl = g.gain * std::min(1.0f, 1.0f - g.pan * 0.8f);
    v->gr = g.gain * std::min(1.0f, 1.0f + g.pan * 0.8f);
    if (g.lp_from > 0.0f) {
      v->filt = true;
      v->band = g.band;
      v->hz = g.lp_from;
      const float to = g.lp_to > 0.0f ? g.lp_to : g.lp_from;
      v->hz_mul = FastExp2(FastLog2(to / g.lp_from) * kCtl / g.dur);
      v->k = 1.0f / g.q;
    }
    v->crush = g.crush;
    return true;
  }

  void Tick(const Tape& tape, float& l, float& r) {
    for (auto& v : v_) {
      if (!v.on) continue;
      if (v.ctl == 0) {
        v.ctl = kCtl;
        // Safety net: if the record head comes close anyway (freezing or
        // unfreezing changes its speed mid-grain), fade out in 10 ms.
        const int d = Tape::Wrap(tape.WriteIndex() - v.i);
        if (v.kill == 0 && (d < 550 || d > kTapeLen - 550)) v.kill = kKill;
        if (v.filt) {
          v.hz *= v.hz_mul;
          v.g = FastTan(kPi * Clamp(v.hz, 40.0f, 0.42f * fs_) / fs_);
          v.a1 = 1.0f / (1.0f + v.g * (v.g + v.k));
        }
      }
      --v.ctl;

      float x;
      if (v.crush > 0) {
        if (v.hold <= 0) {
          v.hold = v.crush;
          v.held = std::round(Tape::Read(v.i, v.f, v.rate) * 48.0f) * (1.0f / 48.0f);
        }
        --v.hold;
        x = v.held;
      } else {
        x = Tape::Read(v.i, v.f, v.rate);
      }
      if (v.filt) {  // state-variable filter (Zavalishin / Simper form)
        const float hp = (x - (v.g + v.k) * v.z1 - v.z2) * v.a1;
        const float bp = v.g * hp + v.z1;
        const float lp = v.g * bp + v.z2;
        v.z1 = FlushDenormal(v.g * hp + bp);
        v.z2 = FlushDenormal(v.g * bp + lp);
        x = v.band ? 1.5f * v.k * bp : lp;
      }

      // Envelope: a quadratic in p (0..1 through the grain) for the shape,
      // times short fades at both ends so nothing starts with a click.
      const float p = v.p;
      v.p += v.dp;
      float env;
      if (v.hann) {
        const float q = 1.0f - std::fabs(2.0f * p - 1.0f);
        env = q * q * (3.0f - 2.0f * q);  // two of these, half a grain apart, sum to 1
      } else {
        env = v.c0 + p * (v.c1 + p * v.c2);
        const float edge = std::min(float(v.dur - v.left) * v.fade_in, float(v.left) * v.fade_out);
        if (edge < 1.0f) env *= edge * edge * (3.0f - 2.0f * edge);
      }
      if (v.kill > 0) {
        env *= float(v.kill) * (1.0f / kKill);
        if (--v.kill == 0) v.left = 1;
      }
      l += x * env * v.gl;
      r += x * env * v.gr;

      if (v.left <= v.slide) v.rate += v.ratio;
      const float np = v.f + v.rate;
      const int whole = int(std::floor(np));
      v.f = np - float(whole);
      v.i = Tape::Wrap(v.i + whole);
      if (--v.left <= 0) v.on = false;
    }
  }

 private:
  static constexpr int kKill = 240;
  static constexpr int kCtl = 16;
  struct Voice {
    bool on = false, hann = false, filt = false, band = false;
    int i = 0, left = 0, dur = 0, slide = 0, kill = 0, ctl = 0, crush = 0, hold = 0;
    float f = 0, rate = 1, ratio = 0, p = 0, dp = 0, fade_in = 0, fade_out = 0;
    float c0 = 1, c1 = 0, c2 = 0, gl = 1, gr = 1;
    float hz = 0, hz_mul = 1, k = 1, g = 0, a1 = 0, z1 = 0, z2 = 0, held = 0;
  };
  // Shapes: pluck (1-p)^2, flat 1, round 4p(1-p), swell p^2. All four are
  // quadratics, so a blend of two neighbours is just another quadratic.
  static void SetShape(Voice& v, float s) {
    static constexpr float kC[4][3] = {{1, -2, 1}, {1, 0, 0}, {0, 4, -4}, {0, 0, 1}};
    static constexpr float kLevel[4] = {1.5f, 1.0f, 1.3f, 1.5f};  // similar loudness
    const float x = Clamp(s, 0.0f, 1.0f) * 3.0f;
    const int a = std::min(int(x), 2);
    const float t = x - float(a), wa = (1.0f - t) * kLevel[a], wb = t * kLevel[a + 1];
    v.c0 = wa * kC[a][0] + wb * kC[a + 1][0];
    v.c1 = wa * kC[a][1] + wb * kC[a + 1][1];
    v.c2 = wa * kC[a][2] + wb * kC[a + 1][2];
  }
  float fs_ = 24000.0f;
  Voice v_[kVoices];
};

// ---- Pick detector ------------------------------------------------------------
// A new note makes a fast level meter leap above a slow one.
class OnsetDetector {
 public:
  void Init(float fs) {
    fast_a_ = 1.0f - std::exp(-1.0f / (0.001f * fs));
    fast_r_ = 1.0f - std::exp(-1.0f / (0.025f * fs));
    slow_ = 1.0f - std::exp(-1.0f / (0.060f * fs));
    gap_ = int(0.09f * fs);
    f_ = s_ = 0.0f;
    wait_ = 0;
  }
  bool Tick(float x) {
    const float a = std::fabs(x);
    f_ = FlushDenormal(f_ + (a > f_ ? fast_a_ : fast_r_) * (a - f_));
    const bool hit = wait_ == 0 && f_ > 1.7f * s_ + 0.006f;
    s_ = FlushDenormal(s_ + slow_ * (f_ - s_));
    if (hit) wait_ = gap_;
    else if (wait_ > 0) --wait_;
    return hit;
  }
  float Level() const { return s_; }
  bool Playing() const { return s_ > 0.002f; }

 private:
  float fast_a_ = 0, fast_r_ = 0, slow_ = 0, f_ = 0, s_ = 0;
  int gap_ = 0, wait_ = 0;
};

// ---- Space: a small stereo reverb ----------------------------------------------
// Two all-pass filters smear the input, then four delay lines feed each other
// through a Hadamard matrix (all +/-1, so energy is passed around but never
// created): a "feedback delay network". 26 KB at 24 kHz.
class Space {
 public:
  void Init(float fs) {
    std::memset(line_, 0, sizeof(line_));
    std::memset(ap_, 0, sizeof(ap_));
    for (int i = 0; i < 4; ++i) {
      damp_[i].Reset();
      damp_[i].SetCutoff(3800.0f, fs);
      // Same decay time (2.4 s to -60 dB) on every line, whatever its length.
      fb_[i] = 0.5f * std::pow(10.0f, -3.0f * float(kLen[i]) / (2.4f * fs));
      p_[i] = 0;
    }
    ap_p_[0] = ap_p_[1] = 0;
  }
  void Tick(float in, float& l, float& r) {
    float x = in;
    for (int i = 0; i < 2; ++i) {
      float& cell = ap_[i][ap_p_[i]];
      const float d = cell;
      const float y = d - 0.6f * x;
      cell = FlushDenormal(x + 0.6f * y);
      if (++ap_p_[i] >= kAp[i]) ap_p_[i] = 0;
      x = y;
    }
    float d[4];
    for (int i = 0; i < 4; ++i) d[i] = damp_[i].Process(line_[i][p_[i]]);
    const float a = d[0] + d[1], b = d[0] - d[1], c = d[2] + d[3], e = d[2] - d[3];
    const float m[4] = {a + c, b + e, a - c, b - e};
    for (int i = 0; i < 4; ++i) {
      line_[i][p_[i]] = FlushDenormal(x + fb_[i] * m[i]);
      damp_[i].z = FlushDenormal(damp_[i].z);
      if (++p_[i] >= kLen[i]) p_[i] = 0;
    }
    l = 0.5f * (d[0] + d[2]);
    r = 0.5f * (d[1] + d[3]);
  }

 private:
  static constexpr int kLen[4] = {1103, 1361, 1597, 1867};  // primes: 46-78 ms
  static constexpr int kAp[2] = {113, 337};
  float line_[4][1868], ap_[2][340];
  float fb_[4];
  OnePoleLowpass damp_[4];
  int p_[4], ap_p_[2];
};

// ---- What an algorithm sees -----------------------------------------------------
struct Params {
  float repeats = 0.5f;   // Knob 2, 0..1
  float time = 6000;      // Knob 3 or tap tempo: one beat, in 24 kHz samples
  float activity = 0.5f;  // Knob 4, 0..1
  int variation = 2;      // Knob 5: which quarter (A B C D = 0..3) ...
  float shape = 0.33f;    // ... and how far through it (0..1)
  float pitch = 0.5f;     // Knob 5 as a plain 0..1 value
};

struct Context {
  Tape tape;
  Grains grains;
  OnsetDetector onset;
  Rng rng;
  Params p;
  float fs = 24000.0f;
  bool frozen = false;  // footswitch 1 held: the tape has stopped recording
  bool hit = false;     // a new note started on this sample
  bool tapped = false;  // footswitch 1 went down on this sample
  // Outputs besides the grains:
  float duck = 0.0f;      // 1 = replace the dry signal (Interrupt, stutters)
  float feedback = 0.0f;  // how much of the wet signal is recorded again

  float Ms(float ms) const { return 0.001f * ms * fs; }
  bool Start(const GrainSpec& g) { return grains.Start(g, tape); }
  bool Sounding() const { return onset.Playing() || frozen; }
};

}  // namespace fx::glitch

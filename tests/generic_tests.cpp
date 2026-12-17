// Safety checks that run automatically on EVERY effect in effects/.
// A new effect gets all of these for free. If one fails, the message says
// which effect and which setting, and the review checklist explains why it
// matters.
#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "check.h"
#include "registry.h"
#include "runner.h"
#include "signals.h"

namespace {

constexpr float kSr = 48000.0f;

float Peak(const host::Audio& a, size_t from = 0, size_t to = SIZE_MAX) {
  float p = 0;
  to = std::min(to, a.frames());
  for (size_t i = from; i < to; ++i)
    p = std::fmax(p, std::fmax(std::fabs(a.left[i]), std::fabs(a.right[i])));
  return p;
}

bool AllFinite(const host::Audio& a) {
  for (size_t i = 0; i < a.frames(); ++i)
    if (!std::isfinite(a.left[i]) || !std::isfinite(a.right[i])) return false;
  return true;
}

// Every knob at 0 or 1 and every toggle in every position, for the controls
// the effect actually uses. Calls fn(controls, description).
template <typename Fn>
void ForEachCorner(const fx::EffectInfo& info, Fn fn) {
  std::vector<int> knobs, toggles;
  for (int i = 0; i < fx::kNumKnobs; ++i) if (info.knobs[i]) knobs.push_back(i);
  for (int i = 0; i < fx::kNumToggles; ++i) if (info.toggles[i]) toggles.push_back(i);
  size_t combos = size_t(1) << knobs.size();
  for (size_t t = 0; t < toggles.size(); ++t) combos *= 3;
  for (size_t n = 0; n < combos; ++n) {
    fx::Controls c;
    std::string desc;
    size_t r = n;
    for (int k : knobs) {
      c.knob[k] = float(r & 1);
      r >>= 1;
      desc += "k" + std::to_string(k + 1) + "=" + std::to_string(int(c.knob[k])) + " ";
    }
    for (int t : toggles) {
      c.toggle[t] = fx::Toggle(r % 3);
      r /= 3;
      desc += "t" + std::to_string(t + 1) + "=" + "UMD"[int(c.toggle[t])] + " ";
    }
    fn(c, desc);
  }
}

std::string Name(const host::RegisteredEffect& e) { return e.name + ": "; }

// The effects to check: all of them, or only those named in the FX_ONLY
// environment variable (comma-separated), e.g.
//   FX_ONLY=octave_organ ./build/fxtests all_effects
// The full run takes minutes now that there are many octave effects.
std::vector<host::RegisteredEffect> Effects() {
  const char* only = std::getenv("FX_ONLY");
  std::vector<host::RegisteredEffect> out;
  for (const auto& e : host::AllEffects()) {
    if (!only || ("," + std::string(only) + ",").find("," + e.name + ",") != std::string::npos)
      out.push_back(e);
  }
  return out;
}

}  // namespace

// The codec clips at 1.0 (0 dBFS). With a hot guitar-level input (peak 0.5,
// about -6 dBFS) no combination of settings may exceed that.
TEST(all_effects_stay_below_full_scale) {
  const host::Audio in = host::Pluck(0.5f);
  for (const auto& e : Effects()) {
    ForEachCorner(e.make()->Info(), [&](const fx::Controls& c, const std::string& d) {
      auto fx = e.make();
      fx->Init(kSr);
      const float p = Peak(host::RunEffect(*fx, in, c));
      CHECK_MSG(p <= 1.0f, Name(e) + "peak " + std::to_string(p) + " > 1.0 at " + d);
    });
  }
}

// Random knob/toggle/footswitch changes every block, on noise and on a
// pluck: the output must never contain NaN or infinity.
TEST(all_effects_survive_random_control_changes) {
  for (const auto& e : Effects()) {
    for (const host::Audio& in : {host::Pluck(0.9f), host::Noise(0.9f, 3.0f)}) {
      auto fx = e.make();
      fx->Init(kSr);
      uint32_t s = 99;
      auto rnd = [&] { s = s * 1664525u + 1013904223u; return (s >> 8) / 16777216.0f; };
      auto out = host::RunEffect(*fx, in, {}, 48, [&](double, fx::Controls& c) {
        for (float& k : c.knob) k = rnd();
        for (auto& t : c.toggle) t = fx::Toggle(int(rnd() * 3) % 3);
        c.fs1_pressed = rnd() < 0.01f;
      });
      CHECK_MSG(AllFinite(out), Name(e) + "produced NaN/inf");
    }
  }
}

// Silence in -> silence out, and after a burst of sound the effect must
// decay back to silence (no stuck feedback, no DC offset) within its
// declared tail time. Also checks for denormal numbers.
TEST(all_effects_return_to_silence) {
  for (const auto& e : Effects()) {
    auto fx = e.make();
    const auto& info = fx->Info();
    fx->Init(kSr);
    const auto quiet = host::RunEffect(*fx, host::Silence(1.0f), {});
    CHECK_MSG(Peak(quiet) < 1e-5f, Name(e) + "not silent with silent input");

    host::Audio in = host::Pluck(0.5f);
    const size_t burst = in.frames();
    const size_t tail = size_t((info.tail_seconds + 1.0f) * kSr);
    in.left.resize(burst + tail, 0.0f);
    in.right.resize(burst + tail, 0.0f);
    fx->Init(kSr);
    const auto out = host::RunEffect(*fx, in, {});
    const size_t last_half_s = out.frames() - size_t(0.5f * kSr);
    const float residual = Peak(out, last_half_s);
    CHECK_MSG(residual < 1e-3f,  // -60 dB
              Name(e) + "still sounding after tail_seconds: peak " +
                  std::to_string(residual));
    size_t denormals = 0;
    for (size_t i = burst; i < out.frames(); ++i)
      for (float v : {out.left[i], out.right[i]})
        if (v != 0.0f && std::fabs(v) < FLT_MIN) ++denormals;
    CHECK_MSG(denormals == 0, Name(e) + std::to_string(denormals) + " denormal output samples");
  }
}

// Jumping a knob from one end to the other must not click. A click shows up
// as a sample-to-sample step far larger than the signal normally makes. We
// measure the biggest step with the knob held at 0 and at 1, then flip the
// knob back and forth a dozen times (landing at different points of the
// waveform and of any LFO) and require the biggest step to stay within 2x.
TEST(all_effects_have_click_free_knobs) {
  const host::Audio in = host::Sine(219.25f, 0.4f, 3.0f);
  const size_t settle = size_t(0.5f * kSr);
  auto max_step = [&](const host::Audio& a) {
    float m = 0;
    for (size_t i = settle + 1; i < a.frames(); ++i)
      m = std::fmax(m, std::fmax(std::fabs(a.left[i] - a.left[i - 1]),
                                 std::fabs(a.right[i] - a.right[i - 1])));
    return m;
  };
  for (const auto& e : Effects()) {
    const auto& info = e.make()->Info();
    for (int k = 0; k < fx::kNumKnobs; ++k) {
      if (!info.knobs[k]) continue;
      float steady = 0;
      for (float v : {0.0f, 1.0f}) {
        auto fx = e.make();
        fx->Init(kSr);
        fx::Controls c;
        c.knob[k] = v;
        steady = std::fmax(steady, max_step(host::RunEffect(*fx, in, c)));
      }
      auto fx = e.make();
      fx->Init(kSr);
      auto out = host::RunEffect(*fx, in, {}, 48, [&](double t, fx::Controls& c) {
        c.knob[k] = (int(t / 0.2137) % 2) ? 1.0f : 0.0f;
      });
      const float jumpy = max_step(out);
      CHECK_MSG(jumpy <= 2.0f * steady + 1e-3f,
                Name(e) + "click when k" + std::to_string(k + 1) +
                    " jumps: step " + std::to_string(jumpy) + " vs settled " +
                    std::to_string(steady));
    }
  }
}

// Rough CPU cost on this computer. The Daisy is much slower than a laptop,
// so this only catches something badly wrong; measure on the pedal with
// the CPU meter for the real number (see docs/REVIEW_CHECKLIST.md).
TEST(all_effects_cpu_cost_report) {
  const host::Audio in = host::Noise(0.5f, 10.0f);
  std::printf("    %-14s %10s\n", "effect", "ns/sample");
  for (const auto& e : Effects()) {
    auto fx = e.make();
    fx->Init(kSr);
    const auto t0 = std::chrono::steady_clock::now();
    host::RunEffect(*fx, in, {});
    const double ns = std::chrono::duration<double, std::nano>(
                          std::chrono::steady_clock::now() - t0).count() / in.frames();
    std::printf("    %-14s %10.1f\n", e.name.c_str(), ns);
    CHECK_MSG(ns < 2000.0, Name(e) + "extremely slow even on a desktop");
  }
}

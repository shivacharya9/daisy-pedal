// fxrender: run any effect on a WAV file so you can listen to it.
//
//   fxrender --list
//   fxrender <effect> <in.wav> <out.wav> [options]
//
// Options:
//   --k1 0.7 ... --k6 0.2     knob positions (0..1, default 0.5)
//   --t1 up|mid|down ...      toggle positions (default up)
//   --sweep k2                sweep a knob from 0 to 1 across the file
//   --tap 0.5                 press footswitch 1 every 0.5 s (tap tempo)
//   --hold 4:9                hold footswitch 1 down from 4 s to 9 s
//   --press 1,3.5,6           press footswitch 1 at these times (looper)
//   --at 4:k5=0.8             set a control at 4 s (k1-k6 0..1, t1-t3 0/1/2
//                             for up/mid/down); repeat for more moves
//   --block 48                audio block size (pedal default: 48)
//   --tail 2                  append 2 s of silence to hear the effect decay
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "registry.h"
#include "runner.h"
#include "wav.h"

namespace {

void PrintInfo(const fx::EffectInfo& info) {
  std::printf("%-12s %s\n", info.name, info.summary);
  for (int i = 0; i < fx::kNumKnobs; ++i)
    if (info.knobs[i]) std::printf("    k%d  %s\n", i + 1, info.knobs[i]);
  for (int i = 0; i < fx::kNumToggles; ++i)
    if (info.toggles[i]) std::printf("    t%d  %s\n", i + 1, info.toggles[i]);
  if (info.footswitch1) std::printf("    fs1 %s\n", info.footswitch1);
}

float Peak(const std::vector<float>& v) {
  float p = 0;
  for (float x : v) p = std::fmax(p, std::fabs(x));
  return p;
}
float Rms(const std::vector<float>& v) {
  double s = 0;
  for (float x : v) s += double(x) * x;
  return v.empty() ? 0.0f : float(std::sqrt(s / v.size()));
}
float Db(float g) { return g > 0 ? 20.0f * std::log10(g) : -999.0f; }

int Usage() {
  std::fprintf(stderr,
               "usage: fxrender --list\n"
               "       fxrender <effect> <in.wav> <out.wav> [--k1..--k6 v] "
               "[--t1..--t3 up|mid|down] [--sweep kN] [--tap secs] "
               "[--hold from:to] [--press t,t,..] [--at t:k1=v] [--block n] [--tail secs]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && !std::strcmp(argv[1], "--list")) {
    for (const auto& e : host::AllEffects()) PrintInfo(e.make()->Info());
    return 0;
  }
  if (argc < 4) return Usage();

  auto fx = host::MakeEffect(argv[1]);
  if (!fx) {
    std::fprintf(stderr, "unknown effect '%s' (try --list)\n", argv[1]);
    return 2;
  }

  fx::Controls c;
  int sweep = -1;
  double tap = 0;
  double hold_from = -1, hold_to = -1;
  std::vector<double> presses;
  struct Move { double t; char kind; int index; float value; };
  std::vector<Move> moves;
  size_t block = 48;
  float tail = 0;
  for (int i = 4; i < argc; ++i) {
    const std::string a = argv[i];
    const char* v = i + 1 < argc ? argv[i + 1] : nullptr;
    if (!v) return Usage();
    if (a.size() == 4 && a.rfind("--k", 0) == 0 && a[3] >= '1' && a[3] <= '6') {
      c.knob[a[3] - '1'] = float(std::atof(v));
    } else if (a.size() == 4 && a.rfind("--t", 0) == 0 && a[3] >= '1' && a[3] <= '3') {
      const std::string s = v;
      c.toggle[a[3] - '1'] = s == "down" ? fx::Toggle::Down
                             : (s == "mid" || s == "middle") ? fx::Toggle::Middle
                                                                : fx::Toggle::Up;
    } else if (a == "--sweep" && v[0] == 'k') {
      sweep = std::atoi(v + 1) - 1;
    } else if (a == "--tap") {
      tap = std::atof(v);
    } else if (a == "--hold") {
      if (std::sscanf(v, "%lf:%lf", &hold_from, &hold_to) != 2) return Usage();
    } else if (a == "--press") {
      for (const char* p = v; *p;) {
        char* end = nullptr;
        presses.push_back(std::strtod(p, &end));
        if (end == p) return Usage();
        p = *end == ',' ? end + 1 : end;
      }
    } else if (a == "--at") {
      Move m;
      if (std::sscanf(v, "%lf:%c%d=%f", &m.t, &m.kind, &m.index, &m.value) != 4 ||
          m.index < 1 || m.index > (m.kind == 'k' ? 6 : 3) || (m.kind != 'k' && m.kind != 't'))
        return Usage();
      moves.push_back(m);
    } else if (a == "--block") {
      block = size_t(std::atoi(v));
    } else if (a == "--tail") {
      tail = float(std::atof(v));
    } else {
      return Usage();
    }
    ++i;
  }

  host::Audio in;
  try {
    in = host::ReadWav(argv[2]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }
  const size_t extra = size_t(tail * in.sample_rate);
  in.left.resize(in.frames() + extra, 0.0f);
  in.right.resize(in.left.size(), 0.0f);

  const double duration = in.frames() / double(in.sample_rate);
  int64_t last_tap = -1;
  bool was_down = false;
  auto automate = [&](double t, fx::Controls& cb) {
    if (sweep >= 0 && sweep < fx::kNumKnobs) cb.knob[sweep] = float(t / duration);
    if (tap > 0) {
      const int64_t n = int64_t(t / tap);
      cb.fs1_pressed = n != last_tap;
      last_tap = n;
    }
    for (double& p : presses)
      if (p >= 0 && t >= p) {
        cb.fs1_pressed = true;
        p = -1;  // done
      }
    for (const Move& m : moves)
      if (t >= m.t) {
        if (m.kind == 'k') cb.knob[m.index - 1] = m.value;
        else cb.toggle[m.index - 1] = fx::Toggle(int(m.value));
      }
    if (hold_from >= 0) {
      const bool down = t >= hold_from && t < hold_to;
      cb.fs1_pressed = cb.fs1_pressed || (down && !was_down);
      cb.fs1_held = down;
      was_down = down;
    }
  };

  fx->Init(in.sample_rate);
  const auto t0 = std::chrono::steady_clock::now();
  host::Audio out = host::RunEffect(*fx, in, c, block, automate);
  const double secs =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

  try {
    host::WriteWav(argv[3], out);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }

  const float peak = std::fmax(Peak(out.left), Peak(out.right));
  std::printf("%s: %.2f s of audio at %.0f Hz\n", fx->Info().name, duration,
              in.sample_rate);
  std::printf("  input  peak %6.1f dBFS   rms %6.1f dBFS\n",
              Db(std::fmax(Peak(in.left), Peak(in.right))), Db(Rms(in.left)));
  std::printf("  output peak %6.1f dBFS   rms %6.1f dBFS%s\n", Db(peak),
              Db(Rms(out.left)), peak > 1.0f ? "   <-- CLIPS on the pedal!" : "");
  std::printf("  desktop speed: %.0fx realtime (%.0f ns/sample)\n",
              duration / secs, secs * 1e9 / in.frames());
  std::printf("  wrote %s\n", argv[3]);
  return 0;
}

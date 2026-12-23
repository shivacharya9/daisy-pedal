// blooper.h: a short looper after the Chase Bliss Blooper.
//
// The idea that makes the Blooper special is "additive" recording: when you
// overdub, the loop is re-recorded AS YOU HEAR IT, modifiers included.
// Slow the loop down while overdubbing and the slowed version becomes the
// loop. One line does all of that:
//
//     tape[now] = repeats * (what you hear) + (what you play)
//
// With no modifier, "what you hear" is exactly tape[now], so the same line
// is also an ordinary overdub, and `repeats` below 1 makes old layers fade.
// As on the pedal, layers only fade while you are recording.
//
// Two modifiers run at once. Toggle 2 picks the first, Knob 4 sets it:
//   Stepped speed  octaves and fifths, forwards and backwards
//   Smooth speed   a tape machine: glide, stop, reverse
//   Scrambler      jumps around a grid; left = random, right = a pattern
// Toggle 3 picks the second, Knob 5 sets it:
//   Stutter        repeats the current moment; left = what just played,
//                  right = what comes next; further = shorter
//   Dropper        silences pieces; left = random, right = a pattern
//   Trimmer        shortens the loop; left = from the start, right = the end
// Every modifier is off with its knob at noon (the Blooper has on/off
// buttons for that; we have run out of buttons).
#pragma once
#include "effects/glitch/engine.h"

namespace fx::glitch {

// A playback head that never clicks: every jump is a 5 ms crossfade from the
// old place on the tape to the new one.
class Head {
 public:
  void Set(double pos) {
    pos_ = pos;
    fade_ = 0;
  }
  bool Busy() const { return fade_ > 0; }
  void Jump(double pos) {
    old_ = pos_;
    pos_ = pos;
    fade_ = kFade;
  }
  double Pos() const { return pos_; }
  // `start`/`len`: the loop on tape. `offset`: wow and flutter, in samples.
  float Tick(int start, int len, float rate, float offset) {
    float y = At(start, len, pos_ + double(offset), rate);
    if (fade_ > 0) {
      const float t = float(fade_) * (1.0f / kFade);
      const float w = t * t * (3.0f - 2.0f * t);
      y += w * (At(start, len, old_ + double(offset), rate) - y);
      old_ = Mod(old_ + double(rate), len);
      --fade_;
    }
    pos_ = Mod(pos_ + double(rate), len);
    return y;
  }
  static double Mod(double x, int len) {
    while (x >= len) x -= len;
    while (x < 0) x += len;
    return x;
  }
  static constexpr int kFade = 120;

 private:
  static float At(int start, int len, double p, float rate) {
    p = Mod(p, len);
    const int i = int(p);
    const float f = float(p - double(i));
    // The four points of the interpolator must wrap at the loop's end, not
    // run on into whatever is on the tape after it.
    auto get = [&](int k) {
      if (k < 0) k += len;
      if (k >= len) k -= len;
      return Tape::Get(start + k);
    };
    auto hermite = [&](int k, float t) {
      const float y0 = get(k - 1), y1 = get(k), y2 = get(k + 1), y3 = get(k + 2);
      const float c1 = 0.5f * (y2 - y0);
      const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
      const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
      return ((c3 * t + c2) * t + c1) * t + y1;
    };
    const float a = std::fabs(rate);
    if (a <= 1.01f) return f == 0.0f ? get(i) : hermite(i, f);
    const float h = f + 0.5f * a;  // see Tape::Read: average to tame aliasing
    const int k = int(h);
    return 0.5f * (hermite(i, f) + hermite(i + k >= len ? i + k - len : i + k, h - float(k)));
  }
  double pos_ = 0, old_ = 0;
  int fade_ = 0;
};

class Blooper {
 public:
  enum class State { kEmpty, kRecording, kPlaying, kOverdub };
  enum ModA { kStepped, kSmooth, kScramble };
  enum ModB { kStutter, kDrop, kTrim };
  struct Settings {
    float repeats = 1;    // Knob 2: 1 = layers never fade
    float stability = 0;  // Knob 3: 0 = clean .. 1 = worn-out tape
    float a = 0, b = 0;   // Knobs 4 and 5, as -1..+1 with 0 = off
    ModA mod_a = kStepped;
    ModB mod_b = kStutter;
  };
  static constexpr int kMaxLoop = kTapeLen - 2048;
  static constexpr int kMinLoop = 1200;  // 50 ms
  static constexpr int kSeam = 240;      // 10 ms crossfade where the loop closes

  void Init(float fs) {
    fs_ = fs;
    dull_.Reset();
    Reset();
  }
  void Reset() {
    state_ = State::kEmpty;
    len_ = 0;
    gain_ = 0;
    punch_ = 0;
    erasing_ = false;
  }

  State state() const { return state_; }
  float LoopSeconds() const { return float(len_) / fs_; }
  // 1 at the top of the loop, falling to 0: for the LED.
  float Phase() const { return len_ > 0 ? 1.0f - float(clock_) / float(len_) : 0.0f; }

  // One press: record -> play -> overdub -> play -> overdub ...
  void Press(const Tape& tape, Rng& rng) {
    switch (state_) {
      case State::kEmpty:
        if (erasing_) return;
        start_ = tape.WriteIndex();
        len_ = 0;
        state_ = State::kRecording;
        break;
      case State::kRecording:
        // Too short to be a loop yet? Then Tick() closes it when it can.
        if (len_ >= kMinLoop) Close(rng);
        else close_ = true;
        break;
      case State::kPlaying: state_ = State::kOverdub; break;
      case State::kOverdub: state_ = State::kPlaying; break;
    }
  }
  void Erase() {  // fades out first; Tick() finishes the job
    if (state_ == State::kRecording) Reset();
    else if (state_ != State::kEmpty) erasing_ = true;
  }

  // Runs once per 24 kHz sample. Returns the loop's sound.
  float Tick(float in, Tape& tape, Rng& rng, const Settings& s) {
    if (state_ == State::kEmpty || state_ == State::kRecording) {
      // The tape is always rolling, also before you press record. That gives
      // us the moment BEFORE the loop, which Close() needs for its seam.
      tape.Write(in, false);
      if (state_ == State::kRecording) {
        ++len_;
        if ((close_ && len_ >= kMinLoop) || len_ >= kMaxLoop) Close(rng);
      }
      return 0.0f;
    }

    // --- where to read ------------------------------------------------------
    const float rate = Speed(s);
    Move(rate, rng, s);
    float wow = 0.0f;
    if (s.stability > 0.001f) wow = Wow(rng, s.stability);
    float y = head_.Tick(start_, len_, rate, wow);

    // --- what happens to it on the way -------------------------------------
    drop_ += (DropTarget(rng, s) - drop_) * 0.012f;  // ~3.5 ms edges
    y *= drop_;
    if (s.stability > 0.001f) {
      // Old tape: treble goes, hiss comes. The hiss is part of the loop.
      const float hz = 9000.0f * FastExp2(-2.2f * s.stability);
      dull_.a = Clamp(kTwoPi * hz / fs_, 0.0f, 1.0f);
      dull_.a = dull_.a / (1.0f + 0.5f * dull_.a);
      const float d = dull_.Process(y);
      const float mix = std::min(1.0f, 4.0f * s.stability);
      y += mix * (d - y);
      dull_.z = FlushDenormal(dull_.z);
      y += 0.0035f * s.stability * s.stability * rng.Bi();
    }
    // When the speed is not 1 the playback and record heads pass each
    // other. What was just recorded doesn't join up with what is about to be
    // replaced, so duck for the few ms of the crossing. (At equal speeds
    // they keep their distance, and reading right at the record head is fine.)
    float clear = 1.0f;
    const float relative = std::fabs(rate - 1.0f);
    if (state_ == State::kOverdub && relative > 0.001f) {
      int d = std::abs(int(head_.Pos()) - clock_);
      d = std::min(d, len_ - d);
      if (float(d) < 60.0f * relative + 4.0f) clear = 0.0f;
    }
    dip_ += Clamp(clear - dip_, -1.0f / 48.0f, 1.0f / 48.0f);
    y *= dip_;

    // --- recording: the line from the header comment -------------------------
    const float want = state_ == State::kOverdub && !erasing_ ? 1.0f : 0.0f;
    punch_ += Clamp(want - punch_, -1.0f / 120.0f, 1.0f / 120.0f);  // no click at punch-in
    if (punch_ > 0.0f) {
      const float now = Tape::Get(start_ + clock_);
      const float layer = SoftLimit(s.repeats * y + in, 0.8f);
      Tape::Put(start_ + clock_, now + punch_ * (layer - now));
    }

    if (++clock_ >= len_) clock_ = 0;
    gain_ = erasing_ ? gain_ - 1.0f / 480.0f : std::min(1.0f, gain_ + 1.0f / 48.0f);
    if (gain_ <= 0.0f) {
      Reset();
      return 0.0f;
    }
    return y * gain_;
  }

 private:
  // Loop recorded: make the end join the beginning. The last 10 ms fade into
  // the 10 ms that were on the tape just before the loop started, so
  // playback arrives at sample 0 exactly as the original performance did.
  void Close(Rng& rng) {
    for (int i = 0; i < kSeam; ++i) {
      const float t = float(i + 1) / float(kSeam + 1);
      const int at = start_ + len_ - kSeam + i;
      const float end = Tape::Get(At(at)), before = Tape::Get(At(start_ - kSeam + i));
      Tape::Put(At(at), end + t * (before - end));
    }
    close_ = false;
    state_ = State::kPlaying;
    clock_ = 0;
    head_.Set(0);
    gain_ = 0.0f;  // a 2 ms fade-in: the loop enters under your live playing
    drop_ = dip_ = speed_ = 1.0f;
    locked_ = true;
    cell_ = -1;
    drop_cell_ = -1;
    stuck_ = false;
    NewPattern(rng);
  }
  static int At(int i) {
    while (i >= kTapeLen) i -= kTapeLen;
    while (i < 0) i += kTapeLen;
    return i;
  }
  void NewPattern(Rng& rng) {
    for (int i = 0; i < kCells; ++i) {
      jump_[i] = uint8_t(rng.Int(kCells));
      jump_dice_[i] = rng.Uni();
      drop_dice_[i] = rng.Uni();
    }
    // Blooper's Scrambler and Dropper make a new pattern each time they are
    // engaged. Never let the pattern be "nothing happens at half way".
    jump_dice_[rng.Int(kCells)] = 0.05f;
    drop_dice_[rng.Int(kCells)] = 0.05f;
  }

  float Speed(const Settings& s) {
    if (s.mod_a == kStepped) {
      // Octaves and fifths, so any step stays in key. Equal knob slices,
      // with a wide one for "off" in the middle.
      static constexpr float kDown[5] = {.75f, .5f, .25f, -.5f, -1};
      static constexpr float kUp[4] = {1.5f, 2, 3, 4};
      if (s.a > 0.0f) return kUp[std::min(3, int(s.a * 4.0f))];
      if (s.a < 0.0f) return kDown[std::min(4, int(-s.a * 5.0f))];
      return 1.0f;
    }
    if (s.mod_a == kSmooth) {
      // Right: up to double. Left: slows to a stop half way, then reverses.
      const float want = s.a >= 0.0f ? 1.0f + s.a : 1.0f + 2.0f * s.a;
      speed_ += (want - speed_) * 0.0004f;  // a motor with inertia, ~0.1 s
      if (std::fabs(speed_ - 1.0f) < 0.0005f && want == 1.0f) speed_ = 1.0f;
      return speed_;
    }
    return 1.0f;
  }

  // Everything that makes the playback head jump.
  void Move(float rate, Rng& rng, const Settings& s) {
    const int cell_len = std::max(kMinLoop / 2, len_ / kCells);
    const int cell = std::min(kCells - 1, clock_ / cell_len);
    const bool tick = cell != cell_;  // the grid follows the original loop's time
    cell_ = cell;

    // Modifiers engage and disengage at the noon detent.
    const bool scramble = s.mod_a == kScramble && s.a != 0.0f;
    const bool stutter = s.mod_b == kStutter && s.b != 0.0f;
    const bool trim = s.mod_b == kTrim && s.b != 0.0f;
    if ((scramble && !scrambling_) || (s.mod_b == kDrop && s.b != 0.0f && !dropping_))
      NewPattern(rng);
    scrambling_ = scramble;
    dropping_ = s.mod_b == kDrop && s.b != 0.0f;

    run_ += std::max(0.02f, std::fabs(rate));  // stutter: distance played so far
    if (head_.Busy()) {
      pending_tick_ |= tick;  // act on it once the crossfade is done
      return;
    }
    const bool step = tick || pending_tick_;
    pending_tick_ = false;

    // Stutter: latch a slice and repeat it.
    if (stutter) {
      const float amount = std::fabs(s.b);
      // Half the loop down to 1/32 of it, halving at each step.
      const int slice = std::max(len_ >> (1 + std::min(4, int(amount * 5.0f))), 400);
      if (!stuck_) {
        stuck_ = true;
        stuck_at_ = head_.Pos();
        if (s.b < 0.0f) stuck_at_ = Head::Mod(stuck_at_ - slice, len_);  // what just played
        run_ = slice;  // jump there now
        if (s.b > 0.0f) run_ = 0.0f;  // right: play what's coming first
      }
      if (run_ >= float(slice)) {
        run_ = 0.0f;
        head_.Jump(rate >= 0.0f ? stuck_at_ : Head::Mod(stuck_at_ + slice - 1, len_));
      }
      locked_ = false;
      return;
    }
    if (stuck_) {
      stuck_ = false;
      Relock(rate);
    }

    // Trimmer: the head may only move inside a window of the loop. Musical
    // subdivisions of the length, down to 1/32.
    if (trim) {
      static constexpr float kPart[8] = {.75f, .5f, .375f, .25f, .1875f, .125f, .0625f, .03125f};
      const float part = kPart[std::min(7, int(std::fabs(s.b) * 8.0f))];
      const int size = std::max(400, int(part * float(len_)));
      const int from = s.b > 0.0f ? 0 : len_ - size;
      const double p = head_.Pos() - from;
      if (p < 0 || p >= size) head_.Jump(from + Head::Mod(p, size));
      locked_ = false;
      trimmed_ = true;
      return;
    }
    if (trimmed_) {
      trimmed_ = false;
      Relock(rate);
    }

    // Scrambler: at each of 16 grid lines, maybe jump to another one.
    if (scramble) {
      if (!step) return;
      const float amount = std::fabs(s.a);
      const bool pattern = s.a > 0.0f;
      const float dice = pattern ? jump_dice_[cell_] : rng.Uni();
      if (dice < 0.08f + 0.92f * amount) {
        const int to = pattern ? jump_[cell_] : rng.Int(kCells);
        head_.Jump(Head::Mod(double(to) * cell_len + (clock_ - cell_ * cell_len), len_));
        locked_ = false;
      } else if (!locked_) {
        Relock(rate);  // between jumps, back to the straight loop
      }
      return;
    }
    if (rate != 1.0f) {
      locked_ = false;
    } else if (!locked_) {
      Relock(rate);
    }
  }
  // All modifiers off: return to where the untouched loop would be by now.
  void Relock(float rate) {
    if (rate != 1.0f || head_.Busy()) return;
    head_.Jump(clock_);
    locked_ = true;
  }

  float DropTarget(Rng& rng, const Settings& s) {
    if (s.mod_b != kDrop || s.b == 0.0f) return 1.0f;
    // Finer pieces towards the ends of the knob: 16 per loop up to 64.
    const float amount = std::fabs(s.b);
    const int split = amount > 0.8f ? 4 : (amount > 0.5f ? 2 : 1);
    const int cell_len = std::max(300, len_ / (kCells * split));
    const int cell = clock_ / cell_len;
    if (cell != drop_cell_) {
      drop_cell_ = cell;
      const float dice = s.b > 0.0f ? drop_dice_[(cell * 7 + cell / kCells) % kCells] : rng.Uni();
      dropped_ = dice < 0.1f + 0.6f * amount;
    }
    return dropped_ ? 0.0f : 1.0f;
  }

  // Wow (slow, 0.7 Hz with a random wander) and flutter (7 Hz).
  float Wow(Rng& rng, float amount) {
    wow_ += 0.7f / fs_;
    if (wow_ >= 1.0f) wow_ -= 1.0f;
    flutter_ += 7.0f / fs_;
    if (flutter_ >= 1.0f) flutter_ -= 1.0f;
    if (--wander_timer_ <= 0) {
      wander_timer_ = 2400;
      wander_to_ = rng.Bi();
    }
    wander_ += (wander_to_ - wander_) * 0.00015f;
    auto sine = [](float p) {  // parabola approximation, fine for wobble
      const float x = 2.0f * p - 1.0f;
      return 4.0f * x * (1.0f - std::fabs(x));
    };
    const float in = std::min(1.0f, 8.0f * amount);  // eases to 0: no jump at the bottom
    return in * amount * (38.0f * sine(wow_) + 60.0f * wander_ + 1.1f * sine(flutter_));
  }

  static constexpr int kCells = 16;
  float fs_ = 24000.0f;
  State state_ = State::kEmpty;
  Head head_;
  OnePoleLowpass dull_;
  int start_ = 0, len_ = 0, clock_ = 0, cell_ = -1, drop_cell_ = -1, wander_timer_ = 0;
  bool close_ = false, erasing_ = false, locked_ = true, stuck_ = false, trimmed_ = false;
  bool scrambling_ = false, dropping_ = false, dropped_ = false, pending_tick_ = false;
  double stuck_at_ = 0;
  float run_ = 0, gain_ = 0, punch_ = 0, drop_ = 1, dip_ = 1, speed_ = 1;
  float wow_ = 0, flutter_ = 0, wander_ = 0, wander_to_ = 0;
  uint8_t jump_[kCells] = {};
  float jump_dice_[kCells] = {}, drop_dice_[kCells] = {};
};

}  // namespace fx::glitch

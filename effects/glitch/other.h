// other.h: nine more short-sample tricks from other well-known pedals.
//
//   Stutter: pick stutter (Malekko Charlie Foxtrot, King of Gear Mini
//            Glitch), CD skip (Catalinbread Csidman), ratchet (beat repeat)
//   Stretch: smear (Chase Bliss Mood, Stretch), slip (Mood, Slip), reverse
//   Slice:   shuffle (Montreal Assembly Count to 5, mode 2), scatter
//            (Red Panda Particle), three heads (Count to 5, mode 3)
//
// As with microcosm.h these are our own schedulers, written from
// descriptions of what the pedals do.
#pragma once
#include "effects/glitch/engine.h"

namespace fx::glitch {

class Other {
 public:
  enum Mode { kPick, kSkip, kRatchet, kSmear, kSlip, kReverse, kShuffle, kScatter, kHeads };

  void Reset(const Context& c) {
    timer_ = left_ = pieces_ = step_ = wait_ = 0;
    src_ = c.tape.Now();
    scan_ = 0.0f;
    for (auto& t : head_) t = 0;
  }

  void Tick(Mode m, Context& c) {
    switch (m) {
      case kPick: PickStutter(c); break;
      case kSkip: Skip(c); break;
      case kRatchet: Ratchet(c); break;
      case kSmear: Smear(c); break;
      case kSlip: Slip(c); break;
      case kReverse: Reverse(c); break;
      case kShuffle: Shuffle(c); break;
      case kScatter: Scatter(c); break;
      case kHeads: Heads(c); break;
    }
  }

 private:
  // Pick stutter: each new note is let through for one slice, then that
  // slice repeats in place of what you play.
  void PickStutter(Context& c) {
    const float slice = Clamp(c.p.time * 0.5f, c.Ms(25), c.Ms(600));
    if (c.hit) {
      wait_ = int(slice);
      left_ = 0;
      c.duck = 0.0f;
    }
    if (wait_ > 0 && --wait_ == 0) {
      src_ = c.tape.Now() - uint32_t(slice);
      len_ = slice;
      left_ = count_ = 1 + int(c.p.repeats * 15.99f);
      timer_ = 0;
      rate_ = 1.0f;
      c.duck = 1.0f;
    }
    if (left_ <= 0 || --timer_ > 0) return;
    if (Lost(c, src_)) {
      left_ = 0;
      c.duck = 0;
      return;
    }
    GrainSpec g = Piece(c, len_);
    g.gain = float(left_) / float(count_);
    c.Start(g);
    NextPitch(c);
    timer_ = std::max(1, int(len_));
    // Activity: every repeat shorter than the last (a bouncing ball).
    len_ = std::max(len_ * (1.0f - 0.3f * c.p.activity), c.Ms(18));
    if (!c.frozen) --left_;
    if (left_ == 0) c.duck = 0.0f;
  }

  // CD skip: the laser gets stuck on one spot, repeats it, then jumps free.
  void Skip(Context& c) {
    if (--timer_ > 0) return;
    if (pieces_ <= 0) {
      if (!c.Sounding() || !c.rng.Chance(0.1f + 0.85f * c.p.activity)) {
        c.duck = 0.0f;
        timer_ = int(c.p.time);
        return;
      }
      // Skips come in odd sizes: a CD doesn't know the tempo.
      len_ = Clamp(c.p.time * (0.12f + 0.5f * c.rng.Uni()), c.Ms(22), c.Ms(500));
      pieces_ = 2 + c.rng.Int(2 + int(c.p.repeats * 14.0f));
      src_ = c.tape.Now() - uint32_t(len_);
      rate_ = 1.0f;
      c.duck = 1.0f;
    }
    GrainSpec g = Piece(c, len_);
    g.fade = 24.0f;  // 1 ms: a skip should be abrupt, but not a click
    c.Start(g);
    NextPitch(c);
    --pieces_;
    timer_ = int(len_);
  }

  // Ratchet: every other beat is replaced by itself, chopped finer and
  // finer: 2, 4, 8, 16. The drum-machine "beat repeat".
  void Ratchet(Context& c) {
    if (--timer_ > 0) return;
    const float beat = c.p.time;
    if (pieces_ <= 0) {
      step_ = (step_ + 1) & 3;
      const bool burst = c.Sounding() && step_ >= 4 - (1 + int(c.p.repeats * 2.99f));
      if (!burst) {
        c.duck = 0.0f;
        timer_ = int(beat);
        return;
      }
      if (c.duck < 0.5f) {  // first beat of the burst: grab the beat before
        src_ = c.tape.Now() - uint32_t(beat);
        split_ = 2;
        rate_ = 1.0f;
      } else {
        split_ = std::min(split_ * 2, 2 << int(c.p.activity * 3.99f));
      }
      split_ = std::max(1, std::min(split_, int(beat / c.Ms(15))));
      pieces_ = split_;
      c.duck = 1.0f;
    }
    c.Start(Piece(c, beat / split_));
    NextPitch(c);
    --pieces_;
    timer_ = std::max(1, int(beat / split_));
  }

  // Smear: time-stretch. A read point crawls through the last moments while
  // overlapping grains keep the pitch where it was. Knob 5: the crawl, from
  // backwards through frozen (a third of the way) to nearly full speed.
  void Smear(Context& c) {
    const float len = Clamp(c.Ms(320) * FastExp2(-3.0f * c.p.activity), c.Ms(35), c.Ms(320));
    if (--timer_ > 0) return;
    timer_ = int(0.5f * len);
    const float speed = c.p.pitch * 1.4f - 0.5f;
    const float window = c.p.time * (1.0f + 3.0f * c.p.repeats);
    // The stretch covers `window` of tape, then jumps to what is new.
    if (left_ <= 0) {
      src_ = c.tape.Now() - uint32_t(window);
      scan_ = speed < 0 ? window - len : 0.0f;
      left_ = int(window / std::max(0.25f, std::fabs(speed)));
    }
    left_ -= c.frozen ? 0 : timer_;
    scan_ = Clamp(scan_, 0.0f, window);
    GrainSpec g;
    g.hann = true;
    g.dur = len;
    g.delay = float(c.tape.Ago(src_)) - scan_ + c.Ms(6) * c.rng.Uni();
    side_ = !side_;
    g.pan = side_ ? 0.6f : -0.6f;
    c.Start(g);
    scan_ += speed * timer_;
    if (c.frozen && (scan_ > window || scan_ < 0)) scan_ = speed < 0 ? window : 0.0f;
  }

  // Slip: keeps sampling and playing the sample back at another speed.
  // Short times act like a rough pitch shifter, long ones like a harmony
  // that follows behind you. Knob 5: eight speeds, reverse to 4x.
  void Slip(Context& c) {
    static constexpr float kSpeeds[8] = {-2, -1, -.5f, .5f, .75f, 1.5f, 2, 4};
    c.feedback = 0.8f * c.p.repeats;
    if (--timer_ > 0) return;
    const float speed = kSpeeds[std::min(7, int(c.p.pitch * 8.0f))];
    const float len = Clamp(c.p.time, c.Ms(40), c.fs * 1.2f);
    GrainSpec g;
    g.hann = true;
    g.dur = 2.0f * std::min(len, c.fs * 0.6f);
    g.rate = speed;
    g.delay = speed < 0 ? 0.0f : len;
    timer_ = int(0.5f * g.dur);
    side_ = !side_;
    // Activity spreads the two overlapping reads apart in pitch and space.
    g.pan = side_ ? c.p.activity : -c.p.activity;
    if (side_) g.rate *= 1.0f + 0.012f * c.p.activity;
    c.Start(g);
  }

  // Reverse: every beat comes back played backwards.
  void Reverse(Context& c) {
    c.feedback = 0.8f * c.p.repeats;
    if (--timer_ > 0) return;
    const float len = std::max(c.p.time, c.Ms(50));
    GrainSpec g;
    g.rate = -1.0f;
    g.dur = len + g.fade;
    g.fade = c.Ms(12);
    g.shape = 0.33f + 0.4f * c.p.activity;  // Activity: rounder, more swell
    static constexpr float kRate[4] = {-1, -2, -.5f, -1.5f};
    g.rate = kRate[c.p.variation];
    side_ = !side_;
    g.pan = side_ ? 0.5f : -0.5f;
    c.Start(g);
    timer_ = int(len);
  }

  // Shuffle: the last beats cut in slices; each step plays a random one.
  void Shuffle(Context& c) {
    if (--timer_ > 0) return;
    const float slice = std::max(c.p.time * 0.5f, c.Ms(40));
    timer_ = int(slice);
    if (!c.frozen && !c.onset.Playing()) {
      // Let the last phrase go on for a while after you stop.
      if (++step_ > int(c.p.repeats * 24.0f)) return;
    } else {
      step_ = 0;
    }
    if (c.rng.Chance(0.35f * (1.0f - c.p.activity))) return;  // a rest
    const int slices = Clamp(int(4.2f * c.fs / slice), 1, 8);
    // Repeats pushes the choice further back in time.
    const int back = 1 + c.rng.Int(1 + int(float(slices - 1) * (0.3f + 0.7f * c.p.repeats)));
    GrainSpec g;
    g.dur = slice + g.fade;
    g.rate = ZoneRate(c);
    if (c.rng.Chance(0.4f * c.p.activity)) g.rate = -g.rate;
    g.delay = slice * float(back) - (g.rate < 0 ? slice : 0.0f);
    g.pan = 0.8f * c.rng.Bi();
    c.Start(g);
  }

  // Scatter: a granular delay whose grains each pick their own pitch.
  void Scatter(Context& c) {
    c.feedback = 0.75f * c.p.repeats;
    if (--timer_ > 0) return;
    const float len = Clamp(c.p.time * 0.35f, c.Ms(30), c.Ms(260));
    const float overlap = 1.0f + 5.0f * c.p.activity;
    timer_ = int(len / overlap * (0.5f + c.rng.Uni()));
    GrainSpec g;
    g.dur = len;
    g.shape = 0.55f;
    g.gain = 1.2f / std::sqrt(overlap);
    g.delay = c.p.time * (0.7f + 0.6f * c.rng.Uni());
    g.rate = ZoneRate(c);
    if (c.rng.Chance(0.3f * c.p.activity)) g.rate = -g.rate;
    g.pan = c.rng.Bi();
    c.Start(g);
  }

  // Three heads: one loop of tape under three playback heads turning at
  // different speeds. Activity brings in heads two and three.
  void Heads(Context& c) {
    static constexpr float kSpeed[4][3] = {
        {1, .5f, 2}, {1, 1.5f, .5f}, {1, 2, 4}, {1, -1, -.5f}};
    c.feedback = 0.7f * c.p.repeats;
    const int heads = 1 + int(c.p.activity * 2.99f);
    for (int i = 0; i < heads; ++i) {
      if (--head_[i] > 0) continue;
      const float speed = kSpeed[c.p.variation][i];
      GrainSpec g;
      g.fade = c.Ms(15);
      g.rate = speed;
      g.dur = c.p.time / std::fabs(speed) * (std::fabs(speed) > 1 ? 2.0f : 1.0f);
      g.dur = std::min(g.dur, 1.2f * c.fs);
      g.delay = speed < 0 ? 0.0f : c.p.time;
      g.gain = 0.9f / std::sqrt(float(heads));
      g.pan = i == 0 ? 0.0f : (i == 1 ? -0.8f : 0.8f);
      head_[i] = std::max(1, int(g.dur - g.fade));
      c.Start(g);
    }
  }

  // --- helpers --------------------------------------------------------------------
  GrainSpec Piece(const Context& c, float len) {
    GrainSpec g;
    g.dur = len + 48.0f;
    g.fade = 48.0f;
    g.rate = rate_;
    g.delay = float(c.tape.Ago(src_)) - (rate_ < 0 ? len : 0.0f);
    return g;
  }
  // Knob 5 for the stutters: A same pitch, B every repeat a step higher,
  // C a step lower, D random.
  void NextPitch(Context& c) {
    static constexpr float kAny[6] = {1, 2, .5f, 1.5f, -1, .75f};
    switch (c.p.variation) {
      case 0: rate_ = 1.0f; break;
      case 1: rate_ = std::min(4.0f, std::fabs(rate_) * 1.12246f); break;  // two semitones
      case 2: rate_ = std::max(0.25f, std::fabs(rate_) * 0.8909f); break;
      default: rate_ = kAny[c.rng.Int(6)]; break;
    }
  }
  // ... and for the slicers: A as played, B octaves, C fifths and octaves,
  // D anything.
  static float ZoneRate(Context& c) {
    static constexpr float kB[4] = {1, 2, 1, .5f}, kC[4] = {1, 1.5f, 2, .75f};
    switch (c.p.variation) {
      case 0: return 1.0f;
      case 1: return kB[c.rng.Int(4)];
      case 2: return kC[c.rng.Int(4)];
      default: return FastExp2(2.0f * c.rng.Bi());
    }
  }
  static bool Lost(const Context& c, uint32_t start) {
    return c.tape.Ago(start) > kTapeLen * 9 / 10;
  }

  uint32_t src_ = 0;
  int timer_ = 0, left_ = 0, count_ = 1, pieces_ = 0, step_ = 0, wait_ = 0, split_ = 2;
  int head_[3] = {};
  float len_ = 2400, rate_ = 1, scan_ = 0;
  bool side_ = false;
};

}  // namespace fx::glitch

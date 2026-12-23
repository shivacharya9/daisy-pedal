// microcosm.h: nine modes after the Hologram Microcosm.
//
// Same three banks and the same A-D variations as the pedal's manual lists:
//   Micro Loop: Mosaic, Seq, Glide
//   Granules:   Haze, Tunnel, Strum
//   Glitch:     Blocks, Interrupt, Arp
// (Its fourth bank, Multidelay, is left out: we already have delays.)
//
// Hologram has not published its algorithms. What each mode does comes from
// the manual and from reviews; the timings, densities and probabilities are
// our own. Every mode is a scheduler: once per sample it decides whether to
// start a grain. The "Activity" knob is density or variation, "Repeats" is
// how long an event lives, as on the original.
#pragma once
#include "effects/glitch/engine.h"

namespace fx::glitch {

class Microcosm {
 public:
  enum Mode { kMosaic, kSeq, kGlide, kHaze, kTunnel, kStrum, kBlocks, kInterrupt, kArp };

  void Reset(const Context& c) {
    for (auto& l : layer_) l = Layer{};
    note_count_ = 0;
    pending_ = false;
    timer_ = step_ = left_ = pieces_ = 0;
    src_ = scan_ = c.tape.Now();
    lfo_ = 0.0f;
  }

  void Tick(Mode m, Context& c) {
    switch (m) {
      case kMosaic: Mosaic(c); break;
      case kSeq: Seq(c); break;
      case kGlide: Glide(c); break;
      case kHaze: Haze(c); break;
      case kTunnel: Tunnel(c); break;
      case kStrum: Strum(c); break;
      case kBlocks: Blocks(c); break;
      case kInterrupt: Interrupt(c); break;
      case kArp: Arp(c); break;
    }
  }

 private:
  // --- Micro Loop -------------------------------------------------------------
  // Mosaic: up to six loopers. Each grabs the last beat (or a fraction of
  // it), loops it at its own speed while fading, then grabs something new.
  // A loop at double speed takes half as long, so the layers drift into
  // polyrhythms even though they all share one tempo.
  void Mosaic(Context& c) {
    static constexpr float kSpeed[4][6] = {
        {1, 2, 1, 2, 2, 1},      // A: normal + octave up
        {1, .5f, 1, .5f, 1, .5f},  // B: normal + octave down
        {2, 2, 2, 2, 2, 2},      // C: all double speed
        {1, 2, .5f, 4, 2, 1}};   // D: two octaves up to one down
    static constexpr float kLen[6] = {1, 1, .5f, .5f, .75f, .25f};
    static constexpr float kPan[6] = {-.4f, .4f, .8f, -.8f, 0, .6f};
    const int layers = 1 + int(c.p.activity * 5.99f);
    const float gain = 1.1f / std::sqrt(float(layers));
    for (int i = 0; i < layers; ++i) {
      Layer& l = layer_[i];
      if (l.timer > 0) {
        --l.timer;
        continue;
      }
      const float len = std::max(c.p.time * kLen[i], c.Ms(40));
      const int passes = Passes(c);
      if (l.pass == 0 || l.pass >= passes || Lost(c, l.start, l.len)) {
        l.start = c.tape.Now() - uint32_t(len);  // grab what was just played
        l.len = len;
        l.pass = 0;
      }
      GrainSpec g;
      g.rate = kSpeed[c.p.variation][i];
      g.delay = float(c.tape.Ago(l.start));
      g.dur = l.len / g.rate;
      g.gain = gain * Fade(l.pass, passes);
      g.pan = kPan[i];
      g.shape = c.p.shape;
      c.Start(g);
      // Overlap each pass with the next by one fade, so a flat-shaped loop
      // runs through its seam without a gap.
      l.timer = std::max(1, int(g.dur - std::min(g.fade_out, 0.4f * g.dur)));
      if (!c.frozen || l.pass == 0) ++l.pass;
    }
  }

  // Seq: grab four beats as eight steps, replay them in a shuffled order.
  void Seq(Context& c) {
    if (timer_ > 0) {
      --timer_;
      return;
    }
    const float step = std::min(c.p.time * 0.5f, c.fs * 0.28f);  // 8 steps must fit
    if (step_ == 0) {
      const int cycles = 1 + int(c.p.repeats * 5.99f);
      if (left_ <= 0 || Lost(c, src_, 8 * step)) {
        src_ = c.tape.Now() - uint32_t(8 * step);
        left_ = cycles;
        for (int i = 0; i < 8; ++i) order_[i] = i;
        // The more activity, the further from the original order.
        const int swaps = 1 + int(c.p.activity * 8);
        for (int i = 0; i < swaps; ++i) std::swap(order_[c.rng.Int(8)], order_[c.rng.Int(8)]);
      }
      if (!c.frozen) --left_;
    }
    GrainSpec g;
    g.delay = float(c.tape.Ago(src_)) - order_[step_] * step;
    g.dur = step + g.fade_out;
    g.shape = c.p.shape;
    g.pan = (step_ & 1) ? 0.4f : -0.4f;
    switch (c.p.variation) {
      case 0:  // A: every step through its own low-pass
        g.lp_from = 500.0f * FastExp2(4.0f * c.rng.Uni() * (0.4f + 0.6f * c.p.activity));
        g.q = 2.5f;
        break;
      case 1:  // B: bounces between normal and half speed
        if (c.rng.Chance(0.15f + 0.6f * c.p.activity)) {
          g.rate = 0.5f;
          g.dur = 1.6f * step;
        }
        break;
      case 2:  // C: long overlapping steps with filter sweeps
        g.dur = step * (1.5f + 2.0f * c.p.activity);
        g.gain = 0.75f;
        g.lp_from = 400;
        g.lp_to = 4000;
        g.q = 2.0f;
        break;
      default:  // D: a crushed second layer an octave down
        if (c.rng.Chance(0.3f + 0.7f * c.p.activity)) {
          GrainSpec s = g;
          s.rate = c.p.activity > 0.9f ? 0.5f : 1.0f;
          s.delay = float(c.tape.Ago(src_)) - order_[7 - step_] * step;
          s.crush = 5;
          s.gain = 0.6f;
          s.pan = -g.pan;
          c.Start(s);
        }
        break;
    }
    c.Start(g);
    timer_ = int(step);
    step_ = (step_ + 1) & 7;
  }

  // Glide: overlapping short loops whose speed slides, so their pitch does.
  void Glide(Context& c) {
    static constexpr float kFrom[4] = {.5f, 2, 1, .5f}, kTo[4] = {1, .5f, 2, 1};
    // Faster glides with more activity: 2 beats down to a third of a beat.
    const float dur = Clamp(c.p.time * 2.0f * FastExp2(-2.6f * c.p.activity), c.Ms(60), c.fs * 1.2f);
    for (int i = 0; i < 3; ++i) {
      Layer& l = layer_[i];
      if (l.timer > 0) {
        --l.timer;
        continue;
      }
      const int passes = Passes(c);
      if (l.pass == 0 || l.pass >= passes || Lost(c, l.start, 2 * dur)) {
        if (l.pass == 0) {  // first ever: spread the three loops over one glide
          l.timer = int(dur * i / 3.0f);
          l.pass = passes;
          continue;
        }
        l.start = c.tape.Now() - uint32_t(dur);
        l.pass = 0;
      }
      GrainSpec g;
      g.rate = kFrom[c.p.variation];
      g.rate_end = kTo[c.p.variation];
      if (c.p.variation == 3 && (i & 1)) std::swap(g.rate, g.rate_end);
      g.delay = float(c.tape.Ago(l.start));
      g.dur = dur;
      g.gain = 0.62f * Fade(l.pass, passes);
      g.pan = (i - 1) * 0.7f;
      g.shape = c.p.shape;
      c.Start(g);
      l.timer = int(dur - std::min(g.fade_out, 0.4f * dur));
      if (!c.frozen || l.pass == 0) ++l.pass;
    }
  }

  // --- Granules ---------------------------------------------------------------
  // Haze: a cloud. Short rounded grains from random moments of the recent
  // past; so many overlap that the picking disappears and a pad remains.
  void Haze(Context& c) {
    const float len = Clamp(c.p.time * 0.5f, c.Ms(50), c.Ms(350));
    // How far back the grains reach is how long the cloud lingers.
    const float reach = c.fs * (0.15f + 3.6f * c.p.repeats * c.p.repeats);
    if (--timer_ > 0) return;
    const float overlap = 2.0f + 11.0f * c.p.activity;
    timer_ = int(len / overlap * (0.6f + 0.8f * c.rng.Uni()));
    GrainSpec g;
    g.hann = true;
    g.dur = len * (0.7f + 0.6f * c.rng.Uni());
    g.gain = 1.35f / std::sqrt(overlap);
    g.pan = c.rng.Bi();
    switch (c.p.variation) {
      case 0: {  // A: time-stretch. The read point crawls at a quarter speed.
        if (c.tape.Ago(scan_) > int(reach) || c.tape.Ago(scan_) < 0) scan_ = c.tape.Now();
        scan_ += uint32_t(std::max(0, int(timer_ * 0.25f)));
        g.delay = float(c.tape.Ago(scan_)) + c.Ms(25) * c.rng.Uni();
        break;
      }
      case 1:  // B: many random grains, slightly out of tune with each other
        g.dur *= 0.6f;
        g.rate = 1.0f + 0.008f * c.rng.Bi();
        g.delay = reach * c.rng.Uni();
        break;
      case 2:  // C: half of them an octave up
        g.rate = c.rng.Chance(0.5f) ? 2.0f : 1.0f;
        g.delay = reach * c.rng.Uni();
        break;
      default:  // D: half of them an octave down
        g.rate = c.rng.Chance(0.5f) ? 0.5f : 1.0f;
        g.delay = reach * c.rng.Uni();
        break;
    }
    c.Start(g);
  }

  // Tunnel: every new note becomes a drone. We skip the pick attack and
  // loop a short piece of the sustain with two overlapping grains.
  void Tunnel(Context& c) {
    const float base = Clamp(c.p.time * 0.5f, c.Ms(70), c.Ms(500));
    if (c.hit) {
      pending_ = true;
      wait_ = int(c.Ms(60) + base);
    }
    if (pending_ && --wait_ <= 0) {
      pending_ = false;
      src_ = c.tape.Now() - uint32_t(base);
      src_len_ = base;
      life_ = life0_ = int(c.fs * (0.8f + 3.0f * c.p.repeats));
    }
    lfo_ += 1.0f / (c.fs * 5.0f);  // one slow cycle every 5 s
    if (lfo_ >= 1.0f) lfo_ -= 1.0f;
    if (life_ <= 0) return;
    if (!c.frozen) --life_;
    if (--timer_ > 0) return;

    const float tri = 1.0f - std::fabs(2.0f * lfo_ - 1.0f);
    GrainSpec g;
    g.hann = true;
    g.dur = src_len_;
    // A and D change the loop length: A slowly by itself, D with how hard
    // you play. Shorter loops buzz, longer ones pulse.
    if (c.p.variation == 0) g.dur *= FastExp2(-3.0f * c.p.activity * tri);
    if (c.p.variation == 3)
      g.dur *= FastExp2(-3.0f * c.p.activity * Clamp(c.onset.Level() * 6.0f, 0.0f, 1.0f));
    g.dur = std::max(g.dur, c.Ms(18));
    if (c.p.variation == 1) {
      g.rate = 0.5f;
      g.lp_from = 300.0f * FastExp2(4.0f * c.p.activity * tri + 1.0f);
      g.q = 2.0f;
    }
    if (c.p.variation == 2) {
      g.band = true;
      g.lp_from = 350.0f * FastExp2(3.0f * c.p.activity * tri);
      g.q = 3.0f;
    }
    if (Lost(c, src_, g.dur)) {
      life_ = 0;
      return;
    }
    g.delay = float(c.tape.Ago(src_));
    g.gain = 1.2f * std::min(1.0f, 2.0f * float(life_) / float(life0_));
    side_ = !side_;
    g.pan = side_ ? 0.5f : -0.5f;
    c.Start(g);
    timer_ = int(0.5f * g.dur);
  }

  // Strum: every pick is echoed as a rhythmic chain of that same pick.
  void Strum(Context& c) {
    if (c.hit) {
      AddNote(c);
      left_ = 1 + int(c.p.repeats * 15.99f);
      count_ = 0;
      // Density: 1, 2, 3 or 4 plucks a beat.
      timer_ = int(StrumStep(c));
    }
    if (left_ <= 0 || --timer_ > 0) return;
    const float step = StrumStep(c);
    timer_ = int(step);
    const int notes = std::min(note_count_, 4);
    if (notes == 0) return;
    GrainSpec g;
    g.gain = Fade(count_, count_ + left_);
    g.dur = std::max(step * 1.3f, c.Ms(70));
    g.fade_in = c.Ms(4);  // starts on a pick
    g.shape = 0.5f * c.p.shape;  // plucks: from sharp to flat
    g.pan = (count_ & 1) ? 0.6f : -0.6f;
    const int which = c.p.variation >= 2 ? count_ % notes : 0;  // C, D: cascade
    g.delay = float(c.tape.Ago(Note(which)));
    if (c.p.variation == 1) {
      // B: a second copy a few ms apart. The gap grows along the chain, so
      // the comb filter it makes sweeps like a phaser.
      GrainSpec h = g;
      h.delay += c.Ms(1.0f + 1.2f * count_);
      h.pan = -g.pan;
      h.gain *= 0.8f;
      g.gain *= 0.8f;
      c.Start(h);
    }
    if (c.p.variation == 3 && (count_ % 2)) g.rate = 2.0f;
    c.Start(g);
    ++count_;
    if (!c.frozen) --left_;
    else if (left_ < 2) left_ = 2;
  }

  // --- Glitch -----------------------------------------------------------------
  // Blocks: playing arms it; for the next few beats, blocks of what you
  // just played are cut out, rearranged and stuttered on the beat grid.
  void Blocks(Context& c) {
    if (c.hit) left_ = int(c.p.time * (1.0f + 7.0f * c.p.repeats));
    if (left_ > 0 && !c.frozen) --left_;
    if (--timer_ > 0) return;
    if (left_ <= 0) {
      timer_ = 1;
      pieces_ = 0;
      return;
    }
    const float beat = c.p.time;
    if (pieces_ == 0) {  // a new block: choose what and how many repeats
      static constexpr int kSplit[5] = {1, 2, 3, 4, 8};
      split_ = kSplit[std::min(4, int(5.0f * c.rng.Uni() * (0.35f + 0.65f * c.p.activity)))];
      pieces_ = split_;
      // Keep whole beats back, so the rearrangement stays in time.
      src_ = c.tape.Now() - uint32_t(beat * float(1 + c.rng.Int(1 + int(3 * c.p.activity))));
      rate_ = 1.0f;
      if (c.p.variation == 1 || c.p.variation == 3) rate_ = Pick(c, 0.3f + 0.6f * c.p.activity);
      if (c.rng.Chance(0.25f * c.p.activity)) rate_ = -rate_;
      silent_ = c.rng.Chance(0.3f * (1.0f - c.p.activity));
    }
    const float len = beat / float(split_);
    if (!silent_) {
      GrainSpec g;
      g.dur = len + std::min(g.fade_out, 0.5f * len);
      g.rate = rate_;
      g.delay = float(c.tape.Ago(src_));
      if (rate_ < 0) g.delay -= len;  // reversed: start at the end of the piece
      g.shape = c.p.shape;
      g.pan = 0.7f * c.rng.Bi();
      if (c.p.variation == 2) {  // C: softer, filtered, overlapping
        g.dur = len * 2.0f;
        g.shape = std::max(0.6f, c.p.shape);
        g.lp_from = 700.0f * FastExp2(2.0f * c.rng.Uni());
        g.gain = 0.9f;
      }
      if (c.p.variation == 3) g.crush = 3 + c.rng.Int(5);
      c.Start(g);
    }
    --pieces_;
    timer_ = std::max(1, int(len));
  }

  // Interrupt: your dry signal passes untouched, until at random beats it
  // is swapped for a burst made of the last moments, cut up and mangled.
  // Repeats = how often, Activity = how far it goes.
  void Interrupt(Context& c) {
    if (--timer_ > 0) return;
    const float beat = c.p.time;
    if (pieces_ <= 0) {
      const float often = 0.06f + 0.84f * c.p.repeats;
      if (!c.Sounding() || !c.rng.Chance(often)) {
        c.duck = 0.0f;
        timer_ = int(beat);
        return;
      }
      static constexpr int kSplit[6] = {2, 3, 4, 6, 8, 12};
      split_ = kSplit[std::min(5, int(6.0f * c.rng.Uni() * (0.4f + 0.6f * c.p.activity)))];
      pieces_ = split_;
      src_ = c.tape.Now() - uint32_t(beat / split_);
      rate_ = c.p.variation == 1 || c.p.variation == 3 ? Pick(c, 0.9f) : 1.0f;
      montage_ = c.rng.Chance(0.2f + 0.6f * c.p.activity);
      c.duck = 1.0f;
    }
    const float len = beat / float(split_);
    const float done = 1.0f - float(pieces_) / float(split_);
    GrainSpec g;
    g.dur = len + std::min(g.fade_out, 0.5f * len);
    g.rate = rate_;
    g.shape = c.p.shape * 0.6f;
    g.pan = 0.5f * c.rng.Bi();
    g.delay = float(c.tape.Ago(src_));
    if (montage_) {  // micro-montage: each piece from somewhere else
      g.delay = beat * 2.0f * c.rng.Uni() + len;
      if (c.p.variation != 0) g.rate = Pick(c, c.p.activity);
      if (c.rng.Chance(0.3f)) g.rate = -g.rate;
    }
    if (g.rate < 0) g.delay = std::max(0.0f, g.delay - len);
    if (c.p.variation == 2) {  // C: the filter opens through the burst
      g.lp_from = 250.0f * FastExp2(4.5f * done);
      g.lp_to = g.lp_from * 1.6f;
      g.q = 3.5f;
    }
    if (c.p.variation == 3) g.crush = 4 + c.rng.Int(4 + int(8 * c.p.activity));
    c.Start(g);
    if (c.p.variation == 2) {  // ... and leaves an echo behind the dry signal
      g.delay += beat;
      g.gain = 0.4f;
      c.Start(g);
    }
    --pieces_;
    timer_ = std::max(1, int(len));
  }

  // Arp: the last few notes you picked, played round and round in steps.
  void Arp(Context& c) {
    const float step = std::max(c.p.time * 0.5f, c.Ms(40));
    if (c.hit) {
      pending_ = true;
      wait_ = int(std::max(step, c.Ms(60)));
      hit_at_ = c.tape.Now();
      if (left_ <= 0) timer_ = wait_;
      left_ = 4 + int(c.p.repeats * 28.0f);
    }
    // A note joins once one step of it is on tape, so an octave-up step
    // doesn't run past the present.
    if (pending_ && --wait_ <= 0) {
      pending_ = false;
      AddNote(c, hit_at_);
    }
    if (left_ <= 0 || --timer_ > 0) return;
    timer_ = int(step);
    const int steps = std::min(note_count_, 2 + int(c.p.activity * 6.99f));
    if (steps == 0) return;
    static constexpr float kPattern[8] = {1, 2, 1, .5f, 2, 1, 1.5f, 2};
    step_ = (step_ + 1) % 8;
    const int n = step_ % steps;
    GrainSpec g;
    // Oldest first, so the arpeggio runs in the order you played it.
    g.delay = float(c.tape.Ago(Note(steps - 1 - n)));
    g.dur = step + g.fade_out;
    g.fade_in = c.Ms(4);  // starts on a pick
    g.shape = 0.5f * c.p.shape;
    g.pan = (step_ & 1) ? 0.5f : -0.5f;
    g.gain = std::min(1.0f, float(left_) / 6.0f);
    if (c.p.variation == 1) g.rate = kPattern[step_];
    if (c.p.variation == 2) {
      g.lp_from = 350.0f * FastExp2(4.0f * c.rng.Uni());
      g.q = 3.0f;
    }
    if (c.p.variation == 3) g.crush = 6;
    c.Start(g);
    if (!c.frozen) --left_;
  }

  // --- helpers ------------------------------------------------------------------
  struct Layer {
    uint32_t start = 0;
    float len = 0;
    int timer = 0, pass = 0;
  };
  static int Passes(const Context& c) { return 1 + int(c.p.repeats * 11.99f); }
  static float Fade(int pass, int passes) {
    return 1.0f - 0.85f * float(pass) / float(std::max(1, passes));
  }
  // Has this piece been recorded over (or is it about to be)?
  static bool Lost(const Context& c, uint32_t start, float len) {
    return c.tape.Ago(start) > kTapeLen - 2 * Grains::kGuard - int(2 * len);
  }
  static float StrumStep(const Context& c) {
    return c.p.time / float(1 + int(c.p.activity * 3.99f));
  }
  static float Pick(Context& c, float wild) {  // a pitch-shift ratio
    static constexpr float kRates[6] = {2, .5f, 1.5f, 2, .75f, 4};
    return c.rng.Chance(wild) ? kRates[c.rng.Int(6)] : 1.0f;
  }
  void AddNote(const Context& c) { AddNote(c, c.tape.Now()); }
  void AddNote(const Context& c, uint32_t at) {
    note_[note_head_ = (note_head_ + 1) & 7] = at - uint32_t(c.Ms(4));  // keep the attack
    if (note_count_ < 8) ++note_count_;
    // Forget notes that will soon be recorded over.
    while (note_count_ > 1 && c.tape.Ago(Note(note_count_ - 1)) > kTapeLen * 3 / 4) --note_count_;
  }
  uint32_t Note(int ago) const { return note_[(note_head_ - ago) & 7]; }

  Layer layer_[6];
  int order_[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  uint32_t note_[8] = {}, src_ = 0, scan_ = 0, hit_at_ = 0;
  int note_head_ = 0, note_count_ = 0;
  int timer_ = 0, wait_ = 0, step_ = 0, left_ = 0, count_ = 0, pieces_ = 0, split_ = 1;
  int life_ = 0, life0_ = 1;
  float src_len_ = 2400, lfo_ = 0, rate_ = 1;
  bool pending_ = false, side_ = false, silent_ = false, montage_ = false;
};

}  // namespace fx::glitch

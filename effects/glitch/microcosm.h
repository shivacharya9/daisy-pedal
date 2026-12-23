// microcosm.h: nine modes after the Hologram Microcosm.
//
// Same three banks and the same A-D variations as the pedal's manual lists:
//   Micro Loop: Mosaic, Seq, Glide
//   Granules:   Haze, Tunnel, Strum
//   Glitch:     Blocks, Interrupt, Arp
// (Its fourth bank, Multidelay, is left out: we already have delays.)
//
// Hologram has not published its algorithms. The list of modes comes from
// the manual. How they behave was measured from recordings of the real pedal:
// Amazona.de's review has a drum loop at 100 BPM through several modes. The
// loop repeats exactly, so the dry part can be subtracted, and what is left
// is the pedal alone. We looked at where its pieces start, how long they
// are, which way they play and how bright they are. The main lessons:
//   - pieces are 1/2, 1/4 or 1/8 of a beat, never thirds;
//   - reversed pieces are common, even in modes the manual doesn't call so;
//   - Glide holds its pitch, then slides quickly, on the beat;
//   - Tunnel loops very short pieces (20 to 60 ms on drums) and keeps the
//     bass;
//   - Seq and Blocks are darker than the source, Strum is not.
// The probabilities are still our own guesses. Every mode is a scheduler: once per sample it decides whether to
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
    lfo_ = grid_ = 0.0f;
    quarter_ = 3;
    quiet_ = 1 << 20;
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
  // Mosaic: up to eight samplers. Each one takes a piece of what you just
  // played, loops it at its own speed while it fades, then takes a new one.
  //
  // What the recording of the real pedal shows (Amazona.de's guitar clip, at
  // the pedal's default 0.478 s beat). The dry guitar is mono, so left minus
  // right holds only the effect, and its onsets repeat every
  //   1 beat (strongest), 1/2 beat, 2 beats, 1 1/2 beats, 1/4 beat.
  // So the loops come round every beat, a few every half beat, never every
  // 3/4, and they stay on the grid pass after pass. The octave-up loops
  // could be followed for at least 0.45 s before they jumped back: they also
  // come round once a beat, so they must hold two beats of playing, read
  // twice as fast. (Looping one beat at double speed would come round every
  // half beat, a much busier sound.) A single pick comes back one beat later
  // and can still be heard 5 s on, at about half its first level.
  void Mosaic(Context& c) {
    static constexpr float kSpeed[4][kSamplers] = {
        {1, 2, 1, 2, 1, 1, 2, 1},          // A: normal + octave up
        {1, .5f, 1, .5f, 1, 1, .5f, 1},    // B: normal + octave down
        {2, 2, 2, 2, 2, 2, 2, 2},          // C: all double speed
        {1, 2, .5f, 4, 1, 2, .5f, 2}};     // D: half to quadruple speed
    // How long one round takes, in beats, whatever the speed.
    static constexpr float kRound[kSamplers] = {1, 1, 1, .5f, 1, .5f, 1, 1};
    static constexpr float kPan[kSamplers] = {-.7f, .7f, 1, -1, .5f, -.9f, .9f, -.6f};
    // Which quarter of the beat each sampler starts on. New layers enter
    // between the old ones instead of on top of them.
    static constexpr int kEnter[kSamplers] = {0, 2, 1, 3, 0, 2, 3, 1};

    // A short note may be over when the beat comes round; it still counts.
    quiet_ = c.Sounding() ? 0 : std::min(quiet_ + 1, 1 << 20);
    // The grid: quarter beats, counted in fractions so it never drifts.
    if (c.tapped) grid_ = 0.0f, quarter_ = 3;
    grid_ -= 1.0f;
    const bool tick = grid_ <= 0.0f;
    if (tick) {
      grid_ += 0.25f * c.p.time;
      if (grid_ < 1.0f) grid_ = 0.25f * c.p.time;
      quarter_ = (quarter_ + 1) & 3;
    }

    const int layers = 1 + int(c.p.activity * (kSamplers - 0.01f));
    const float gain = 1.25f / std::sqrt(float(layers));
    for (int i = 0; i < kSamplers; ++i) {
      Layer& l = layer_[i];
      const float rate = kSpeed[c.p.variation][i];
      if (l.pass >= l.passes) {  // free: take a new piece on its quarter
        if (i >= layers || !tick || quarter_ != kEnter[i] || quiet_ > int(c.p.time)) continue;
        l.period = c.p.time * kRound[i];
        // Very short rounds only buzz. Four times the speed needs four
        // times the tape, so those rounds are half as long.
        while (l.period < c.Ms(45)) l.period *= 2.0f;
        if (rate > 3.0f && l.period > c.Ms(150)) l.period *= 0.5f;
        const float tape = float(kTapeLen - 2 * Grains::kGuard) - 2.0f * kSeam;
        float ago;
        for (;; l.period *= 0.5f) {  // slow tempo: halve until it fits
          l.len = l.period * rate;
          // A fast loop must not overtake the record head. If it would, use
          // a piece one or more rounds earlier: still in time.
          const float need = Grains::kGuard + (rate > 1.0f ? (rate - 1.0f) * (l.period + kSeam) : 0.0f);
          for (ago = l.len; ago < need;) ago += l.period;
          if (ago + l.period <= tape) break;
        }
        l.start = c.tape.Now() - uint32_t(ago);
        // Repeats sets a life of 1 to 16 beats, the same for all speeds. The
        // tape is shorter than the pedal's memory, so a slow tempo caps it;
        // knowing that now means the loop can fade instead of being cut.
        const float life = std::min(c.p.time * FastExp2(4.0f * c.p.repeats), tape - ago);
        l.passes = std::max(1, int(life / l.period + 0.01f));
        l.pass = 0;
        l.clock = 0.0f;
      }
      l.clock -= 1.0f;
      if (l.clock > 0.0f) continue;
      l.clock += l.period;
      if (c.tape.Ago(l.start) + int(l.period) > kTapeLen - Grains::kGuard) {  // safety net
        l.pass = l.passes;
        continue;
      }
      GrainSpec g;
      g.rate = rate;
      g.delay = float(c.tape.Ago(l.start));
      // Each pass runs one crossfade longer than the loop and the next one
      // starts exactly one loop later, so the seam is hidden and the loop
      // keeps its exact length. (Starting the next pass early instead made
      // every loop about 8% short, and it drifted off the beat.)
      const float seam = std::min(kSeam, 0.3f * l.period);
      g.dur = l.period + seam;
      g.fade_in = g.fade_out = seam;
      g.gain = gain * Fade(l.pass, l.passes);
      g.pan = kPan[i];
      g.shape = c.p.shape;
      c.Start(g);
      if (!c.frozen) ++l.pass;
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
        // In the recording the kick drum mostly comes back reversed.
        reverse_ = c.rng.Chance(0.6f);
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
    g.gain = 1.3f;
    g.shape = c.p.shape;
    g.pan = (step_ & 1) ? 0.4f : -0.4f;
    g.lp_from = 3800.0f;
    switch (c.p.variation) {
      case 0:  // A: every step through its own low-pass
        g.lp_from = 700.0f * FastExp2(3.5f * c.rng.Uni() * (0.5f + 0.5f * c.p.activity));
        g.q = 2.0f;
        break;
      case 1:  // B: bounces between normal and half speed
        if (c.rng.Chance(0.15f + 0.6f * c.p.activity)) {
          g.rate = 0.5f;
          g.dur = 1.6f * step;
        }
        break;
      case 2:  // C: long overlapping steps with filter sweeps
        g.dur = step * (1.5f + 2.0f * c.p.activity);
        g.gain = 1.0f;
        g.pan *= 2.2f;  // the widest of the four
        g.lp_from = 900;
        g.lp_to = 2000;
        g.q = 1.5f;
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
    if (reverse_) {  // the same piece, from its end back to its start
      g.delay = std::max(0.0f, g.delay - g.dur * g.rate);
      g.rate = -g.rate;
    }
    c.Start(g);
    timer_ = int(step);
    step_ = (step_ + 1) & 7;
  }

  // Glide: three loops that hold one speed, then slide to another in the
  // last third of the loop and jump back. They all slide at the same moment,
  // on the beat, so you hear steady chords with a swoop between them. The
  // loops hold different moments, which is what makes it wide.
  void Glide(Context& c) {
    static constexpr float kFrom[4] = {.5f, 2, 1, .5f}, kTo[4] = {1, .5f, 2, 1};
    // One slide a beat at noon; every 2 beats to twice a beat.
    const float dur = Clamp(c.p.time * 2.0f * FastExp2(-2.0f * c.p.activity), c.Ms(80), c.fs * 1.2f);
    if (timer_ > 0) {
      --timer_;
      return;
    }
    const int passes = Passes(c);
    for (int i = 0; i < 3; ++i) {
      Layer& l = layer_[i];
      if (l.pass == 0 || l.pass >= passes || Lost(c, l.start, 2 * dur)) {
        // At the very start, spread the ages so that later on they don't
        // all grab the same new moment.
        const bool first = l.len == 0.0f;
        l.start = c.tape.Now() - uint32_t(dur * (first ? 1.0f + 0.5f * i : 1.0f));
        l.len = dur;
        l.pass = first ? (i * passes) / 3 : 0;
      }
      GrainSpec g;
      g.rate = kFrom[c.p.variation];
      g.rate_end = kTo[c.p.variation];
      // D: one goes up while the other comes down.
      if (c.p.variation == 3 && (i & 1)) std::swap(g.rate, g.rate_end);
      g.slide = 0.35f;
      g.delay = float(c.tape.Ago(l.start));
      g.dur = dur + std::min(480.0f, 0.3f * dur);  // overlap the next by one fade
      g.gain = 0.62f * Fade(l.pass, passes);
      g.pan = (i - 1) * 0.7f;
      g.shape = c.p.shape;
      c.Start(g);
      if (!c.frozen || l.pass == 0) ++l.pass;
    }
    timer_ = int(dur) - 1;  // exactly one slide per loop, so it stays on the beat
  }

  // --- Granules ---------------------------------------------------------------
  // Haze: a cloud. Short rounded grains from random moments of the recent
  // past; so many overlap that the picking disappears and a pad remains.
  void Haze(Context& c) {
    const float len = Clamp(c.p.time * 0.25f, c.Ms(45), c.Ms(250));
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

  // Tunnel: every new note becomes a drone. A piece from right after the
  // pick is looped with two overlapping grains, until the next note takes
  // over. Each note gets its own loop length, from half a beat down to a
  // 16th of one: long ones pulse, short ones buzz.
  void Tunnel(Context& c) {
    if (c.hit) {
      pending_ = true;
      static constexpr float kDiv[4] = {.5f, .25f, .125f, .0625f};
      next_len_ = Clamp(c.p.time * kDiv[c.rng.Int(1 + int(c.p.activity * 3.99f))],
                        c.Ms(22), c.Ms(500));
      wait_ = int(c.Ms(35) + next_len_);  // skip the pick noise: looped, it crackles
    }
    if (pending_ && --wait_ <= 0) {
      pending_ = false;
      src_len_ = next_len_;
      src_ = c.tape.Now() - uint32_t(src_len_);
      reverse_ = c.rng.Chance(0.5f);
      life_ = life0_ = int(c.fs * (0.8f + 3.0f * c.p.repeats));
      timer_ = 0;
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
    if (c.p.variation == 0) g.dur *= FastExp2(-1.5f * c.p.activity * tri);
    if (c.p.variation == 3)
      g.dur *= FastExp2(-2.0f * c.p.activity * Clamp(c.onset.Level() * 6.0f, 0.0f, 1.0f));
    g.dur = std::max(g.dur, c.Ms(18));
    if (c.p.variation == 1) {
      g.rate = 0.5f;
      g.lp_from = 500.0f * FastExp2(3.0f * c.p.activity * tri + 1.0f);
      g.q = 2.0f;
    }
    if (c.p.variation == 2) {
      // A resonant low-pass, not a band-pass: the pedal's sweep rides on
      // top of a drone that keeps its bass.
      g.lp_from = 400.0f * FastExp2(4.0f * c.p.activity * tri);
      g.q = 4.0f;
    }
    if (Lost(c, src_, g.dur)) {
      life_ = 0;
      return;
    }
    g.delay = float(c.tape.Ago(src_));
    if (reverse_) {
      g.delay = std::max(0.0f, g.delay - g.dur * g.rate);
      g.rate = -g.rate;
    }
    g.gain = 1.6f * std::min(1.0f, 2.0f * float(life_) / float(life0_));
    side_ = !side_;
    g.pan = side_ ? 0.75f : -0.75f;
    if (g.lp_from == 0.0f) g.lp_from = 5000.0f;
    c.Start(g);
    timer_ = int(0.5f * g.dur);
  }

  // Strum: every pick is echoed as a rhythmic chain of that same pick. The
  // grid keeps running through new picks; if each one restarted it, busy
  // playing would silence the echoes. Some of them play backwards.
  void Strum(Context& c) {
    const float step = StrumStep(c);
    if (c.hit) {
      AddNote(c);
      if (left_ <= 0) timer_ = int(step);
      left_ = 1 + int(c.p.repeats * 15.99f);
      count_ = 0;
    }
    if (left_ <= 0 || --timer_ > 0) return;
    timer_ = int(step);
    const int notes = std::min(note_count_, 4);
    if (notes == 0) return;
    GrainSpec g;
    g.gain = Fade(count_, count_ + left_);
    g.dur = std::max(step * 1.3f, c.Ms(70));
    g.fade_in = c.Ms(4);  // starts on a pick
    g.shape = 0.5f * c.p.shape;  // plucks: from sharp to flat
    g.pan = (count_ & 1) ? 0.8f : -0.8f;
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
    // The first echoes are straight; after that a third are reversed, and
    // the note before joins in now and then.
    if (count_ > 0 && c.rng.Chance(0.35f)) {
      g.delay -= g.dur * g.rate;
      g.rate = -g.rate;
      g.fade_in = c.Ms(15);  // no pick to hide a fast start any more
    }
    if (c.p.variation < 2 && notes > 1 && c.rng.Chance(0.4f)) {
      GrainSpec h = g;
      h.rate = 1.0f;
      h.delay = float(c.tape.Ago(Note(1)));
      h.pan = -g.pan;
      h.gain *= 0.6f;
      c.Start(h);
    }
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
      static constexpr int kSplit[5] = {2, 4, 4, 8, 16};
      split_ = kSplit[std::min(4, int(5.0f * c.rng.Uni() * (0.4f + 0.6f * c.p.activity)))];
      pieces_ = split_;
      // Keep whole beats back, so the rearrangement stays in time.
      src_ = c.tape.Now() - uint32_t(beat * float(1 + c.rng.Int(1 + int(3 * c.p.activity))));
      rate_ = 1.0f;
      if (c.p.variation == 1 || c.p.variation == 3) rate_ = Pick(c, 0.8f * c.p.activity);
      // B plays backwards most of the time, A never does.
      static constexpr float kBack[4] = {0, .65f, .15f, .3f};
      if (c.rng.Chance(kBack[c.p.variation])) rate_ = -rate_;
      silent_ = c.rng.Chance(0.3f * (1.0f - c.p.activity));
    }
    // A plain stutter repeats one piece; often it hops to another in between.
    if (pieces_ < split_ && (pieces_ & 1) == 0 && c.rng.Chance(0.6f))
      src_ = c.tape.Now() - uint32_t(0.25f * beat * float(2 + c.rng.Int(3 + int(10 * c.p.activity))));
    const float len = beat / float(split_);
    if (!silent_) {
      GrainSpec g;
      g.dur = len + std::min(g.fade_out, 0.5f * len);
      g.rate = rate_;
      g.delay = float(c.tape.Ago(src_));
      if (rate_ < 0) g.delay = std::max(0.0f, g.delay + len * rate_);  // start at its end
      g.gain = 1.3f;
      g.shape = c.p.shape;
      g.pan = 0.7f * c.rng.Bi();
      // A is dark, B a little less, C and D are as bright as the guitar.
      if (c.p.variation == 0) g.lp_from = 2200.0f;
      if (c.p.variation == 1) g.lp_from = 3200.0f;
      if (c.p.variation == 3) {
        if (c.rng.Chance(0.3f)) g.crush = 2 + c.rng.Int(3);
        if (pieces_ == split_) {  // a soft, long copy: a haze between the hits
          GrainSpec h = g;
          h.hann = true;
          h.crush = 0;
          h.rate = 1.0f;
          h.dur = 2.0f * beat;
          h.delay = float(c.tape.Ago(src_));
          h.gain = 0.6f;
          h.pan = -g.pan;
          c.Start(h);
        }
      }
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
      static constexpr int kSplit[6] = {2, 2, 4, 4, 8, 16};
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
    } else if (c.p.variation == 1 && pieces_ == 1 && c.rng.Chance(0.4f)) {
      g.rate_end = 0.5f * g.rate;  // the burst falls off an octave at its end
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
    static constexpr float kPattern[8] = {1, 2, 1, .5f, 2, 1, 1, 2};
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
    float len = 0, period = 0, clock = 0;
    int pass = 0, passes = 0;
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
    // 1, 2, 4 or 8 plucks a beat, but no faster than one per 40 ms.
    return std::max(c.Ms(40), c.p.time / float(1 << std::min(3, int(c.p.activity * 4.5f))));
  }
  static float Pick(Context& c, float wild) {  // a pitch-shift ratio
    static constexpr float kRates[6] = {2, .5f, 2, .5f, 2, 4};  // octaves only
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

  static constexpr int kSamplers = 8;
  static constexpr float kSeam = 480.0f;  // 20 ms

  Layer layer_[kSamplers];
  int order_[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  uint32_t note_[8] = {}, src_ = 0, scan_ = 0, hit_at_ = 0;
  int note_head_ = 0, note_count_ = 0;
  int timer_ = 0, wait_ = 0, step_ = 0, left_ = 0, count_ = 0, pieces_ = 0, split_ = 1;
  int life_ = 0, life0_ = 1, quarter_ = 3, quiet_ = 1 << 20;
  float grid_ = 0;
  float src_len_ = 2400, next_len_ = 2400, lfo_ = 0, rate_ = 1;
  bool pending_ = false, side_ = false, silent_ = false, montage_ = false, reverse_ = false;
};

}  // namespace fx::glitch

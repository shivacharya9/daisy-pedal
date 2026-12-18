// Harmonic tremolo, approach 3: an original modern design aimed at the
// smooth, wide, studio-quality sound of today's high-end harmonic tremolo
// pedals (Strymon Flint and Walrus Audio Monument/Monumental are the
// usual references). It shares no code or voicing with them; it goes after
// what reviewers praise in them:
//   - a smooth crossover with no tone loss when the effect is subtle,
//   - an even level (it should swirl, not pump),
//   - shape control (sine to triangle), a bass/treble phase control that
//     goes all the way to a plain tremolo, and tap tempo,
//   - stereo that moves around the room instead of just doubling,
//   - optional vintage warmth (Toggle 1 voicings).
//
// Panel (Shiv's layout): K1 level, K2 depth, K3 shape (sine > triangle),
// K4 phase (180 deg harmonic > 0 deg plain tremolo), K5 rate, K6 softness.
// The crossover is set by the voicing (300 Hz warm/warmer, 474 Hz modern).
// Toggle 1 voicing (up warm / middle modern / down warmer), Toggle 2
// style (up Monument-like / middle ours / down Flint-like), Toggle 3 bands
// and stereo
// (2-band mono / 2-band stereo swap / 3-band wide). Footswitch 1: tap,
// hold 1 s to cycle the tap division (1/4, 1/8, triplet).
//
// 1. Crossover. The vintage circuit uses gentle 6 dB/octave RC filters with
//    a gap between them, which scoops the low mids even at zero depth. Here
//    the split is a 4th-order Linkwitz-Riley crossover (core/fx/crossover.h):
//    steep (24 dB/octave), and low + high adds back to a perfectly flat
//    response. At zero depth you hear your dry tone, and the movement is a
//    clean tilt between bass and treble.
//
// 2. Equal-power gain law. Each band's gain is sqrt(1 + depth * lfo) and
//    sqrt(1 - depth * lfo). Squared, these are powers that always add to 2,
//    so the measured power stays constant through the whole cycle (for a
//    guitar, the bands are mostly different notes and harmonics, so their
//    powers add). The peak gain is sqrt(2) = +3 dB, never more. The ear
//    doesn't add bands by power, though: see 6.
//
// 3. Voicing (Toggle 1). "Character" (0 = this clean design, 1 = full
//    brownface flavour) fades in what measurements of harmtrem_vintage on
//    Shiv's recording showed makes it sound warm:
//    (a) a broad, fixed low-mid scoop (up to -5.5 dB, a wide bell centred on
//        the crossover), like the gap between the vintage RC filters;
//    (b) the bass swinging deeper than the treble: the treble's swing is
//        0.85x the bass's, like the vintage circuit's imperfect LFO
//        inverter, and the overall swing grows by up to 50%, so at high
//        depth the bands dip sharply (the triode "throb"). With Depth 0.7
//        the treble's sweep (its highest and lowest level, measured above
//        1 kHz on guitar-1.wav) matches harmtrem_vintage at stock within
//        0.1 dB;
//    (c) separate LFO shapes for the bands: the treble's LFO is a quarter
//        of the way from the bass's shape to a triangle (with Shape at 0:
//        a pure sine on the bass, a mostly-sine on the treble with
//        straighter sides and slightly sharper turns);
//    (d) gentle tube saturation on each band (rounded peaks, a little
//        even-order warmth on loud chords);
//    (e) a moving notch: an allpass rotates the treble band's phase by up
//        to ~130 degrees at the crossover, so the bands partly cancel there
//        each time they pass through equal level (the "phasey" sweep).
//    Middle = modern (Character 0). Up = warm: Character 0.8, the setting
//    that came closest to harmtrem_vintage. Down = warmer: Character 1,
//    plus the treble swinging only ~0.66x as far as the bass, the bass band
//    1.6 dB up and the treble 1.5 dB down, and some built-in softness.
//    Switching glides over 30 ms, so it doesn't click.
//
// 4. Shape (Knob 3) crossfades sine -> triangle; Softness (Knob 6) rounds
//    the bottom of each dip (see Gain()). Phase (Knob 4) slides the treble
//    LFO from opposite the bass (harmonic tremolo) to in step with it,
//    where both bands rise and fall together: an ordinary tremolo with the
//    same voicing.
//
// 5. Three-band mode (Toggle 3 down). An extra split gives low / mid /
//    high bands driven by three LFO copies 120 degrees apart, so the
//    emphasis rotates bass -> mids -> treble. The three powers 1 + d*cos(.)
//    still add to a constant. To keep the sum flat, the low band gets the
//    allpass that the second split adds to the mid + high bands.
//
// 6. Half-steady loudness (always on): a loudness model (equal-loudness
//    weighting plus Zwicker's power^0.3 per band) predicts how loud the
//    mix sounds at each instant and an overall gain cancels half of the
//    wobble (in dB); see LoudnessCompensation(). It fades out as Knob 4
//    turns towards a plain tremolo, whose volume pulse is the point.
//
// 7. Style (Toggle 2). Measurements of review recordings of the Walrus
//    Audio Monumental and the Strymon Flint '61 mode (tools/trem_analyze)
//    showed four things ours does differently, and the outer positions
//    copy those measured traits (not their code or circuits, which we
//    don't have):
//    (a) the gain law: both pedals' dB curves fit a LINEAR gain,
//        1 + swing * lfo, rather than our equal-power sqrt(1 + swing *
//        lfo). For the same depth in dB the linear law spends more of the
//        cycle near the bottom of its range, with wide, round dips (it
//        needs only ~0.65 of swing for 13 dB, where sqrt needs ~0.9,
//        close to cut-off). Its gains are scaled by 1 / sqrt(1 + swing^2
//        / 2) so the average power, and so the level, matches ours;
//    (b) the crossover: ~700 Hz on the Monumental, ~330 Hz on the Flint;
//    (c) the bass/treble balance: the Monumental's treble swings less than
//        its bass (13 dB vs 10), the Flint's more (11 dB vs 20). The
//        always-on loudness correction evens the bands out somewhat, so
//        the treble/bass swing ratios that reproduce those dB figures are
//        0.45 and 2.2 (tuned by rendering the Monumental review's dry
//        clip through this effect and measuring it the same way);
//    (d) the moving notch at the crossover: moderate on the Monumental,
//        deep on the Flint (its crossover band barely moves at the LFO
//        rate but dips twice per cycle), made with the same treble-band
//        allpass the warm voicings use.
//    The middle position is ours: equal-power law, crossover and balance
//    from the Toggle 1 voicing. Toggle 1's tone (scoop, tube warmth,
//    tilt, built-in softness) applies in every style.
//
// Stereo: in mono-in builds both outputs share one set of filters (the
// inputs are the same signal), so stereo costs only a second set of gains.
#pragma once
#include <cmath>

#include "fx/brownface.h"  // SinCycle
#include "fx/crossover.h"
#include "fx/dsp.h"
#include "fx/effect.h"
#include "fx/smooth.h"
#include "fx/tap_tempo.h"

namespace fx::harmtrem_modern {

class Effect final : public EffectBase {
 public:
  const EffectInfo& Info() const override {
    static const EffectInfo info = {
        "harmtrem_modern",
        "Modern harmonic tremolo: Linkwitz-Riley split, equal-power swirl, "
        "shape morph, stereo, 2 or 3 bands.",
        {"Level (-9 to +9 dB)", "Depth (0 to 100%)",
         "Shape (sine > triangle)",
         "Phase (bass vs treble: 180 deg harmonic > 0 deg plain tremolo)",
         "Rate (0.5 to 12 Hz)",
         "Softness (0 = as voiced, up = rounder, gentler dips)"},
        {"Voicing: up=warm (brownface-matched) mid=modern down=warmer",
         "Style: up=Monument-like (700 Hz, linear) mid=ours down=Flint-like "
         "(300 Hz, linear, treble-heavy, deep notch)",
         "Bands/stereo: up=2-band mono mid=2-band stereo swap down=3-band "
         "rotating, wide stereo"},
        "Tap tempo (move Knob 5 to go back to the knob); hold 1 s to cycle "
        "the tap division 1/4 > 1/8 > triplet",
        0.0f,
    };
    return info;
  }

  void Init(float sample_rate) override {
    sr_ = sample_rate;
    rate_hz_.Init(sr_, 50.0f, 3.0f);
    depth_.Init(sr_, 20.0f, 0.5f);
    xover_hz_.Init(sr_, 30.0f, 474.0f);
    level_.Init(sr_, 20.0f, 1.0f);
    shape_.Init(sr_, 30.0f, 0.0f);
    sep_.Init(sr_, 30.0f, 0.5f);
    character_.Init(sr_, 30.0f, 0.0f);
    notch_.Init(sr_, 30.0f, 0.0f);
    mon_.Init(sr_, 30.0f, 0.0f);
    fli_.Init(sr_, 30.0f, 0.0f);
    warmer_.Init(sr_, 30.0f, 0.0f);
    softness_.Init(sr_, 30.0f, 0.5f);
    loudness_.Init(sr_, 30.0f, kHalfSteady);
    pw_coeff_ = 1.0f - std::exp(-1.0f / (0.05f * sr_));
    tap_.Init(sr_);
    tap_before_press_ = tap_;
    tap_div_ = 1.0f;
    held_samples_ = 0;
    held_ = false;
    for (auto& ch : ch_) {
      ch = Channel{};
      for (int k = 0; k < 3; ++k) {
        // Equal-loudness weighting (ISO 226, 70 phon), fitted: low shelf
        // -20 dB at 150 Hz, +3 dB bell at 3.15 kHz, low-pass at 7 kHz.
        // Fixed, so set once with the Cookbook (double maths is fine here).
        ch.kw_lo[k].Set(Biquad::kLowShelf, 150.0, -20.0, 0.6, sr_);
        ch.kw_pk[k].Set(Biquad::kPeak, 3150.0, 3.0, 0.9, sr_);
        ch.kw_lp[k].Set(Biquad::kLowPass, 7000.0, 0.0, 0.6, sr_);
      }
    }
    set_hz_ = set_char_ = set_notch_ = -1.0f;
    UpdateFilters();
    phase_ = 0.0f;
  }

  // Strength of the loudness correction (0 = natural, 1 = fully steady).
  // It has no control: the pedal always runs at half (Shiv's choice).
  // This is for tests and tuning, which need to see the bands without it.
  void SetSteadyAmount(float amount) { loudness_.Snap(amount); }

  void SetControls(const Controls& c) override {
    // A press could be the start of a hold (to change the tap division),
    // so remember the tap state from before it; if it does turn into a
    // 1 s hold, that press is taken back and the tempo is left alone.
    if (c.fs1_pressed) tap_before_press_ = tap_;
    tap_.Tap(c.fs1_pressed, c.knob[4]);
    held_ = c.fs1_held;
    rate_hz_.SetTarget(tap_.Active() ? tap_div_ * tap_.RateHz()
                                     : MapExp(c.knob[4], 0.5f, 12.0f));
    level_.SetTarget(MapDb(c.knob[0], -9.0f, 9.0f));
    depth_.SetTarget(MapLin(c.knob[1], 0.0f, 1.0f));
    shape_.SetTarget(MapLin(c.knob[2], 0.0f, 1.0f));
    // Knob 4: how far apart the bass and treble LFOs are, as a fraction of
    // a cycle. Fully left 0.5 (180 deg, harmonic tremolo), fully right 0
    // (both bands together: an ordinary volume tremolo).
    sep_.SetTarget(MapLin(c.knob[3], 0.5f, 0.0f));
    softness_.SetTarget(MapLin(c.knob[5], 0.0f, 1.0f));
    // Voicing presets. Character 0.8 is where the knob-matching against
    // harmtrem_vintage landed; "warmer" goes to 1 and adds more on top.
    // Everything glides (30 ms), so flipping a toggle doesn't click.
    const float character = c.toggle[0] == Toggle::Middle ? 0.0f
                            : c.toggle[0] == Toggle::Up ? kWarmCharacter : 1.0f;
    character_.SetTarget(character);
    // Style (Toggle 2) picks the crossover and notch; in our style they
    // come from the voicing (there's no crossover knob).
    const Toggle style = c.toggle[1];
    mon_.SetTarget(style == Toggle::Up ? 1.0f : 0.0f);
    fli_.SetTarget(style == Toggle::Down ? 1.0f : 0.0f);
    xover_hz_.SetTarget(style == Toggle::Up     ? kMonXoverHz
                        : style == Toggle::Down ? kFliXoverHz
                        : c.toggle[0] == Toggle::Middle ? kModernXoverHz
                                                        : kWarmXoverHz);
    notch_.SetTarget(style == Toggle::Up ? kMonNotch : style == Toggle::Down ? kFliNotch : character);
    warmer_.SetTarget(c.toggle[0] == Toggle::Down ? 1.0f : 0.0f);
    three_ = c.toggle[2] == Toggle::Down;
    stereo_offset_ = c.toggle[2] == Toggle::Up ? 0.0f
                     : c.toggle[2] == Toggle::Middle ? 0.5f : 0.25f;
  }

  void Process(const float* in_l, const float* in_r, float* out_l,
               float* out_r, size_t n) override {
    tap_.Tick(n);
    // Footswitch 1 held for 1 s: next tap division (once per hold).
    if (held_) {
      const bool was_short = held_samples_ < size_t(sr_);
      held_samples_ += n;
      if (was_short && held_samples_ >= size_t(sr_)) {
        tap_div_ = tap_div_ >= 3.0f ? 1.0f : tap_div_ + 1.0f;
        tap_ = tap_before_press_;  // the hold's press wasn't a tap
      }
    } else {
      held_samples_ = 0;
    }
    UpdateFilters();
    const bool shared = in_l == in_r;  // mono-in build: filter once
    const bool three = three_;
    for (size_t i = 0; i < n; ++i) {
      xover_hz_.Next();
      character_.Next();
      notch_.Next();
      mon_now_ = mon_.Next();
      fli_now_ = fli_.Next();
      ours_now_ = 1.0f - mon_now_ - fli_now_;
      warm2_now_ = warmer_.Next();
      loud_now_ = loudness_.Next();
      soft_now_ = Clamp(softness_.Next() + 0.35f * warm2_now_, 0.0f, 1.0f);
      const float depth = depth_.Next();
      const float shape = shape_.Next();
      const float sep = sep_.Next();
      const float level = level_.Next();
      phase_ += rate_hz_.Next() / sr_;
      if (phase_ >= 1.0f) phase_ -= 1.0f;
      // Character (our style only): up to 50% more swing (past cut-off at
      // high depth, for the throb).
      char_now_ = character_.Value();
      const float swing = depth * (1.0f + kWarmSwing * char_now_ * ours_now_);

      float bl[3], br[3];
      Split(ch_[0], in_l[i], three, bl);
      if (shared) {
        br[0] = bl[0], br[1] = bl[1], br[2] = bl[2];
      } else {
        Split(ch_[1], in_r[i], three, br);
      }
      float pr = phase_ + stereo_offset_;
      if (pr >= 1.0f) pr -= 1.0f;
      float gl[3], gr[3];
      float yl = Mix(bl, phase_, swing, shape, sep, three, gl);
      float yr = Mix(br, pr, swing, shape, sep, three, gr);
      // Steady loudness only cancels the wobble that comes from the bands
      // trading places. As Knob 4 moves the bands into step, the volume
      // pulse is the point (a plain tremolo), so the correction fades
      // out with it: full at 180 deg, none at 0 deg.
      steady_ = loud_now_ * 2.0f * sep;
      if (steady_ > 0.0f) {
        // The loudness model needs logs and powers, so it runs every 8th
        // sample (6 kHz, far faster than any LFO) and a one-pole glide
        // fills in between.
        if ((comp_counter_++ & 7) == 0) {
          comp_target_[0] = LoudnessCompensation(ch_[0], gl, three);
          comp_target_[1] = LoudnessCompensation(shared ? ch_[0] : ch_[1], gr, three);
        }
        comp_[0] += 0.25f * (comp_target_[0] - comp_[0]);
        comp_[1] += 0.25f * (comp_target_[1] - comp_[1]);
        yl *= comp_[0];
        yr *= comp_[1];
      } else {
        comp_[0] = comp_[1] = comp_target_[0] = comp_target_[1] = 1.0f;
      }
      out_l[i] = SoftLimit(level * yl);
      out_r[i] = SoftLimit(level * yr);
    }
  }

 private:
  struct Channel {
    LR4 split_a;        // the main crossover (2-band), or lower split (3-band)
    LR4 split_b;        // upper split (3-band only)
    Biquad low_ap;      // 3-band: matches split_b's phase on the low band
    Biquad char_ap;     // Character: phase rotation on the top band
    Biquad scoop;       // Character: broad low-mid bell before the split
    Biquad kw_lo[3], kw_pk[3], kw_lp[3];  // loudness weighting, per band
    float pw[3] = {0, 0, 0};       // weighted band power, ~50 ms average
  };

  void Split(Channel& ch, float x, bool three, float* b) {
    float low, rest;
    ch.split_a.Process(ch.scoop.Process(x), low, rest);
    float top;
    if (three) {
      float mid;
      ch.split_b.Process(rest, mid, top);
      b[0] = ch.low_ap.Process(low);
      b[1] = mid;
    } else {
      b[0] = low;
      b[1] = 0.0f;
      top = rest;
    }
    b[2] = ch.char_ap.Process(top);
    if (char_now_ > 0.0f) {
      // Tube warmth, blended in with Character (so 0 stays exactly clean).
      for (int k = 0; k < 3; ++k) b[k] += char_now_ * (brownface::Tube(b[k], 2.0f) - b[k]);
    }
    // How loud each band sounds, before the tremolo touches it (used by
    // the steady-loudness mode): weight it like the ear, then take the
    // mean square over ~50 ms, slow enough to ignore the LFO. The weighting
    // follows the ISO 226 equal-loudness contour at 70 phon (a loud-ish
    // amp in a room): 100 Hz counts 12 dB less than 1 kHz, 50 Hz 21 dB
    // less, 3 kHz about 3.5 dB more. Three biquads match it within ~2.5 dB
    // from 50 Hz to 10 kHz.
    for (int k = 0; k < 3; ++k) {
      if (k == 1 && !three) continue;
      const float w = ch.kw_lp[k].Process(ch.kw_pk[k].Process(ch.kw_lo[k].Process(b[k])));
      ch.pw[k] += pw_coeff_ * (w * w - ch.pw[k]);
      if (ch.pw[k] < 1e-12f) ch.pw[k] = 0.0f;
    }
  }

  // Applies the band gains for one LFO phase and sums the bands.
  // Writes the band gains to g (the loudness model needs them).
  //
  // sep is the phase gap between neighbouring bands' LFOs in cycles (0.5 =
  // opposite, 0 = together). The treble's LFO is a little more triangular
  // than the bass's in the warm voicings (TrebleShape).
  float Mix(const float* b, float phase, float swing, float shape, float sep,
            bool three, float* g) const {
    const float tshape = TrebleShape(shape);
    if (three) {
      // Three LFO copies, spaced 2/3 of sep apart: 120 degrees at the
      // harmonic end, so the emphasis rotates low -> mid -> high.
      const float p1 = Wrap(phase + (4.0f / 3.0f) * sep * 0.5f);
      const float p2 = Wrap(phase + (4.0f / 3.0f) * sep);
      const float ts = TrebleSwing() * swing;
      g[0] = LowTilt() * Gain(swing * ShapedLfo(phase, shape), swing);
      g[1] = Gain(swing * ShapedLfo(p1, 0.5f * (shape + tshape)), swing);
      g[2] = HighTilt() * Gain(ts * ShapedLfo(p2, tshape), ts);
    } else {
      const float ts = TrebleSwing() * swing;
      g[0] = LowTilt() * Gain(swing * ShapedLfo(phase, shape), swing);
      g[1] = 0.0f;
      g[2] = HighTilt() * Gain(ts * ShapedLfo(Wrap(phase + sep), tshape), ts);
    }
    return g[0] * b[0] + g[1] * b[1] + g[2] * b[2];
  }

  // Half-steady loudness (always on). Equal-power gains keep the measured power
  // steady, but the ear doesn't add bands up by power. Zwicker's loudness
  // model: each critical band contributes "specific loudness" that grows
  // like (power)^0.3 (that's why +10 dB sounds about twice as loud, since
  // 10^0.3 = 2), and the contributions add. So when the bass swells by
  // +3 dB and the treble drops to silence, the total loudness changes
  // even though the power didn't, and it changes more when the treble
  // carries most of what you hear.
  //
  // Per sample: loudness now N = sum over bands of (P_k * g_k^2)^0.3, with
  // P_k the band's weighted power and g_k its tremolo gain; the target
  // N_ref is the same sum with the tremolo at rest. One overall gain G
  // with G^0.6 * N = N_ref puts the loudness back:
  //   G = (N_ref / N)^(1 / 0.6)
  // It is computed from the gains themselves, not by measuring the
  // output afterwards, so it has no lag and doesn't wobble on low notes.
  // Limited to +-6 dB so a band in cut-off can't drag the rest up too far.
  //
  // One refinement: the ear sums loudness per critical band, and each of
  // our bands spans many of them. If a band's power is spread over n
  // critical bands, the sum of n * (P/n)^0.3 is n^0.7 times (P)^0.3. So
  // each band's term is scaled by (its width in 1/3 octaves)^0.7, counting
  // from 50 Hz to 8 kHz (spread_, set with the crossover). Checked on
  // guitar-1.wav against a finer 1/3-octave loudness model: without it the
  // treble-heavy half of the cycle came out ~0.3 phon too quiet.
  float LoudnessCompensation(const Channel& ch, const float* g, bool three) const {
    const float rest[3] = {LowTilt(), 1.0f, HighTilt()};
    float n = 0.0f, n_ref = 0.0f;
    for (int k = 0; k < 3; ++k) {
      if (k == 1 && !three) continue;
      if (ch.pw[k] <= 0.0f) continue;
      const float lp = FastLog2(ch.pw[k]);
      n += spread_[k] * FastExp2(0.3f * (lp + FastLog2(std::fmax(g[k] * g[k], 1e-8f))));
      n_ref += spread_[k] * FastExp2(0.3f * (lp + 2.0f * FastLog2(rest[k])));
    }
    if (n <= 0.0f || n_ref <= 0.0f) return 1.0f;
    const float log_g = Clamp((FastLog2(n_ref) - FastLog2(n)) / 0.6f, -1.0f, 1.0f);
    return FastExp2(steady_ * log_g);  // half the correction, in dB
  }

  // How far the treble swings relative to the bass. Ours: the warm
  // voicing's treble swings 0.85x as far, exactly as in harmtrem_vintage
  // (its imperfect LFO inverter); the warmer voicing ~0.66x. The other
  // styles use their measured ratios.
  float TrebleSwing() const {
    const float ours = 1.0f - (0.15f / kWarmCharacter) * char_now_ - 0.15f * warm2_now_;
    return ours_now_ * ours + mon_now_ * kMonTreble + fli_now_ * kFliTreble;
  }
  // Warm voicings: the treble LFO is part of the way from the bass's shape
  // to a triangle (a quarter of the way at the warm setting), so at
  // Shape 0 the bass is a pure sine and the treble a mostly-sine with
  // slightly straighter sides and sharper turns.
  float TrebleShape(float shape) const {
    return shape + (kTrebleTriangle / kWarmCharacter) * char_now_ * ours_now_ * (1.0f - shape);
  }
  static float Wrap(float p) { return p >= 1.0f ? p - 1.0f : p; }
  // Warmer voicing: bass band +1.6 dB, treble band -1.5 dB.
  float LowTilt() const { return 1.0f + 0.2f * warm2_now_; }
  float HighTilt() const { return 1.0f - 0.16f * warm2_now_; }

  // Band gain for one LFO value m = swing * lfo (swing = its peak).
  //
  // Our style: equal power, the square root of the band's power 1 + m.
  // Monument/Flint styles: linear, (1 + m) / sqrt(1 + swing^2 / 2). The
  // divisor is the RMS of 1 + swing * sin over a cycle, so the average
  // power (and the level) stays the same as the equal-power law's.
  // Switching styles crossfades between the two.
  //
  // Softness rounds the bottom of each dip. Without it the power runs in a
  // straight line down to 0 (or is cut off there), and in decibels, which
  // is how we hear level, that is a sharp V-shaped trough. With it the
  // power goes through a "soft floor": 0.5 * (p + sqrt(p^2 + f^2)). Far
  // above f this is just p; near 0 it bends smoothly and levels off at
  // f / 2. So the dips become rounded and a bit shallower while the peaks
  // are untouched. f grows with the Softness knob (and the warmer voicing
  // adds some by default).
  float Gain(float m, float swing) const {
    float p = 1.0f + m;
    if (soft_now_ > 0.0f) {
      const float f = 0.35f * soft_now_;
      const float q = p * p + f * f;
      p = 0.5f * (p + q * FastRsqrt(q));
    }
    if (p <= 1e-6f) return 0.0f;
    const float eq = p * FastRsqrt(p);
    const float lin_amt = 1.0f - ours_now_;
    if (lin_amt <= 0.0f) return eq;
    const float lin = p * FastRsqrt(1.0f + 0.5f * swing * swing);
    return eq + lin_amt * (lin - eq);
  }

  // LFO, -1..1, phase 0..1. shape 0 = sine, 1 = triangle, in between a
  // crossfade. A triangle spends equal time at every level (a steady,
  // even sweep with sharp turnarounds); a sine lingers at the extremes and
  // glides through the middle (rounder, "breathing").
  static float ShapedLfo(float phase, float shape) {
    const float s = brownface::SinCycle(phase);
    float t = phase + 0.25f;
    if (t >= 1.0f) t -= 1.0f;
    const float tri = 1.0f - 4.0f * std::fabs(t - 0.5f);
    return s + shape * (tri - s);
  }

  // Recompute filter coefficients when the smoothed knobs have moved
  // enough to matter (0.3% in frequency is far below what you can hear).
  void UpdateFilters() {
    const float hz = xover_hz_.Value(), c = character_.Value(), nt = notch_.Value();
    if (std::fabs(hz - set_hz_) > 0.003f * hz || std::fabs(c - set_char_) > 0.004f ||
        std::fabs(nt - set_notch_) > 0.004f) {
      // 3-band: splits an octave each side of the knob's frequency.
      const float lo = three_ ? 0.5f * hz : hz;
      const float hi = 2.0f * hz;
      // Notch (= Character in our style) 0 -> allpass 5 octaves above the
      // band (nearly no phase change in it), 1 -> 1.46x the crossover, which turns the treble
      // band about 130 degrees at the crossover: the same phase gap the
      // vintage RC filters have at 300 Hz. Past 90 degrees the two bands
      // partly cancel, most when their gains are equal, so a notch comes
      // and goes twice per cycle. (At exactly 90 degrees nothing would
      // move; at 180, notch ~1.12, it gets deep and narrow.)
      const float split_top = three_ ? hi : hz;
      const float ap_hz = split_top * std::exp2(0.55f + 4.45f * (1.0f - nt));
      // Broad scoop centred between the bands (in 3-band mode, on the
      // lower split, where the vintage gap sits), up to -5.5 dB.
      const float scoop_hz = three_ ? lo : hz;
      for (auto& ch : ch_) {
        ch.split_a.Set(lo, sr_);
        ch.split_b.Set(hi, sr_);
        SetAllpass(ch.low_ap, hi, kButterworthQ, sr_);
        SetAllpass(ch.char_ap, Clamp(ap_hz, 20.0f, 0.45f * sr_), 0.6f, sr_);
        SetPeak(ch.scoop, scoop_hz, -5.5f * c, 0.5f, sr_);
      }
      set_hz_ = hz;
      set_char_ = c;
      set_notch_ = nt;
      set_three_ = three_;
      // Band widths in 1/3 octaves, for the loudness model.
      auto thirds = [](float a, float b) { return std::fmax(1.0f, 3.0f * std::log2(b / a)); };
      const float lo_edge = std::fmax(lo, 51.0f), hi_edge = std::fmin(three_ ? hi : hz, 7900.0f);
      spread_[0] = std::pow(thirds(50.0f, lo_edge), 0.7f);
      spread_[1] = std::pow(thirds(lo, hi), 0.7f);
      spread_[2] = std::pow(thirds(three_ ? hi_edge : std::fmax(hz, 51.0f), 8000.0f), 0.7f);
    } else if (three_ != set_three_) {
      set_hz_ = -1.0f;  // band layout changed: recompute next block
      UpdateFilters();
    }
  }

  float sr_ = 48000.0f;
  // Toggle 1 up: the voicing matched to harmtrem_vintage (0.40 dB away).
  static constexpr float kWarmCharacter = 0.8f;
  // Crossovers per voicing (Hz). Modern: the old Knob 3 at noon.
  static constexpr float kModernXoverHz = 474.0f;
  static constexpr float kWarmXoverHz = 300.0f;
  // Warm: extra swing (vs Depth) and how far the treble LFO leans
  // towards a triangle.
  static constexpr float kWarmSwing = 0.5f;
  static constexpr float kTrebleTriangle = 0.25f;
  // Loudness correction strength (Shiv: always half steady).
  static constexpr float kHalfSteady = 0.5f;
  // Styles measured from review recordings (tools/trem_analyze/README.md):
  // crossover, treble swing vs bass, and moving-notch amount.
  static constexpr float kMonXoverHz = 700.0f, kMonTreble = 0.45f, kMonNotch = 1.0f;
  static constexpr float kFliXoverHz = 280.0f, kFliTreble = 2.2f, kFliNotch = 1.12f;

  Smoothed rate_hz_, depth_, xover_hz_, level_, shape_, character_, warmer_, softness_;
  Smoothed loudness_, sep_, notch_, mon_, fli_;
  float mon_now_ = 0.0f, fli_now_ = 0.0f, ours_now_ = 1.0f;
  float steady_ = 0.0f;
  float warm2_now_ = 0.0f, soft_now_ = 0.0f, loud_now_ = 0.0f;
  float pw_coeff_ = 0.0f;
  float spread_[3] = {1.0f, 1.0f, 1.0f};
  float comp_[2] = {1.0f, 1.0f}, comp_target_[2] = {1.0f, 1.0f};
  uint32_t comp_counter_ = 0;
  float tap_div_ = 1.0f;
  size_t held_samples_ = 0;
  bool held_ = false;
  TapTempo tap_, tap_before_press_;
  Channel ch_[2];
  float set_hz_ = -1.0f, set_char_ = -1.0f, set_notch_ = -1.0f;
  bool set_three_ = false;
  float char_now_ = 0.0f;  // Character, smoothed, this sample
  float phase_ = 0.0f;
  float stereo_offset_ = 0.0f;
  bool three_ = false;
};

}  // namespace fx::harmtrem_modern

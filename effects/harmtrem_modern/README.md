# harmtrem_modern

**What it does:** an original modern harmonic tremolo aimed at the smooth,
wide sound of high-end pedals such as the Strymon Flint and Walrus Audio
Monument (no code or voicing from either). It keeps your dry tone intact
at low depth, keeps the level even while it swirls, and adds shape,
stereo, three-band and tap-tempo options. This is **approach 3** of the
harmonic tremolo comparison (see [harmtrem_vintage](../harmtrem_vintage/README.md)
and [harmtrem_neural](../harmtrem_neural/README.md)).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Level | -9 to +9 dB, 0 dB at noon |
| Knob 2 | Depth | 0 to 100% (linear) |
| Knob 3 | Shape | sine (left) -> triangle (right), a crossfade |
| Knob 4 | Phase | bass vs treble LFO: 180 deg (left, harmonic tremolo) -> 0 deg (right, both bands together: a plain tremolo); 90 deg at noon |
| Knob 5 | Rate | 0.5 to 12 Hz (log taper), about 2.4 Hz at noon |
| Knob 6 | Softness | 0 = dips as voiced; up = rounder, gentler dips (peaks unchanged) |
| Toggle 1 | Voicing | up = warm (matched to harmtrem_vintage, 300 Hz crossover), middle = modern (clean, 474 Hz), down = warmer (more bass/treble bias, softer, 300 Hz) |
| Toggle 2 | Style | up = Monument-like (700 Hz crossover, linear gain law, treble swings less), middle = ours (equal-power, crossover and balance from the voicing), down = Flint-like (280 Hz, linear, treble swings much more, deep moving notch) |
| Toggle 3 | Bands / stereo | up = 2 bands, mono; middle = 2 bands, stereo swap (bass left while treble right); down = 3 bands rotating, wide stereo (90 deg) |
| Footswitch 1 | Tap tempo | tap twice to set the rate; hold 1 s to cycle the tap division 1/4 > 1/8 > triplet (the hold doesn't count as a tap); move Knob 5 to go back to the knob |

## What the research said, and what this does about it

Reviews of these pedals praise an "elastic, phasey" brownface sound that
stays smooth, rich stereo movement, LFO shape choices from smooth to
choppy, tap tempo with divisions, and blends of harmonic and ordinary
(optical) tremolo. In this design:

- **Crossover:** a 4th-order Linkwitz-Riley split (`core/fx/crossover.h`).
  The two bands are always in phase and add back to a perfectly flat
  response, so at zero depth you hear your dry tone (tested to +-0.2 dB),
  and the bands never cancel by accident.
- **Equal-power gains:** sqrt(1 + depth x LFO) and sqrt(1 - depth x LFO).
  Their squares always add to 2, so the total loudness stays steady through
  the cycle (tested: within 0.5 dB while each band swings over 20 dB).
- **Voicings** (Toggle 1) add the brownface's warmth back on purpose
  (see "Matching the vintage sound" and "Voicings" below).
- **Three bands:** a second split an octave either side of the crossover, with LFO copies 120 degrees apart. The emphasis rotates through
  bass, mids and treble: closer to a rotary speaker or a slow phaser.
- **Stereo:** mono-in builds share one set of filters for both sides, so
  stereo modes cost almost nothing extra.

## Matching the vintage sound (Character)

Shiv found harmtrem_vintage the warmest and this design the smoothest, and
asked for this one tuned towards the vintage sound. Method: run both on
`recordings/guitar-1.wav`, and in 1/3-octave bands from 63 Hz to 8 kHz
measure each band's gain against the dry recording every 20 ms. For each
band that gives the typical gain (median) and how far it swings (10th and
90th percentiles). The "distance" is the average difference over all
bands and all three numbers, in dB. A grid search over the knobs found the
closest settings.

What the measurements showed about the vintage sound: a broad dip of
about 5 dB at 250-400 Hz; the bass dipping about 10 dB per cycle but the
treble only about 6; and more level overall (its makeup gain).

| Version | Settings | Distance to vintage |
| --- | --- | --- |
| Original modern, default knobs | K2 0.8, K6 0.3, rest noon | 3.4 dB |
| Original code, best knobs | K2 0.5, K3 0.3, K4 0.66, K5 0.6, K6 0.8 | 1.25 dB |
| With the new Character voicing | K2 0.7, K3 0.3 (~300 Hz), K4 0.74, K5 0.6, K6 0.8 | 0.40 dB |

The knobs alone couldn't make the bass swing deeper than the treble or
make a broad scoop (the old Character made a narrow, deep notch instead).
So Character now fades in five things taken from the circuit model: a
wide -5.5 dB bell at the crossover; a treble swing 0.85x the bass's (the
vintage LFO inverter's mismatch) and up to 30% more swing; the tube
oscillator's lopsided LFO bend; mild tube saturation per band; and an
allpass that turns the treble about 130 degrees at the crossover (the
same phase gap the vintage RC filters have at 300 Hz), which makes a
1-2 dB notch that comes and goes as the bands cross, like the vintage one.
Character 0 is still exactly the clean design. (Character was a knob
during this matching; it is now set by the Toggle 1 voicings.)

Clips: `harmonic-tremolo-warm/` (01 vintage, 02 original modern,
03 original code with matched knobs, 04 new Character voicing).

## Warm voicing, round 3: vintage treble sweep, new curve shapes

Shiv found the warm voicing still short of the vintage model and asked
for: the treble's sweep kept the same as the vintage, new shapes for the
bass and treble curves (the treble slightly more triangular than the
bass, both mostly sine), and a new knob layout with Shape and Phase.

- **Treble sweep.** The warm voicing's treble swings 0.85x as far as the
  bass, as in the vintage circuit, and Depth gets up to 50% more swing.
  At Depth 0.7 the treble's extremes above 1 kHz on guitar-1.wav (2nd
  and 98th percentile gain vs dry) are -3.0 / +6.8 dB, against the
  vintage model's -2.9 / +6.9 dB at stock.
- **Curve shapes.** The tube-oscillator bend is gone. Each band now has
  its own LFO shape: Knob 3 sets the bass's (sine to triangle), and the
  treble's sits a quarter of the way from there to a triangle (in the
  warm voicings only; the modern voicing uses the same shape for both).
  A sine lingers at the extremes and glides through the middle; a
  triangle sweeps at an even speed and turns around sharply.
- **Crossover** is now part of the voicing: 300 Hz for warm and warmer
  (still the best match), 474 Hz for modern.
- **Phase (Knob 4)** slides the treble LFO from opposite the bass to in
  step with it. In step, the bands rise and fall together: an ordinary
  tremolo with the same voicing. The loudness correction fades out
  as Phase moves that way, since the volume pulse is then the point.

Closest settings to the vintage model at stock: K1 0.73, K2 0.7, K3 0,
K4 0, K5 0.654 (4 Hz). The distance metric below is 0.53 dB (0.49 above
400 Hz), a little more than the 0.40 of round 2 because the shapes now
differ on purpose: the vintage LFO is a flattened sine, which spends more
time near its peaks than a sine does.

## Styles (Toggle 2), measured from the Monumental and Flint

Shiv asked for the pedals' styles on a toggle, with the loudness
correction fixed at half steady (it had its own toggle before). The
traits come from measuring Bonedo review clips with `tools/trem_analyze`
(see its README for the method and the pedals' numbers): both pedals'
level curves fit a linear gain law, and they differ in crossover,
bass/treble balance and how deep the moving notch at the crossover is.
Each style sets those four things; Toggle 1's tone (scoop, tube warmth,
tilt, softness) still applies.

Check: Bonedo's dry Tele clip from the Monumental review, rendered with
Toggle 1 middle, Shape 0, Phase 0, measured the same way:

| | Crossover | Bass / treble swing | Lower-half time | Loudness wobble 1x |
| --- | --- | --- | --- | --- |
| Walrus Monumental (review clip) | ~710 Hz | 13.3 / 9.9 dB | 0.42 | 4.6 phon |
| Ours, Monument-like, Depth 0.85 | ~700 Hz | 14.2 / 10.9 dB | 0.47 | 3.3 phon |
| Strymon Flint '61 (review clip) | ~330 Hz | 11.3 / 19.9 dB | 0.35 | 5.8 phon |
| Ours, Flint-like, Depth 0.42 | ~285 Hz | 13.0 / 18.0 dB | 0.29 | 3.6 phon |

The remaining loudness gap is the half-steady correction doing its job;
the pedals don't have one. The Flint's notch is deeper than ours (its
crossover band barely moves at the LFO rate); a deeper allpass setting
made the bass swing too far, so this is the compromise.

## Voicings, softness and steady loudness

- **Up, warm:** Character 0.8, matched to harmtrem_vintage (see above).
- **Middle, modern:** Character 0, the clean design.
- **Down, warmer:** Character 1, the treble swinging ~0.66x as far as the
  bass (warm: 0.85x), the bass band +1.6 dB and treble -1.5 dB, and
  softness +0.35 on top of Knob 6. Tested at Depth 0.55: the bass swings
  4.4 dB more than the treble, against 1.9 dB for warm and 0 for modern.

**Softness.** Each band's power runs 1 + swing x LFO; with no softness it
heads straight for 0 (a sharp V in decibels, which is how we hear level).
Softness passes it through a "soft floor", 0.5 x (p + sqrt(p^2 + f^2)),
which leaves the peaks alone but rounds the bottom of each dip. At full
depth, Softness 1 lifts the deepest dip from -48 dB to about -20 dB.

**Steady loudness (always half).** Equal-power gains keep the *measured* power steady,
but the ear sums loudness per critical band, each growing like
power^0.3 (Zwicker), after weighting by the equal-loudness contour (ISO
226 at 70 phon: 100 Hz counts 12 dB less than 1 kHz). So a band swing
still sounds like a level swing, mostly at twice the LFO rate (both
"bands equal" moments are quieter) and once per cycle (whichever band
the ear favours). The effect predicts the loudness from each band's
weighted power and its current gain and applies one gain to cancel the
change, up to +-6 dB, computed at 6 kHz with a glide. Measured on
guitar-1.wav with a finer 1/3-octave loudness model (not the pedal's own):

(The table is from when this had a toggle: natural / steady. The pedal
now always runs half way, in dB.)

| Voicing | Natural wobble | Steady wobble |
| --- | --- | --- |
| Modern | 1.5 phon | 0.5 phon |
| Warm | 3.4 phon | 1.0 phon |
| Warmer | 2.2 phon | 1.5 phon |

(Measured in round 2, before the shape changes.) (10th-90th percentile spread over 20 ms frames, relative to the dry
recording; 10 phon = twice as loud. A plain volume tremolo at 60% depth
measures 7.3, the vintage model 2.7.)

Clips: `harmonic-tremolo-voicings/`.

## Seed3 CPU (estimate)

Counted on an emulated Cortex-M7 (qemu, 48-sample blocks, divides and
square roots weighted at 14 cycles), as a share of the 480k-cycle budget:

| Mode | Cycles / block | Load |
| --- | --- | --- |
| Modern voicing, 2 bands | ~52k | ~11% |
| Warm or warmer voicing, 2 bands | ~65k | ~13% |
| + loudness correction (now always on) | ~70k | ~15% |
| 3 bands, warm, loudness correction | ~117k | ~24% |
| same, true stereo input (`STEREO_IN=1`) | ~147k | ~31% |

Measured before round 3; its changes (one more LFO evaluation, no tube
bend on the LFO) should leave this within a few percent. For scale, the same method gives the Terrarium octave port ~229k (48%).
Confidence about +-25%. Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_modern`.

## Known limitations

- Shapes go from sine to triangle only (the square end was dropped for
  Shiv's Shape knob); no random or ramp LFO yet.
- No crossover knob any more: it is fixed per voicing.
- No expression pedal input (the Hothouse has none).

## Review notes
- [x] Flat at zero depth (2 and 3 bands), opposite phase with equal power,
      voicing notch, scoop and bass/treble bias per voicing, softness,
      half-steady loudness, the two styles' balance and linear law,
      3-band rotation, stereo swap, the tap division
      hold, the Phase knob and the warm treble's triangle lean each have
      a test.
- [ ] CPU on the pedal: avg __ % / max __ %

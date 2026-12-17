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
| Knob 1 | Rate | 0.5 to 12 Hz (log taper), about 2.4 Hz at noon |
| Knob 2 | Depth | 0 to 100% (linear) |
| Knob 3 | Crossover | 150 to 1500 Hz (log), 474 Hz at noon (about 300 Hz at 0.3 matches the vintage model) |
| Knob 4 | Level | -9 to +9 dB, 0 dB at noon |
| Knob 5 | Shape | triangle (left) -> sine (noon) -> rounded square (right), continuous |
| Knob 6 | Softness | 0 = dips as voiced; up = rounder, gentler dips (peaks unchanged) |
| Toggle 1 | Voicing | up = warm (matched to harmtrem_vintage), middle = modern (clean), down = warmer (more bass/treble bias, softer) |
| Toggle 2 | Loudness | up = natural, middle = half steady, down = steady perceived loudness |
| Toggle 3 | Bands / stereo | up = 2 bands, mono; middle = 2 bands, stereo swap (bass left while treble right); down = 3 bands rotating, wide stereo (90 deg) |
| Footswitch 1 | Tap tempo | tap twice to set the rate; hold 1 s to cycle the tap division 1/4 > 1/8 > triplet (the hold doesn't count as a tap); move Knob 1 to go back to the knob |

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
- **Three bands:** a second split an octave either side of the crossover
  knob, with LFO copies 120 degrees apart. The emphasis rotates through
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

## Voicings, softness and steady loudness

- **Up, warm:** Character 0.8, the closest match to harmtrem_vintage
  (0.40 dB with Knob 6 at 0).
- **Middle, modern:** Character 0, the clean design.
- **Down, warmer:** Character 1, the treble swinging 0.7x as far as the
  bass (warm: 0.88x), the bass band +1.6 dB and treble -1.5 dB, and
  softness +0.35 on top of Knob 6. Tested: the bass dips 5.5 dB deeper
  than the treble, against 2.7 dB for warm and 0 for modern.

**Softness.** Each band's power runs 1 + swing x LFO; with no softness it
heads straight for 0 (a sharp V in decibels, which is how we hear level).
Softness passes it through a "soft floor", 0.5 x (p + sqrt(p^2 + f^2)),
which leaves the peaks alone but rounds the bottom of each dip. At full
depth, Softness 1 lifts the deepest dip from -48 dB to about -20 dB.

**Steady loudness.** Equal-power gains keep the *measured* power steady,
but the ear sums loudness per critical band, each growing like
power^0.3 (Zwicker), after weighting by the equal-loudness contour (ISO
226 at 70 phon: 100 Hz counts 12 dB less than 1 kHz). So a band swing
still sounds like a level swing, mostly at twice the LFO rate (both
"bands equal" moments are quieter) and once per cycle (whichever band
the ear favours). Toggle 2 predicts the loudness from each band's
weighted power and its current gain and applies one gain to cancel the
change, up to +-6 dB, computed at 6 kHz with a glide. Measured on
guitar-1.wav with a finer 1/3-octave loudness model (not the pedal's own):

| Voicing | Natural wobble | Steady wobble |
| --- | --- | --- |
| Modern | 1.5 phon | 0.5 phon |
| Warm | 3.4 phon | 1.0 phon |
| Warmer | 2.2 phon | 1.5 phon |

(10th-90th percentile spread over 20 ms frames, relative to the dry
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
| + steady loudness | ~70k | ~15% |
| 3 bands, warm, steady loudness | ~117k | ~24% |
| same, true stereo input (`STEREO_IN=1`) | ~147k | ~31% |

For scale, the same method gives the Terrarium octave port ~229k (48%).
Confidence about +-25%. Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_modern`.

## Known limitations

- Shapes are tri/sine/square only; no random or ramp LFO yet.
- The blend with an ordinary volume tremolo (earlier Toggle 3 down) was
  removed: it adds exactly the loudness wobble Toggle 2 now removes.
- No expression pedal input (the Hothouse has none).

## Review notes
- [x] Flat at zero depth (2 and 3 bands), opposite phase with equal power,
      voicing notch, scoop and bass/treble bias per voicing, softness,
      steady loudness, 3-band rotation, stereo swap and the tap division
      hold each have a test.
- [ ] CPU on the pedal: avg __ % / max __ %

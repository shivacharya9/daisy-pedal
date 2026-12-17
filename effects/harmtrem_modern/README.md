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
| Knob 3 | Crossover | 150 to 1500 Hz (log), 474 Hz at noon |
| Knob 4 | Level | -9 to +9 dB, 0 dB at noon |
| Knob 5 | Shape | triangle (left) -> sine (noon) -> rounded square (right), continuous |
| Knob 6 | Character | 0 = clean and flat; turning up morphs into the brownface's warmth: low-mid scoop, bass swinging deeper than treble, tube-shaped LFO, tube saturation, moving notch |
| Toggle 1 | Tap division | up = 1 cycle per tap, middle = 2 (eighths), down = 3 (triplets) |
| Toggle 2 | Stereo | up = mono, middle = wide (right LFO 90 deg ahead), down = swap (180 deg: bass left while treble right) |
| Toggle 3 | Bands | up = 2 bands, middle = 3 bands rotating (bass -> mids -> treble), down = 2 bands + a gentle volume tremolo |
| Footswitch 1 | Tap tempo | taps set the rate (times the Toggle 1 division); move Knob 1 to go back to the knob |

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
- **Character** morphs from the clean voice into the brownface's warmth
  (see "Matching the vintage sound" below).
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
Character 0 is still exactly the clean design.

Clips: `harmonic-tremolo-warm/` (01 vintage, 02 original modern,
03 original code with matched knobs, 04 new Character voicing).

## Seed3 CPU (estimate)

Counted on an emulated Cortex-M7 (qemu, 48-sample blocks, divides and
square roots weighted at 14 cycles), as a share of the 480k-cycle budget:

| Mode | Cycles / block | Load |
| --- | --- | --- |
| 2 bands, any stereo mode | ~44k | ~9% |
| 2 bands + volume (Toggle 3 down) | ~61k | ~13% |
| 3 bands | ~85k | ~18% |
| 3 bands, true stereo input (`STEREO_IN=1`) | ~103k | ~21% |

(Measured with Character above zero; the warm voicing's saturation and
LFO bend cost about 2-3 points. At Character 0, 2 bands is ~8%.)

For scale, the same method gives the Terrarium octave port ~229k (48%).
Confidence about +-25%. Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_modern`.

## Known limitations

- Shapes are tri/sine/square only; no random or ramp LFO yet.
- No expression pedal input (the Hothouse has none).

## Review notes
- [x] Flat at zero depth (2 and 3 bands), opposite phase with equal power,
      character notch, scoop and bass-deeper swing, 3-band rotation and
      tap division each have a test.
- [ ] CPU on the pedal: avg __ % / max __ %

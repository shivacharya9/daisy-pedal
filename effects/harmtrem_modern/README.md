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
| Knob 6 | Character | 0 = clean and flat; turning up adds a moving notch and a sharper "throb" like the vintage circuit |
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
- **Character** puts the vintage flavour back on purpose: an allpass
  filter rotates the treble band's phase by up to 180 degrees at the
  crossover, so a notch appears and sweeps each time the bands pass
  through equal level; and the swing goes past "off" for a sharper dip.
- **Three bands:** a second split an octave either side of the crossover
  knob, with LFO copies 120 degrees apart. The emphasis rotates through
  bass, mids and treble: closer to a rotary speaker or a slow phaser.
- **Stereo:** mono-in builds share one set of filters for both sides, so
  stereo modes cost almost nothing extra.

## Seed3 CPU (estimate)

Counted on an emulated Cortex-M7 (qemu, 48-sample blocks, divides and
square roots weighted at 14 cycles), as a share of the 480k-cycle budget:

| Mode | Cycles / block | Load |
| --- | --- | --- |
| 2 bands, any stereo mode | ~29k | ~6% |
| 2 bands + volume (Toggle 3 down) | ~39k | ~8% |
| 3 bands | ~55k | ~12% |
| 3 bands, true stereo input (`STEREO_IN=1`) | ~65k | ~14% |

For scale, the same method gives the Terrarium octave port ~229k (48%).
Confidence about +-25%. Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_modern`.

## Known limitations

- Shapes are tri/sine/square only; no random or ramp LFO yet.
- No expression pedal input (the Hothouse has none).

## Review notes
- [x] Flat at zero depth (2 and 3 bands), opposite phase with equal power,
      character notch, 3-band rotation and tap division each have a test.
- [ ] CPU on the pedal: avg __ % / max __ %

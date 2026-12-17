# octave_terrarium

**What it does:** adds an octave down, an octave up and two octaves down
to everything you play, chords included. This is **version 6a** of the
poly-octave comparison: a faithful port of Steven Schulteis's
[Terrarium Poly Octave](https://github.com/schult/terrarium-poly-octave)
(MIT licence), the pedal in the PedalPCB forum demo. It is the reference
the other versions are compared against.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 6 | Sub high-pass | 0 = off, 1 = 250 Hz (noon = 125 Hz): only input above it makes an octave down (24 dB/octave-like slope, by band centre, both down voices) |
| Toggle 1 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half of that, plus "bass voicing" on the sub (below), down = flat |
| Toggle 2 | Sub low-pass | up = off, middle = 1 kHz, down = 600 Hz: only input below it makes an octave down (by band centre) |
| Toggle 3 | Octave up | up = original. middle = fast: phase-corrected, reaches full level ~2.5x sooner (not in the original). down = fast, with a slower frequency average (a little cleaner) |

The Terrarium's own knobs are log-tapered with unity at noon; here they
are linear, also with unity at noon. Its EQ is always on; Toggle 1 adds
the half and flat settings so you can hear what the EQ does.

## How it works

```
in -> 48k -> 16k -> 8k (the Terrarium's FIR filters, 1.8 kHz pass band)
   -> 80 complex 2-pole Butterworth band-passes, 60 Hz to 1.7 kHz
   -> per band: up = Re(y^2/|y|), down = sqrt(y) with exact sign
      unwrapping, down2 = sqrt of the down
   -> sum all bands -> levels -> 8k -> 48k -> octave EQ -> + dry
```

What it does differently from our v2 and v5, which use the same paper:

1. **Narrow low bands.** Centres follow 480 x 2^(0.027 n) - 420 Hz, which
   is nearly linear at the bottom: bands 9 Hz apart at 60 Hz, 16 Hz at
   440 Hz, 27 Hz at 1 kHz, each twice its spacing wide. Our v2 used ERB
   widths (3 to 4x wider at 440 Hz) and v5 wider still. Narrow bands keep
   close notes apart, which is where the clean sound comes from.
2. **Butterworth bands**: a flat top and steeper skirts than cascaded
   one-poles.
3. **Exact sign unwrapping for the octave down**: the square root's sign
   flips whenever the band's arrow crosses the negative real axis. No
   neighbour voting.
4. **Dark octave EQ**: highs -11 dB, lows +5 dB.
5. **Simple**: no phase or level correction, no tracking.

**One addition (Toggle 3, "fast up")**: why is the original's octave up
so slow? Each band near a partial hears it shifted by its own filter phase
(up to +-90 degrees off-centre). Doubling doubles those shifts, so the
bands' octaves add up partly out of step, and the sum only settles once
the narrow filters have fully rung up. The fast mode measures each band's
frequency (averaged over 2 or 8 ms) and undoes the filter's phase there
before doubling. The bands then add in step from the start.

## Measured (desktop)
- On Shiv's guitar recording ("wrong" sound vs octave, lower is
  cleaner, octave-alone renders, same metric as before):

  | Version | Sub | Up |
  | --- | --- | --- |
  | **v6a, flat EQ** | **-7.5 dB** | **-13.4 dB** |
  | v6a, flat EQ, fast up (mid / down) | | -11.4 / -12.2 dB |
  | v6a, Terrarium EQ | -7.3 dB | -12.0 dB |
  | v4b clean | -7.2 dB | -14.2 dB |
  | v3 clean | -6.8 dB | -10.7 dB |
  | v5 best (down speed, resynth) | -5.9 dB | -6.4 dB |
  | v2 | -6.3 dB | -3.8 dB |

- **Latency is the price.** The forum post quotes ~4 ms from an impulse
  test, but the narrow bands take a while to reach full level. Time to
  half level, on a 3-harmonic tone:

  | Note | Sub | Up (original) | Up (fast) |
  | --- | --- | --- | --- |
  | A4 | 8 ms | 28 ms | 11-12 ms |
  | Low E | 17-19 ms | 62-67 ms | 30-31 ms |

  The octave up fades in over 20-60 ms rather than arriving late in one
  step. Because the dry signal is immediate, this sounds like a quick swell
  rather than a slapback.
- E2 + B2: the stray sum tone in the octave up is about 1/6 of the
  octaves (v2: 0.8).
- Single-sine purity: 27 to 60+ dB.
- E2 + B2 with the fast up: the sum tone is ~1/30 of the octaves.
- Porting note: the Terrarium's ring buffers index newest-first. Reading
  them oldest-first reverses the asymmetric interpolation filters and
  leaves 16 kHz images (a faint whine) 16 dB down. The port keeps their
  order.

## Known limitations
- The octave up is slow to speak (see above). Fast, staccato playing gets
  less octave up.
- Level is not flat: about ±3 dB across the range, and it falls off
  above ~1.2 kHz.
- The resampling filters are designed for 48 kHz (as on the Terrarium).

## Review notes
- [x] Generic tests pass. Own tests: sines down and up from 82 to
      800 Hz, two octaves down, nothing above 2 kHz, power chord keeps
      E1 + B1, less intermodulation than v2, EQ darkens, fast up speaks
      at least 2x sooner, dry-only clean.
- [x] Memory: no SDRAM; firmware SRAM 26 KB. Flash 89.6%.
- [x] CPU estimate: about 0.7x v2's on desktop.
- [ ] CPU on the pedal (build with `LOG=1`): avg __ % / max __ %
- [ ] Listen next to the forum demo.

## Sub band-pass (added 2026-12-17)

The sub had too much low end and too little clarity, so what feeds it
can be band-limited (`core/fx/sub_band.h`). The high-pass mostly removes
the sub of the low E and A strings' fundamentals (41-55 Hz), the
boomiest part; the low-pass removes the sub of upper partials (fizz).
On the test recording, a 125 Hz high-pass cuts the share of sub energy
below 60 Hz from ~10% to ~2%. The off-target score stays within
0.5 dB, so this is a matter of balance and taste: listen to the
renders in `octave-v11-sub-band/`.

## Bass voicing (Octave EQ middle, added 2026-12-17)

The sub sounded boomy. Measured in 1/3 octaves on the test recording,
its energy peaks at 50-63 Hz (the low E and A strings' subs, 41-55 Hz)
and 400-800 Hz sits 15-22 dB below that. A mixed bass guitar peaks
around 80-150 Hz and keeps its 500 Hz-1 kHz definition only ~6-12 dB
down. So the middle EQ position adds, on the octave downs only and after
octaving (`SubVoicing` in `core/fx/sub_band.h`): high-pass 45 Hz,
-4 dB at 58 Hz, +2 dB at 110 Hz, +6 dB at 500 Hz. Result: the sub's peak
moves to 100-200 Hz, 50-63 Hz drops 3-5 dB, 400-630 Hz rises 6-7 dB.
EQ after octaving reshapes every note's sub the same way; the sub
high-pass (Knob 6) acts before octaving and removes whole low notes'
subs instead.

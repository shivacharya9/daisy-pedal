# octave_nb

**What it does:** adds an octave down and an octave up to everything you
play, chords included, and is built to feel immediate. This is **version 5**
of the poly-octave comparison. It uses the same idea as the PedalPCB
Terrarium poly-octave demo and our v2 (`octave_fb`): many narrow complex
band-pass filters, each one's phase doubled or halved. v5 adds a latency
limit, ignores everything above 2 kHz, and has a toggle that switches
between three ways of turning the bands into octaves.

| | v1 PV | v2 | v3 | v4b | **v5** |
| --- | --- | --- | --- | --- | --- |
| Latency, A4 (to half level) | 27-107 ms | 6 ms | 5-11 ms | 39-67 ms | **1-6 ms** |
| Latency, low E | | 10 ms | 9-24 ms | | **0-9 ms (up), ~17 ms (mid, down)** |

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Knob 4 | Octave up tone | two gentle low-passes on the octave up: 0 = 1.5 kHz (dark), 1 = 6 kHz (open) |
| Toggle 1 | Speed | up = every band ~4 ms (like the Terrarium). middle = ~4 ms, or 3 cycles of the note if that is longer (below ~750 Hz). down = ~10 ms, or 3 cycles below ~300 Hz (the cleanest). Flipping it fades the octaves out and back in |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (4th-order, by the frequency each band hears, octave-down voice only) |
| Toggle 3 | Bands | up = SUM: every band plays (Terrarium / v2). middle = OWN: only the band closest to each partial plays it (v3). down = RESYNTH: like OWN, but each partial is played by smooth oscillators at 2f and f/2 |

Knobs 1-3 and Toggle 2 match the other octave versions, so the same
settings compare them.

## How it works

```
in -> low-pass, 48k -> 12k -> 55 Hz high-pass
   -> 28 to 56 complex band-pass filters, 60 Hz to 2 kHz, 2 poles each
      (no band narrower than the speed allows)                         [L]
   -> per band: remove the band's "image" (its echo of -f)             [I]
                measure the frequency it hears, averaged over 1-2 ms
                undo the filter's phase and gain at that frequency
                up   = doubled angle, down = halved angle (sign kept
                       in step with the neighbours)
   -> SUM / OWN / RESYNTH (Toggle 3)
   -> high-passes, up tone (Knob 4), levels -> 48 kHz -> + dry -> soft limit
```

The `effect.h` header comment has the details. The new ideas in v5:

1. **Latency first [L].** A band-pass filter needs about 1 / (pi x width)
   seconds per pole to respond, so a narrow band is a slow band. v2 and v3
   used the ear's ERB widths, which are only 20-30 Hz at the bottom: up to
   25 ms on a low E. v5 never makes a band narrower than the speed
   toggle's target allows.
2. **Image cancellation [I].** A wide band centred on +f still hears a
   little of the mirror frequency -f. Squaring that mix makes stray tones
   ~25 dB down. The band's response is known exactly, so v5 subtracts the
   mirror. Single notes come out 47-60 dB clean even in the fastest mode.
3. **Low notes may take a few cycles [P].** A low E's sub repeats every
   24 ms, so you can't hear it sooner than about one cycle, however fast
   the filter is. The middle and down speeds let a band take 3 cycles of
   its note when that is longer than the target. That makes the low bands
   narrow enough to tell E2 from B2 (41 Hz apart). Without it, power
   chords on the low strings lose one of their subs.
4. **Nothing above 2 kHz [A]**, as in the Terrarium. Fewer collisions
   between crowded upper harmonics, and a darker octave up.
5. **Flat level in SUM mode.** Overlapping bands add up unevenly, so each
   band divides by the summed response at the frequency it hears. SUM
   mode's sub sign follows the louder neighbour, so bands that hear the
   same partial can't cancel each other.

## Measured (desktop)
- Level is flat within about 2 dB from 82 Hz to 1.8 kHz at every setting
  (~2.5 dB down at 70 Hz). Purity on a single sine: 47 to 60+ dB.
- Latency to half level for a 3-harmonic tone:

  | Speed | A4 sub / up | Low E sub / up |
  | --- | --- | --- |
  | up | 0-3 / 3-4 ms | 0-9 / 0-5 ms |
  | middle | 1-5 / 3-5 ms | 0-17 / 16-18 ms |
  | down | 1-5 / 3-6 ms | 17-18 / 16-18 ms |

- Low E power chord (E2 B2 E3), sub: at the up speed one of E1 / B1
  drops out in every Bands mode. At middle and down both are there.
- E2 + B2 together, the stray sum tone (206 Hz) in the octave up, as a
  fraction of the weaker octave: SUM at the down speed 0.08 (v2: 0.83;
  the test requires under half of v2's). At the up speed it is 2-3.5x
  the octaves, in every Bands mode.

- On Shiv's guitar recording, "wrong" sound relative to the octave (lower
  is cleaner; octave-alone renders, same metric as v3/v4):

  | Version | Sub | Up |
  | --- | --- | --- |
  | v2 | -6.3 dB | -3.8 dB |
  | v3 clean (~24 ms on low E) | -6.8 dB | -10.7 dB |
  | v4b clean (39-67 ms) | -7.2 dB | -14.2 dB |
  | v5 up speed (SUM / OWN / RESYNTH) | +6.6 / +5.6 / +6.2 dB | -0.3 / 0.0 / +1.1 dB |
  | v5 mid speed | -5.0 / -3.9 / -5.2 dB | -2.8 / -1.7 / -4.4 dB |
  | v5 down speed | -5.1 / -4.6 / -5.9 dB | -4.5 / -3.2 / -6.4 dB |

  The metric only credits partials below 1.4 kHz, so it is a little unfair
  to v5's octave up, which goes to 2 kHz.

## Known limitations
- Speed costs cleanliness. Even the down speed is not as clean as v3
  clean or v4b, which listen 2-10x longer. The up speed (flat ~4 ms, the
  Terrarium's choice) makes more wrong sound than right on strummed chords.
- Physics: telling two notes 41 Hz apart takes about 20 ms of listening.
  At the up speed, low power chords intermodulate (like v2 and the
  Terrarium). The other speeds buy that back with a little more delay on
  low notes (~17 ms to half level on the low E, ~5 ms on A4).
- OWN and RESYNTH leave out partials that collide, so chords can sound a
  little thinner than SUM.
- The bands' sign tracking is a heuristic. A fast slide can still flip a
  band's sub phase briefly.

## Review notes
- [x] Generic tests pass. Own tests: sines down and up with purity, from
      82 Hz to 1.8 kHz, at every speed and in every Bands mode. Nothing
      above 2 kHz. A4 latency under 8 ms everywhere. Power chord keeps
      E1 + B1 at middle and down. Less intermodulation than v2. Sub low
      cut, up tone, toggle switch recovers, dry-only is clean.
- [x] Memory: no SDRAM; firmware RAM 37 KB SRAM + 17 KB D2. Flash 79.5%.
- [x] CPU estimate, desktop, relative to v2: 0.5-0.6x at the up speed,
      0.8-0.95x at middle, ~1.0-1.1x at down.
- [ ] CPU on the pedal (build with `LOG=1`): avg __ % / max __ % per setting
- [ ] Listen with the real DI recording.

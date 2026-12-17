# octave_mr

**What it does:** adds an octave down and an octave up to everything you
play, chords included. It analyses the guitar with two FFT window lengths
(long for the low notes, shorter above) and redraws each steady partial as
a clean sine at half and double its frequency. Pick attacks and noise
aren't octaved. This is **version 4b** of the poly-octave comparison.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Toggle 1 | Window | up = fast (39 ms latency), middle = balanced (55 ms), down = clean (67 ms). Flipping it fades the octaves out and back in |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by the note's frequency, same as v1-v4a) |

Knobs 1-3 and Toggle 2 match the other versions.

## How it works

```
in -> 48k -> 12k -> 55 Hz high-pass
   +-> short analysis at 12 kHz (20-40 ms window): partials above ~200 Hz
   +-> 3 kHz -> long analysis (32-60 ms window):  partials below ~300 Hz
   each analysis, every hop:
     window -> FFT -> peaks -> keep the tonal ones (phase test)
     -> stamp a sine at 2f and at f/2 for each -> inverse FFT -> overlap-add
   short output delayed to line up with the long one; crossfade 200-300 Hz
   -> levels -> back to 48 kHz -> + dry -> soft limit
```

Toggle 1 sets the window lengths:

| Toggle 1 | Long / short window | Separates notes this far apart | Latency |
| --- | --- | --- | --- |
| fast | 32 / 20 ms | ~63 Hz | 39 ms |
| balanced | 48 / 28 ms | ~42 Hz | 55 ms |
| clean | 60 / 40 ms | ~33 Hz (E2 + B2) | 67 ms |

The `effect.h` header comment explains each part. The key ideas:

1. **[M] Two resolutions.** Only the lowest notes need the long window, and
   that window runs at 3 kHz, so it's cheap. In the crossover zone the
   short analysis copies the long one's octave-down phase, so the two subs
   can't cancel.
2. **[T] Attack split.** A steady sine's phase advances predictably. Each
   peak is checked against the frame half a window earlier. Noise and pick
   attacks fail the test and stay in the dry signal only.
3. **[S] Stamped resynthesis.** Each tonal peak is redrawn whole: the
   window's own spectrum, placed at 2f or f/2 with the right amplitude and
   phase. Nothing from between the peaks is copied, so there's no leakage
   and no "phasey" smear. This is why phase-gradient reconstruction (PGHI)
   wasn't needed.

## Measured (desktop)
- Sine in: the level is within ±0.5 dB from 110 Hz to 1.32 kHz, through
  the crossover, in every mode. The 55 Hz input high-pass takes 1.5 dB off
  a low E (as in v3). Purity is 60+ dB.
- E2 + B2 in clean mode: the stray sum tone in the octave up is 0.0001
  (v3 clean: 0.010, v4a clean: 0.004).
- "Wrong" sound on the additive test chords (E5, G, D, Em), in dB below the
  octave (higher is cleaner):

  | Mode | Sub | Up |
  | --- | --- | --- |
  | v4b balanced | 11-34 | 12-25 |
  | v4b clean | 15-46 | 17-44 |
  | v3 clean, for comparison | 17-39 | 10-29 |

- Fast mode is not clean on low chords. A 32 ms window can't separate
  notes closer than ~63 Hz.
- A 50 ms noise burst comes out 15-16 dB down (v1 phase vocoder: +0.7 dB).
- On Shiv's recording, the octave up's stray sound is 13 dB down in clean
  mode. That's the same as v4a clean and v1 at 4096, and better than v3.

## Known limitations
- **Latency.** At 39 to 67 ms it's well above v3/v4a (10-35 ms). Blended
  with the dry guitar, anything over ~30 ms is heard as a slapback rather
  than part of the note. It suits slower playing and pads best.
- Two notes closer than the window can separate (G2 + B2, 25 Hz apart in an
  open G) still interfere; the phase test then drops them, so the octave
  gets thinner rather than rough.
- New notes come in at about half level for the first half-window, until
  the phase test confirms them.
- CPU arrives in bursts: one long-window frame every 2 ms and one
  short-window frame every 2.5-5 ms, each taking up to a few tenths of a
  millisecond.

## Review notes
- [x] Generic tests pass. Own tests: sines down and up through the
      crossover in every mode, power chord in clean mode, far less
      intermodulation than v3, latency under 75 ms, noise not octaved, sub
      low cut, mode switch recovers, dry-only is clean.
- [x] Memory: 106 KB internal SRAM (the whole firmware), no SDRAM. Flash
      83.8%.
- [x] CPU estimate: ~15% average (desktop speed scaled against v2's
      profile). Peaks inside a block will be higher.
- [ ] CPU on the pedal (`LOG=1`): avg __ % / max __ % per mode
- [ ] Listen on a real rig.

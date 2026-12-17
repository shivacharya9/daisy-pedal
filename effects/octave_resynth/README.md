# octave_resynth

**What it does:** adds an octave down under the lowest note you play and an
octave up to every note, chords included. Both are played by fresh
oscillators that follow the guitar, instead of bending the guitar's own
signal. This is **version 4a** of the poly-octave comparison, built on the
v3 filterbank (`octave_track`).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Knob 4 | Sub tone | 0 = pure sine, 1 = rounded square (adds odd harmonics, like an analog octave-down) |
| Toggle 1 | Tracking | up = fast (~20 ms on low E), middle = balanced (~27 ms), down = clean (~36 ms). Flipping it fades the octaves out and back in |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by the note's frequency; same as v1-v3) |

Knobs 1-3 and Toggle 2 match v1-v3, so the same settings compare all the
versions.

## How it works

```
in -> 48k -> 12k -> 55 Hz high-pass -> 49 bands (v3's filterbank)
   -> per band: frequency and level of the partial it owns
   -> octave up:   one oscillator per band at 2 x frequency, phase-locked
                   gently to the guitar
   -> octave down: one oscillator at half the LOWEST note's frequency
   -> levels -> back to 48 kHz -> + dry -> soft limit
```

Why it's cleaner: in v1-v3 anything else that leaks into a band gets bent
along with the note. A neighbouring partial becomes a stray sum tone, and
two partials beating become crackle. Here the bands are only *measured*.
The oscillators follow those measurements, smoothed, so a wobbling
measurement makes a slightly wobbling tone, not new frequencies. The
`effect.h` header comment explains each part:

- **[P] Ghost rejection.** A band between two notes can read as a note
  that isn't there. Only peaks across the bands may play.
- **[U] Octave up.** Its phase pull is strong right after a note starts and
  then relaxes, so a neighbour beating at tens of Hz barely moves it.
- **[S] Octave down: one note only,** like a bass-synth pedal, so it can't
  beat or crackle. The note picker needs a steady reading or a 2nd harmonic,
  a 3 ms confirmation, and 30 ms of absence before letting go.

## Measured (desktop)
- Sine in: the level is within ±0.5 dB from 110 Hz to 1.32 kHz in every
  mode, and 1.5 dB lower on a low E (the 55 Hz input high-pass, as in v3).
- E2 + B2: the out-of-place sum tone in the octave up is 0.030 in fast mode
  (v3 fast: 0.064, v2: 0.062) and 0.004 in clean mode (v3 clean: 0.010).
- On Shiv's recording, the octave up's stray sound (energy away from the
  expected partials) is 9 to 13 dB down, vs 4 to 11 dB for v2-v3.
- The sub is a single clean note, so its "stray" figure isn't comparable to
  the polyphonic versions.
- Latency to half level, notes with harmonics (sub / up):

  | Toggle 1 | Low E | A4 |
  | --- | --- | --- |
  | fast | 20 / 18 ms | 11 / 7 ms |
  | balanced | 25 / 27 ms | 12 / 11 ms |
  | clean | 36 / 34 ms | 17 / 13 ms |

## Known limitations
- The sub follows one note by design. On chords it plays under the lowest
  note, and when that note stops ringing it moves to the next one.
- Two low notes closer than about 30 Hz (G2 + B2 in an open G) can't be
  told apart by the fast bands. The sub may then sit between them until the
  chord rings out. Clean mode separates them (tested).
- A note's sub can take ~30 ms to let go after the note is muted. That's
  the hold that stops it flickering on beating chords.
- Pure test sines with no harmonics take longer to be trusted by the sub's
  note picker than real notes.

## Review notes
- [x] Generic tests pass. Own tests: sines down and up in every mode, the
      sub plays the lowest note of a power chord, the sub finds G2 under
      B2 in clean mode, less intermodulation than v3, latency per mode,
      sub tone adds odd harmonics, sub low cut, mode switch recovers,
      dry-only is clean.
- [x] Memory: internal SRAM only, no SDRAM. Flash 79.1%.
- [x] CPU estimate: fast mode about like v2 (~25%), clean ~37%. Scaled
      from desktop speed against v2's profile.
- [ ] CPU on the pedal (`LOG=1`): avg __ % / max __ % per mode
- [ ] Listen on a real rig.

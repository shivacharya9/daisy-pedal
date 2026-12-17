# octave_ssm

**What it does:** polyphonic octave down, up and two down. **Version 8b**:
the pitch-shift core of Signalsmith Stretch (Geraint Luff, MIT, an
open-source library often recommended on KVR and in the ADC talk "Four
Ways To Write A Pitch-Shifter"), adapted to our low-latency STFT.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Toggle 1 | Latency | up = 8 ms, middle = 16 ms, down = 32 ms |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by input frequency, both down voices) |
| Toggle 3 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half, down = flat |

## How it works

```
in -> 48k -> 8k -> low-delay STFT -> [Signalsmith Stretch-style shifting] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

1. Peaks are runs of bins above a smoothed copy of the spectrum; each
   peak's centre is a fractional bin (no rounding).
2. A smooth frequency map: every output bin reads a fractional input bin,
   exactly r x each peak at the peaks and an S-curve between them, so no
   bins collide or go empty.
3. Phase: one reference per peak from the time predictions around it, and
   every bin locked to its peak (the shifter is in core/fx/ssm_shift.h).
   Signalsmith's per-bin phase votes let a chord's notes cancel with our
   lopsided window, so they were replaced by locking.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `dev/octave/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms | -6.3 dB | -7.8 dB | 7 / 10 ms | 8 / 11 ms |
| 16 ms | -6.8 dB | -10.1 dB | 15 / 21 ms | 17 / 19 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- On its own it is not cleaner than v7; its value is as the shifter for
  v9a and v9b, where it keeps chord notes better separated (the stray
  sum tone of a low E + B chord is lower than v7's).

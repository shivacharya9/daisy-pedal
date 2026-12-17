# octave_quick

**What it does:** polyphonic octave down, up and two down. **Version 9a**:
the useful v8 ideas combined, tuned for speed (8 ms by default).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Tonal filter | 0 = off, 1 = full. Higher is cleaner (pick noise and fizz are not octaved) but attacks start softer and reach full level later |
| Toggle 1 | Latency | up = 8 ms, middle = 16 ms, down = 32 ms |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by input frequency, both down voices) |
| Toggle 3 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half, down = flat |

## How it works

```
in -> 48k -> 8k -> low-delay STFT -> [the v8 ideas combined for speed] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

- v7's low-latency STFT (1024 frame at 8 kHz, hop 32/64/128).
- v8b's Signalsmith-style shifter with phase locking.
- v8c's tonal filter at half strength by default (Knob 5) and its fade
  expander.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `dev/octave/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms, K5 half | -6.9 dB | -8.8 dB | 14 / 13 ms | 9 / 11 ms |
| 16 ms, K5 half | -7.3 dB | -10.8 dB | 16 / 24 ms | 17 / 21 ms |
| 8 ms, K5 full | -7.3 dB | -9.9 dB | 35 / 33 ms | 27 / 25 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- Cheapest of the v9s: about 0.8x the Terrarium port's CPU on a desktop
  (noise input, worst case).
- At 8 ms it is a modest step over v7 (-6.0 / -8.3 dB).

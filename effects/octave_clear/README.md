# octave_clear

**What it does:** polyphonic octave down, up and two down. **Version 9b**:
the useful v8 ideas combined, tuned for clarity.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Tonal filter | 0 = off, 1 = full. Higher is cleaner (pick noise and fizz are not octaved) but attacks start softer and reach full level later |
| Toggle 1 | Latency | up = 8 ms, middle = 16 ms, down = 32 ms (hop 16/32/64 x 4 frames) |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by input frequency, both down voices) |
| Toggle 3 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half, down = flat |

## How it works

```
in -> 48k -> 8k -> low-delay STFT -> [the v8 ideas combined for clarity] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

- A 2048-sample frame at 8 kHz (3.9 Hz bins, twice v7's resolution):
  close low notes separate better. Latency is still set by the hop.
- Four overlapping output frames (hop 16/32/64, lag 4 hops = 8/16/32 ms):
  frame-to-frame differences average out, which lowers the faint hiss
  under the octaves: with the longer frame, 15-20 dB below v9a's in the
  sub (1-3.5 kHz), close to the Terrarium port below 2 kHz.
- v8b's Signalsmith-style shifter with phase locking.
- v8c's tonal filter (Knob 5) and fade expander.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `effects/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms, K5 half | -7.0 dB | -9.8 dB | 8 / 10 ms | 11 / 12 ms |
| 16 ms, K5 half | -7.5 dB | -12.0 dB | 22 / 25 ms | 17 / 19 ms |
| 8 ms, K5 full | -7.3 dB | -12.3 dB | 45 / 45 ms | 43 / 42 ms |
| 16 ms, K5 full | -7.5 dB | -13.2 dB | 51 / 53 ms | 49 / 47 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- **CPU:** the heaviest version. On a desktop, at the 8 ms setting it
  costs about 3x the Terrarium port (noise input, worst case), at 16 ms
  about 1.6x. Check the pedal's CPU meter before relying on the 8 ms
  setting; 16 ms should be safe.
- At full tonal filter it matches the Terrarium port's cleanliness, but
  attacks are slow (~50 ms); half strength is the balanced setting.

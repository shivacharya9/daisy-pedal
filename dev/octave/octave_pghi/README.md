# octave_pghi

**What it does:** polyphonic octave down, up and two down. **Version 8a**
of the poly-octave comparison: v7's low-latency phase vocoder, but each
output bin's phase is *integrated* from its slopes (Prusa & Holighaus,
"Phase Vocoder Done Right", 2017; real-time form, Prusa & Soendergaard,
DAFx 2016) instead of copied with one rotation per peak.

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
in -> 48k -> 8k -> low-delay STFT -> [Phase Gradient Heap Integration] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

1. v7's peak regions give each output bin a magnitude (moved by a
   *fractional* number of bins), a time slope (r x the peak's frequency,
   averaged over the 3 loudest bins of the lobe) and a frequency slope
   (the input's, at the source bin).
2. A max-heap visits bins loudest first. Each bin's phase comes either
   from its own last-frame phase plus the time slope, or from an already
   set neighbour plus the frequency slope. Errors end up in quiet bins.
3. Bins that were silent last frame (new notes) start from the input's
   phase.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `dev/octave/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms | -6.9 dB | -7.2 dB | 14 / 10 ms | 10 / 11 ms |
| 16 ms | -7.2 dB | -10.0 dB | 22 / 20 ms | 17 / 19 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- The octave up is its weak spot: it doubles the measured frequency, so a
  neighbouring note's leakage, which nudges that measurement, is heard
  twice as much (a low E + B power chord's octave up is about half level).
- The most CPU-hungry of the v8s (heap work every frame).

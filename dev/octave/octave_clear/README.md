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
| Knob 6 | Sub high-pass | 0 = off, 1 = 250 Hz (noon = 125 Hz): only input above it makes an octave down (24 dB/octave-like slope, by input frequency, both down voices) |
| Toggle 1 | Latency | up = 8 ms, middle = 16 ms, down = 32 ms (hop 21/43/85 x 3 frames) |
| Toggle 2 | Sub low-pass | up = off, middle = 1 kHz, down = 600 Hz: only input below it makes an octave down (by input frequency) |
| Toggle 3 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half, plus "bass voicing" on the sub (below), down = flat |

## How it works

```
in -> 48k -> 8k -> low-delay STFT -> [the v8 ideas combined for clarity] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

- A 2048-sample frame at 8 kHz (3.9 Hz bins, twice v7's resolution):
  close low notes separate better. Latency is still set by the hop.
- Three overlapping output frames (hop 21/43/85, lag 3 hops = 8/16/32 ms):
  frame-to-frame differences average out, which lowers the faint hiss
  under the octaves: with the longer frame, 15-20 dB below v9a's in the
  sub (1-3.5 kHz), close to the Terrarium port below 2 kHz. (The first
  version used four frames; three scored the same on the recording, and
  two lost 0.3 dB on the up and some purity on low notes. Three does 25%
  fewer frames than four.)
- v8b's Signalsmith-style shifter with phase locking.
- v8c's tonal filter (Knob 5) and fade expander.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `dev/octave/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms, K5 half | -7.1 dB | -9.7 dB | 19 / 10 ms | 8 / 11 ms |
| 16 ms, K5 half | -7.5 dB | -12.0 dB | 28 / 18 ms | 18 / 20 ms |
| 8 ms, K5 full | -7.3 dB | -12.2 dB | 45 / 45 ms | 43 / 42 ms |
| 16 ms, K5 full | -7.5 dB | -13.1 dB | 51 / 53 ms | 49 / 47 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- **CPU:** the heaviest version. Counted in instructions (valgrind, noise
  input, the worst case), the 16 ms setting now costs about the same as
  the Terrarium port and the 8 ms setting about 2x (it was 1.3x and 2.5x
  before the three-frame change and the faster FFT, median and trig in
  the shared code). Where the work goes, at 16 ms: the two 2048-point
  FFTs about 45%, the tonal filter about 20%, the shifter about 30%. The
  octave up's own share is only ~3%: it reuses the analysis the octave
  downs need, so swapping in a separate, cheaper octave up would add
  work, not save it. Check the pedal's CPU meter before relying on the
  8 ms setting.
- At full tonal filter it matches the Terrarium port's cleanliness, but
  attacks are slow (~50 ms); half strength is the balanced setting.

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

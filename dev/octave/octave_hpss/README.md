# octave_hpss

**What it does:** polyphonic octave down, up and two down. **Version 8c**:
v7's phase vocoder, but only what is *tonal* gets octaved. The idea comes
from harmonic/percussive separation (Fitzgerald 2010; Driedger, Mueller &
Ewert 2014), plus a fade expander from DIY octave-divider forum threads.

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
in -> 48k -> 8k -> low-delay STFT -> [tonal filter (harmonic/percussive idea)] -> overlap-add -> 8k -> 48k
   -> octave EQ -> + dry
```

1. Each bin is compared with the median of its 16 neighbours (every
   other bin within +-8). A bin far above its neighbourhood is a note's
   peak and is kept; one that is not (pick noise, fret noise, palm-mute
   thump) is turned down. Knob 5 sets how far.
2. v7's peak shifting then runs on the filtered spectrum.
3. The fade expander follows the input's envelope: below -40 dBFS the
   octaves expand 2:1, the gain dropping faster than the envelope decays,
   so fading notes go quiet instead of crackling.

The shared plumbing (low-delay STFT, resampler, controls, EQ) is in
`core/fx/stft_octave.h`; see `dev/octave/octave_lpv/` (v7) for why the
window is lopsided.

## Measured (desktop, Shiv's guitar recording)

"Wrong" sound vs octave, lower is cleaner; half level = time for the
octave to reach half its final level after a note starts.

| Setting | Sub | Up | Half level, low E sub / up | A4 sub / up |
| --- | --- | --- | --- | --- |
| 8 ms, K5 half | -6.6 dB | -9.6 dB | 17 / 10 ms | 9 / 11 ms |
| 16 ms, K5 half | -6.9 dB | -11.1 dB | 29 / 20 ms | 17 / 20 ms |
| 8 ms, K5 full | -7.2 dB | -11.5 dB | 33 / 28 ms | 26 / 25 ms |
| 16 ms, K5 full | -7.3 dB | -11.8 dB | 38 / 35 ms | 31 / 27 ms |

Reference points (same metric, octave-alone renders, flat EQ): Terrarium
port -7.5 / -13.4 dB (but its up takes 28 ms on A4 and 62 ms on low E to
reach half level), v7 -6.0 / -8.3 dB at 8 ms and -6.6 / -10.2 dB at 16 ms.
Lower is cleaner.

## Known limits
- The price is attack speed: a new note is short inside the analysis
  frame, so at first it looks broadband and the filter holds it back. At
  full strength the octaves take ~25-35 ms to reach half level, and a
  steady tone loses a few dB. At half strength attacks start at half
  level straight away and swell up.
- Much of its score gain comes from quieter attacks; listen for whether
  that is what you want.

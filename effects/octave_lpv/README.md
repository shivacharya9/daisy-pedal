# octave_lpv

**What it does:** adds an octave down, an octave up and two octaves down
to everything you play, chords included. This is **version 7** of the
poly-octave comparison: the FFT phase vocoder of v1, rebuilt with what
the Terrarium port (v6a) taught us, aiming at a near-immediate feel.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Toggle 1 | Latency | up = 8 ms, middle = 16 ms, down = 32 ms (slightly cleaner). Frame is always 1024 at 8 kHz |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (by measured frequency, both down voices) |
| Toggle 3 | Octave EQ | up = the Terrarium's (high shelf -11 dB at 140 Hz, low shelf +5 dB at 160 Hz), middle = half, down = flat |

## How it works

```
in -> 48k -> 8k (the Terrarium's resampler, 1.8 kHz pass band)
   -> low-delay window -> FFT (1024) -> peaks below 1.8 kHz
   -> each peak's bins copied to f/2, 2f, f/4 with phase advanced at the
      new speed -> IFFT -> short synthesis window -> overlap-add
   -> 8k -> 48k -> octave EQ -> + dry
```

What it takes from the Terrarium:

1. **8 kHz, nothing above 1.8 kHz.** An FFT at 8 kHz costs a sixth of one
   at 48 kHz, so a whole frame runs at once (v1 spread it over a hop).
2. **Fine low resolution.** 1024 samples at 8 kHz = 7.8 Hz bins, close to
   the Terrarium's 9 Hz low band spacing. That keeps low power chords
   polyphonic. 512 scored far worse on the recording, 2048 no better.
3. **Causal weighting.** The Terrarium's filters weight recent input most.
   Here the analysis window rises slowly over the frame and drops to zero
   over the last H/4 samples, and only the newest 2H samples are output
   (a synthesis window that, multiplied by the analysis one, gives sin^2
   bumps that add to 1). The octaves lag by 2H, not by the frame length.
4. **Very high overlap** (the new part). Because the FFT is cheap, the hop
   H can be 32 to 128 samples (32x to 8x overlap instead of 4x). Latency
   is set by H, resolution by the frame, so they stop trading off.
5. Phase reference at the newest sample, the two-down voice and the dark
   octave EQ.

## Measured (desktop)
- On Shiv's guitar recording ("wrong" sound vs octave, lower is cleaner,
  octave-alone renders, flat EQ, same metric as before):

  | Version | Sub | Up |
  | --- | --- | --- |
  | v7, 8 ms | -6.0 dB | -8.3 dB |
  | v7, 16 ms | -6.6 dB | -10.2 dB |
  | v7, 32 ms | -6.5 dB | -10.7 dB |
  | v6a Terrarium | -7.5 dB | -13.4 dB |
  | v4b clean | -7.2 dB | -14.2 dB |
  | v3 clean | -6.8 dB | -10.7 dB |
  | v1 phase vocoder | worse on low notes, 27-107 ms | |

- Time to half level on a 3-harmonic tone (the Terrarium needs 17-19 ms
  for the sub and 62-67 ms for the up on low E):

  | Setting | Low E sub | Low E up | A4 sub | A4 up |
  | --- | --- | --- | --- | --- |
  | 8 ms | 8 ms | 10 ms | 9 ms | 11 ms |
  | 16 ms | 17 ms | 20 ms | 17 ms | 19 ms |
  | 32 ms | 32 ms | 35 ms | 34 ms | 34 ms |

- CPU: about a third of the Terrarium port on desktop at the 8 ms setting.
  Flash 84%.

## Known limits
- Each note's octave comes from the bins around one FFT peak, so two notes
  closer than ~3 bins (23 Hz) merge. That is low E and F together, rarely
  played.
- A loud tone just above 2 kHz leaves a faint wash (about -26 dB): the
  window's steep edge spreads it into lower bins.

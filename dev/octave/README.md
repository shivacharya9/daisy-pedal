# dev/octave: how the octave pedal was developed

The finished effect is [effects/octave](../../effects/octave/README.md).
This folder keeps the 16 earlier versions it grew out of, so you can
still build, render and A/B them. Every folder here is a complete effect
with its own `README.md`, `effect.h` and `test.cpp`. The desktop build
and the tests pick them up automatically, as they do for `effects/`:

```sh
make render EFFECT=octave_terrarium IN=my_di.wav ARGS='--k2 1 --k3 0.85'
make firmware EFFECT=octave_sub      # the firmware also looks in dev/*/
```

The development ran from 15 to 18 December 2026 as a conversation
between Shiv (listening, choosing) and Claude (research, code,
measurements). This page lists each version: what it tried, what Shiv
heard, what the numbers said, and what we learned.

## The goal and the rules

- **Polyphonic**: octaves of chords, not only single notes. A mono
  bass-note sub (v4a) was rejected for this reason.
- **Low end matters most**: the sub has to be clean and defined.
- **Fast**: Shiv set a hard limit of 75 ms and asked for about 10 ms or
  less, because more than ~30 ms feels like slapback.
- **Test input**: Shiv's own DI recording of strummed chords
  (`recordings/guitar-1.wav`, not committed, in the project files), plus
  synthetic chords for repeatable scores.
- **Fits the Seed3**: CPU and the 128 KB of flash were checked each time.

## How versions were scored

- **Artifact score** (dB, lower is cleaner): energy that is not at the
  ideal octave partials, relative to the energy that is. It was measured
  on synthetic plucked chords, and on the recording (with the dry
  signal's own peaks as the target). Written as sub / up, e.g. -7.5 / -13.4.
- **Speaks** (ms): time for a voice to reach half its level after a pick.
- **Crinkle proxy** (v15): how much the sub's spectrum jumps between
  4 ms frames while no note is being picked.
- **Shiv's ears**, which overruled the numbers more than once (see the
  lessons).

## The versions

| Version | Folder | Idea | Result |
| --- | --- | --- | --- |
| v1 | `octave_pv` | FFT phase vocoder, peak-locked, 4x overlap | Works on chords, but the lowest notes are poor and latency is long |
| v2 | `octave_fb` | Complex ERB filterbank (Thuillier/Välimäki), per-band phase scaling, envelope match | Fast (~5-25 ms), but artifacts were audible |
| v3 | `octave_track` | Filterbank in the guitar range, 3 bands per ERB, frequency ownership, wobble gate, pick-attack duck | One of Shiv's two favourites at the time. Scored -6.8 / -10.7 |
| v4a | `octave_resynth` | Oscillator resynthesis on v3's bands, mono bass-note sub | Rejected: the sub isn't polyphonic |
| v4b | `octave_mr` | Two STFT resolutions, sine resynthesis, attack split | Cleanest of the early versions (-7.2 / -14.2), but 39-67 ms |
| v5 | `octave_nb` | Terrarium-style bands from 60 Hz to 2 kHz with a latency floor | Near-instant, but Shiv heard it as rough and glitchy (-5.9 / -6.4) |
| v6a | `octave_terrarium` | **Faithful port of the Terrarium poly octave** (MIT) | Cleanest so far (-7.4 / -13.6), but the up takes 28-63 ms. Became the base. A "fast up" mode was added later |
| v6b | `octave_sr` | Super-resolution (linear prediction) inside each band, ~10 ms | Good on test tones, bad on real chords (pops and clicks) |
| v7 | `octave_lpv` | FFT vocoder at 8 kHz with a lopsided low-delay window | 8-10 ms even on low E, but noisier (-6.0 / -8.3) |
| v8a | `octave_pghi` | Phase-gradient heap integration (PVDR) | Weak octave up |
| v8b | `octave_ssm` | Signalsmith Stretch-style map with peak-locked phases | Its per-bin votes cancelled chord notes at low delay; locking fixed that |
| v8c | `octave_hpss` | Tonal mask (median filter) plus a fade expander | Cleaner, but mostly by softening attacks |
| v9a | `octave_quick` | v8b + mask, 8 ms | -6.9 / -8.8 |
| v9b | `octave_clear` | v8b + mask, 2048 frame, 3 output frames | Best FFT version: -7.5 / -12.0 at 16 ms. Shiv: close, but both octaves still noisy |
| v10 | `octave_hybrid` | v9b's sub + the Terrarium's up | Not much better, and more CPU |
| v11 | in `octave_terrarium`, `octave_clear` | Sub input band-pass (high-pass 0-250 Hz, low-pass off/1k/600) | Removed the boom and made low notes clearer (Shiv) |
| v12 | same | "Bass voicing" EQ after octaving (HP 45, -4@58, +2@110, +6@500) | Fixed the boominess, measured against bass guitar spectra |
| v13 | `octave_sub` | Finer bass bands, sign lock, band gate (A); + envelope (B); + compressor and tube (C) | 0-4 dB cleaner than the Terrarium on chords. **Shiv: C sounds best** |
| v14 | (became `effects/octave`) | Organ-matched sub EQ (pre + post), two octaves up and down | Low mids lighter. Two down as clean as the Terrarium's and faster |
| v15 | same | Per-band harmonics instead of the tube | Removed the "crinkle". **Shiv: much better** |
| v16 | `effects/octave` | Shiv's panel, Leslie / doubling chorus, aging; Seed3 headroom work | Shiv's layout |
| v17 | `effects/octave` | Fast octave up: per-band filter phase undone before doubling, 64 ms frequency average | Up twice as fast (low E 78 -> 31 ms) and slightly cleaner. **Shiv: good.** |
| v18 | `effects/octave` | "Transposed guitar" EQ on Toggle 3 up: per-voice EQ that puts the guitar's fixed (pickup/body) response back where a played note would have it | Replaces v13C's sub EQ on that position. The finished effect |

## What we learned

1. **Per-band beats per-frame.** FFT vocoders (v1, v7-v9) always trade
   bass resolution for latency. The Terrarium's bank of narrow complex
   filters handles each partial separately with no frame delay. It was
   cleaner from its first version, and every later improvement kept it.
2. **Run the chord test before trusting a score.** Unlocked per-bin
   phase prediction looked great on single notes and broke chords. v6b
   (super-resolution) passed test tones and failed the recording, because
   real bands hold more than two partials.
3. **Shiv's ears found things the scores missed.** v5 scored reasonably
   but sounded glitchy. The fundamentals-only sub in v10 sounded bad. The
   v15 crinkle barely changed the artifact score, so a new measure (frame
   to frame spectral jumps) had to be built to see it.
4. **Filter before and after octaving for different reasons.** Before
   octaving decides which partials make a sub at all (v11). After
   octaving shapes the sub's tone (v12, v14).
5. **Nonlinear stages must stay per note.** A tube on the summed sub made
   intermodulation between chord notes. Squaring and cubing each band's
   own arrow gives the same warmth with none of it (v15).
6. **Guards make a lock usable.** The first sign lock flipped hundreds of
   times per note. It needed the filters' phase difference, level and dip
   checks, and hysteresis (v13).
7. **Measure on the target, not the laptop.** On the Cortex-M7, the
   resampler's array shift became a byte-by-byte `memmove`, about 15% of
   all instructions. Desktop profiling never showed it.

## Shared code that came out of this

`core/fx/` keeps the reusable parts: `resample6.h` (the Terrarium's
48k/8k resampler), `sub_band.h` (sub input band weights and the v12
voicing), `upsample6_wide.h`, `fft.h`, `stft_octave.h` and `ssm_shift.h`
(the FFT versions), `terrarium_up.h`, and from v16 `leslie.h`,
`doubler.h`, `aging.h`, `mod_delay.h` and `biquad.h`.

## Renders

The audio clips for every version are in the project files under
`daisy-pedal/octave-v1/` to `octave-v16-leslie-chorus-aging/`, not in
the repo.

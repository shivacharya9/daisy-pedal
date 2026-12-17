# octave_hybrid

**What it does:** polyphonic octave down, up and two down. **Version 10**:
v9b's octave down (`octave_clear`) with the Terrarium's octave up
(`octave_terrarium`), plus two experiments for a clearer sub.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Tonal filter (octave downs) | 0 = off, 1 = full. Higher is cleaner (pick noise is not octaved) but the sub's attack is softer and later |
| Knob 6 | Sub high-pass | 0 = off, 1 = 200 Hz (noon = 100 Hz). Octave downs are only made from input partials above it (smooth slope, judged per partial) |
| Toggle 1 | Sub latency | up = 8 ms, middle = 16 ms, down = 32 ms (hop 21/43/85 x 3 frames) |
| Toggle 2 | Sub harmonics | up = all partials, middle = upper harmonics -6 dB, down = fundamentals only |
| Toggle 3 | Octave-up engine | up = Terrarium, middle = Terrarium fast, down = v9b's FFT up |

The octave EQ is fixed at half the Terrarium's (high shelf -5.5 dB at
140 Hz, low shelf +2.5 dB at 160 Hz), because Toggle 3 picks the up engine.

## How it works

```
in -> 48k -> 8k -+-> low-delay STFT (2048) -> tonal mask -> octave-down shift -> overlap-add --+
                 +-> 80 Terrarium bands -> y^2/|y| (octave up) -------------------------------+-> 48k -> EQ -> + dry
```

- **Octave down:** exactly v9b (see `dev/octave/octave_clear`), minus its
  octave up. Each FFT bin is 3.9 Hz wide, and the low-delay window keeps
  it fast on low notes.
- **Octave up:** the Terrarium's 80 narrow complex band-pass filters; each
  band's arrow y is squared and divided by its length, which turns it
  twice as fast: that band's partial an octave up (`core/fx/terrarium_up.h`).
  No frames, so nothing smears between frames: it measured the cleanest
  octave up of every version. Its price is time on low notes: the narrow
  low bands take ~60 ms to ring up on low E. "Fast" undoes each band's
  filter phase before squaring so neighbouring bands add in step sooner.
- **Sub high-pass (Knob 6):** the octave downs get a weight from the input
  frequency of the partial they come from. Above ~100 Hz the low E string's
  fundamental no longer makes a 41 Hz sub, which is the boomiest, slowest
  part of the sub.
- **Sub harmonics (Toggle 2):** an analog octave divider only divides the
  fundamental; a spectral shifter divides every partial, so a note's 3rd
  harmonic becomes 1.5x the fundamental, its 5th 2.5x and so on. Those are
  real harmonics of the sub, but they sit in the range where the dry guitar
  already is, which can blur it. The shifter marks peaks at 2x..8x a lower
  peak (`MarkHarmonics` in `core/fx/ssm_shift.h`) and turns their octave
  downs down 6 dB or off. "Fundamentals only" moves the sub's energy into
  the 20-100 Hz range (from ~30% to ~60% of it on the test recording).

## Measured (desktop, Shiv's guitar recording, flat EQ, K5 half, 16 ms)

"Wrong" sound vs octave, lower is cleaner.

| Setting | Sub | Up | Up half level, low E / A4 |
| --- | --- | --- | --- |
| T3 Terrarium | -7.5 dB | -13.4 dB | 62 / 28 ms |
| T3 Terrarium fast | -7.5 dB | -12.2 dB | 24 / 12 ms |
| T3 v9b FFT | -7.5 dB | -12.0 dB | 22 / 20 ms |
| Sub high-pass 100 Hz | -7.5 dB | | |
| Sub high-pass 150 Hz | -7.4 dB | | |
| Sub harmonics -6 dB | -7.2 dB | | |
| Sub fundamentals only | -6.9 dB | | |

The sub score barely moves with either sub experiment: it counts every
partial's octave down as "right", so it can't say which sounds clearer.
Listen instead (renders in `octave-v10/`).

**CPU** (instructions counted with valgrind, noise input, worst case,
16 ms): Terrarium up 1.0x the Terrarium port, fast up 1.27x, FFT up 1.0x.
The Terrarium's octave-up half is cheap (~50M of its ~526M instructions;
its octave downs are the costly part), and dropping v9b's own up pays for
most of it.

## Known limits
- The original Terrarium up is slow on low notes (above); use fast mode
  if low-string attacks matter more than the last 1 dB of clarity.
- The sub and the up come from different engines with different delays
  (sub ~16 ms at the middle setting, up a few ms plus ring-up).

# octave_sub

**What it does:** the Terrarium poly octave (our port,
[octave_terrarium](../octave_terrarium/README.md)) with a reworked octave
down. This is **version 13** of the poly-octave comparison. Toggle 3 picks
one of three sub versions, each building on the one before, so one
firmware compares all three on the pedal:

| Toggle 3 | Version | What the sub gets |
| --- | --- | --- |
| up | **13A "top 3"** | finer bass bands, sign-locked halving, per-band gate |
| middle | **13B "top 4"** | 13A + the sub's level follows the note's envelope |
| down | **13C "all 5"** | 13B + light compression and tube-style warmth |

The octave up, two octaves down, the sub's input band-pass (v11) and the
bass voicing EQ (v12) are the same as in octave_terrarium.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon (the Terrarium's original up) |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Sub band gate | 0 = off, noon = default (bands more than 14 dB below their neighbourhood, or below ~-48 dBFS, are turned down), 1 = strong (8 dB / ~-36 dBFS) |
| Knob 6 | Sub high-pass | 0 = off, 1 = 250 Hz (noon = 125 Hz), by band centre |
| Toggle 1 | Octave EQ | up = the Terrarium's, middle = half of that + bass voicing on the sub, down = flat |
| Toggle 2 | Sub low-pass | up = off, middle = 1 kHz, down = 600 Hz, by band centre |
| Toggle 3 | Sub version | up = A, middle = B, down = C (table above). B and C fade in over 15 ms, so flipping mid-note doesn't click |

## How it works

```
in -> 48k -> 8k -+-> 80 Terrarium bands (60 Hz - 1.7 kHz) -> octave up, and the sub above 300 Hz
                 +-> 32 fine bass bands (60 - 300 Hz)     -> the sub below 300 Hz
   sub, per band: sqrt(y) with the Terrarium's sign unwrap -> [2] sign lock -> [3] gate
   sum -> [4] envelope gain (B) -> [5] compressor + tube (C) -> levels -> EQ -> 48k -> + dry
```

1. **Finer bass bands.** Below 200 Hz the sub's bands are 1.5x as dense
   and 1.5x as narrow as the Terrarium's (easing back to its layout at
   300 Hz). Two partials that share a band get smeared into a rough
   jumble when the band's angle is halved; narrower bands keep close low
   partials apart. Cost: the sub of low notes takes a little longer to
   ring up (B wins that back).
2. **Sign-locked halving.** Halving an angle has two answers (+-). Each
   Terrarium band picks its own, so the 3-4 bands that carry one partial
   can disagree and partly cancel, especially right after a note starts.
   Each band now checks its sub against its stronger neighbour's (allowing
   for the two filters' own phase at that frequency) and flips its sign,
   with a 10 ms crossfade, if they point opposite ways. Only loud, steady
   bands are checked, never in the dip of a beat.
3. **Per-band gate.** A band with no clear partial in it only holds noise,
   and the half-angle of noise is more noise. Bands well below their
   neighbourhood or below an absolute floor are turned down steeply
   (1:3 expander, 2 ms open, 15 ms close).
4. **Envelope follow (B).** The narrow bands smear the note's envelope:
   the sub swells in and hangs on. B compares the sub's envelope (from the
   band magnitudes, which have no waveform ripple) with its own 20 ms
   average and applies (ratio)^2: boost while the note rises (up to
   +8 dB), cut while it falls, 1 when steady. Following the *dry*
   envelope directly was tried first and made the sub rougher: any fast
   envelope of the dry ripples with the waveform and with the beats
   between chord notes, and that ripple ends up as gain wobble on the sub.
5. **Compressor + tube (C).** 3:1 above a typical strummed sub level,
   5 ms attack, 120 ms release, +3 dB makeup; then a biased tanh, which
   adds mostly 2nd and 3rd harmonics so the sub's pitch is easier to hear
   on small speakers. A 10 Hz high-pass removes the bias's DC.

## Measured (desktop, 2026-12-17)

Synthetic plucked chords (harmonic partials, decaying), sub only, flat EQ,
no sub high-pass. "Artifacts" = energy away from the ideal sub partials,
relative to the wanted energy, 0.3-1.5 s after the pluck (lower is better).
"Speaks" = 10 ms RMS reaches half its peak.

| | E5 artifacts | G chord | Am chord | Speaks (E5 / G / Am / A3) | Noise-only input |
| --- | --- | --- | --- | --- | --- |
| Terrarium port | -31.0 dB | -22.7 | -24.9 | 23 / 45 / 29 / 25 ms | -80 dB |
| 13A | -34.8 | -23.0 | -27.1 | 40 / 37 / 25 / 43 ms | silent |
| 13B | -34.9 | -22.8 | -27.1 | 23 / 22 / 25 / 23 ms | silent |
| 13C | -31.2 | -21.0 | -24.7 | 22 / 16 / 13 / 17 ms | silent |

C's "artifacts" are mostly the tube's intended harmonics. A detuned
unison (two strings 1.5 Hz apart) is about 3.5 dB rougher with the sign
lock than without (-17.4 vs -20.9 dB): inside one band the pair beats and
no sign is right. Tails after a muted note: B and C end 8-25 ms sooner
than A.

CPU (valgrind instruction count on the recording, effect only): about
1.3x the Terrarium port with Knob 4 at zero (two octaves down skipped),
1.5x with it on. Firmware: 84.4% of the 128 KB flash (main.cpp now
constructs the effect in zeroed RAM, which also took octave_terrarium
from 90.7% to 84.1%). Pedal CPU not measured yet:
`make flash-log EFFECT=octave_sub`.

## Known limitations

- The sign lock can't help where two partials share a band (detuned
  unisons); it makes those a little rougher.
- The gate mutes the sub entirely below about -48 dBFS per band at noon:
  very soft playing gets no sub. Turn Knob 5 down for that.
- C's tube runs at 8 kHz without oversampling; it is gentle and the sub is
  dark, so aliasing stays far down, but harder drive would alias.

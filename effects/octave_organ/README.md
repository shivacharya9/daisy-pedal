# octave_organ

**What it does:** polyphonic octaves with four octave voices (one and two
octaves down, one and two up), followed by a Leslie or doubling chorus
and an "aging" stage. This is **versions 14-16** of the poly-octave
comparison:

- v14: v13C's sub ([octave_sub](../octave_sub/README.md), Toggle 3
  down, which Shiv picked as the best sub) with an organ-matched sub EQ,
  plus two octaves up and down;
- v15: per-band harmonics instead of the tube, which removes the crinkle
  (see "Less crinkle" below);
- v16: Shiv's panel layout, with a Leslie and a doubling chorus on
  Toggle 1 and aging on Toggle 2 (see "Effects stage" below).

## Controls (v16)

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Octave down level | 0 to 200%, unity at noon |
| Knob 2 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 3 | Octave up level | 0 to 200%, unity at noon (the Terrarium's up) |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Toggle 1 effect intensity | Leslie: 0 = still speaker, 1 = deepest; chorus: 0 = off, 1 = copies as loud as the original |
| Knob 6 | Two octaves up level | 0 to 200%, unity at noon |
| Toggle 1 | Effect | up = Leslie, middle = none, down = doubling chorus |
| Toggle 2 | Aging | up = vintage EQ (band-pass), middle = normal, down = mild hiss |
| Toggle 3 | Sub EQ (both down voices) | up = v13C as heard (v12 voicing + half shelves), middle = organ match, post only, down = organ match, pre + post |
| Footswitch 1 | Leslie speed | press to switch fast (tremolo) / slow (chorale); starts fast |

Fixed since v16, because their controls went to the new effects: sub
input high-pass at 125 Hz (old Knob 6 at noon), half Terrarium shelves
on the up voices (old Toggle 1 middle), and two-up input to 600 Hz (old
Toggle 3 middle). The band gate is fixed at v13's default.

## Effects stage (v16)

Signal order: octaves + dry -> Toggle 1 effect -> aging -> soft limiter.
The Toggle 1 effect sees the whole mix, as if the pedal fed a Leslie
cabinet or a chorus pedal; aging comes last, like a recording of the rig.
Every switch fades over ~30 ms, so flipping a toggle doesn't click.

- **Leslie** (`core/fx/leslie.h`): an 800 Hz crossover into a horn rotor
  and a drum rotor. Each rotor has tremolo (loudest when pointing at the
  mic) and Doppler vibrato (a delay that swings with the rotor's distance,
  up to 0.9 ms for the horn). Two mics on opposite sides give stereo.
  Fast = 6.7 Hz horn / 5.8 Hz drum, slow = 0.83 / 0.7 Hz; the light horn
  changes speed in under a second, the heavy drum takes a few seconds.
- **Doubling chorus** (`core/fx/doubler.h`): two copies at 16 and 23 ms,
  each drifting by 1-2 ms with two slow unrelated sines (more like a
  second player than a regular wobble); left = original + copy 1, right =
  original + copy 2. Loudness is held constant as Knob 5 brings them in.
- **Vintage EQ** (`core/fx/aging.h`): 120 Hz high-pass (12 dB/octave),
  +3 dB at 1.2 kHz, 3.5 kHz low-pass (24 dB/octave), level-matched to
  the normal setting.
- **Hiss**: shaped white noise (1-9 kHz), independent per side, at about
  -60 dBFS RMS: heard in quiet moments, buried while playing.

Shared helpers: `core/fx/mod_delay.h` (modulated delay with cubic
interpolation, and `Rotor`, a trig-free sine oscillator) and
`core/fx/biquad.h` (moved out of this effect).

## Less crinkle (v15)

**The complaint.** Shiv heard a "crinkling" texture in the sub, even with
v13C's five stages.

**Finding the cause.** We turned v13C's stages off one by one on Shiv's
recording and measured a crinkle proxy: how much the sub's spectrum
(250-1800 Hz, 4 ms frames) jumps up from frame to frame while no new note
is being picked (the 95th percentile). Lower is smoother.

| Sub | Crinkle (p95) |
| --- | --- |
| v14, all stages | 0.80 |
| v14 without the tube | 0.77 |
| v14 with only the tube on | 0.80 |
| v14 with only the gate on | 0.75 |
| v14 with every stage off | 0.64 |
| Terrarium port | 0.70 |
| **v15** | **0.65** |

The tube was the main cause. A tube is one nonlinearity on the sum of all
the sub notes, so on a chord it also makes sum and difference tones
between the notes (intermodulation). Those land between the notes and beat
and burst where the notes' peaks line up: the crinkle. The band gate adds
a little on its own, but with the other stages on, it barely shows.

**The fix.** Each band holds one sub partial as a complex arrow. Squaring
the arrow gives that partial's own 2nd harmonic and cubing it gives the
3rd. Different bands are never multiplied together, so nothing can
intermodulate. The harmonics are scaled by 1 / (level + knee), so they
grow with level and then level off like a tube's. With
h2 = 0.12, h3 = 0.03 and knee = 0.05 they match the old tube's measured
harmonics within 1-4 dB from quiet to loud notes (2nd harmonic -31/-28/
-26/-25 dB vs the tube's -35/-29/-27/-25 dB at input 0.05/0.1/0.2/0.4).

**Result.** On two notes (G3 + D4), the difference tone at 245 Hz drops
from -27 to -32 dB (tube) to -58 to -60 dB (v15). The chord artifact score
improves by 1.5-2.6 dB on E5, G and Am, and the recording's crinkle proxy
falls from 0.80 to 0.65, about where it is with every stage off. CPU is
slightly lower than v14, because gated bands are skipped and the knee's
divide runs at 2 kHz.

## The sub EQ: comparing with organ bass

**Method.** We rendered 12 strummed chords and single notes, made with
the brightness measured on the test recording (partials falling about
1/k^1.15). Then we compared the sub's long-term 1/3-octave spectrum with
the same notes played an octave down on two organ bass voices, averaged
by power:

- a Hammond bass registration "888000000": 16', 5 1/3' and 8' drawbars
  fully out, so the 1st, 2nd and 3rd harmonics at equal level;
- a 16' pipe principal: harmonics falling 0, -4, -9, -12, -15 ... dB.

These are models of the two organ voices, not recordings. The fit uses
60-900 Hz. Above 900 Hz the sub can't have content, because the input
bands stop at 1.7 kHz and an octave down of that is 850 Hz.

**Finding.** Without any EQ, v13C's sub already sits within ±1.6 dB of the
organ notes from 63 to 800 Hz. The low-mid weight came from v12's bass
voicing plus the Terrarium's half shelves (Toggle 1 middle in v13). They
made it 2-3 dB heavy at 80-130 Hz and 2-3 dB thin at 250-320 Hz. The
error against the organ (RMS over the 1/3-octave bands) is 1.7 dB with
v13C as heard, 0.8 dB with the organ post EQ, and 1.2 dB with the organ
pre + post EQ.

**Pre vs post.**
- **Post (Toggle 2 middle)** is an EQ on the sub, like on a bass amp.
  The organ match is nearly flat: a 40 Hz rumble high-pass, -1 dB at
  100 Hz and +1 dB at 280 Hz.
- **Pre + post (Toggle 2 down)** adds a filter before octaving. The pre
  part is a low-pass at 1.1 kHz on which input bands make a sub. The
  guitar's partials above 1.1 kHz make subs at 550-850 Hz, which an organ
  note doesn't have. In v14 they also met the other partials in the tube
  and intermodulated there (v15 has no tube). In the v13 tests, cutting them before octaving made the sub 1-2.5 dB cleaner
  (less energy away from the true sub partials). The post part then
  rebuilds definition from the harmonics of the sub notes themselves:
  +6.5 dB at 750 Hz, -2.5 dB at 100 and 300 Hz, and +1.8 dB overall to
  match v13C's level.

## Two octaves

**Two down** halves the sub's angle again. That leaves a four-way
ambiguity (x1, xi, x-1, x-i), so each band's sub2 arrow is turned by the
quarter turn that best agrees with its stronger neighbour's. The check
allows for a quarter of the two filters' phase difference. The lock mostly
makes neighbouring bands add instead of cancel (single notes come out
about 3 dB louder), and it makes the sound neither cleaner nor rougher.
Per-band harmonics, envelope follow and compressor are the same as on the
sub, with its own compressor.

**Two up** quadruples each band's angle: y^4 / |y|^3. It only takes input
up to 875 Hz, because the output must stay under the 8 kHz rate's 4 kHz
limit. It leaves through its own interpolator
(`core/fx/upsample6_wide.h`), which is flat to 3.2 kHz, because the
Terrarium's interpolator stops at 1.8 kHz. We also tried the Terrarium
port's "fast up" phase correction here. It was 6-14 dB rougher, because
quadrupling also quadruples the noise in each band's frequency estimate,
and it was no faster. Without it, the bands' fixed phase offsets on a
steady note only change its level, not its purity.

## Measured (desktop, 2026-12-17)

Energy away from the ideal partials, on synthetic plucked chords,
relative to the wanted energy, 0.3-1.5 s after the pluck (lower is
cleaner). "Speaks" = 10 ms RMS reaches half its peak.

| Voice | E5 | G | Am | Speaks (E5 / G / Am) |
| --- | --- | --- | --- | --- |
| Octave up (Terrarium) | -19.6 dB | -18.1 | -17.8 | 61 / 52 / 44 ms |
| Two up, to 875 Hz | -23.1 | -14.3 | -20.2 | 34 / 28 / 31 ms |
| Two up, to 400 Hz | -23.5 | -15.1 | -22.6 | 35 / 29 / 33 ms |
| Octave down (organ post EQ) | -29.8 | -19.8 | -23.9 | 18 / 16 / 13 ms |
| Two down (Terrarium port) | -31.1 | -22.4 | -23.6 | 46 / 24 / 45 ms |
| Two down (this) | -28.7 | -21.8 | -22.4 | 19 / 15 / 18 ms |

So two up is about as clean as the Terrarium's octave up, except on dense
chords. Two down is about as clean as the Terrarium's and speaks 9-27 ms
sooner. Some of the remaining "artifact" energy in the down voices is the
harmonics, which are there on purpose. (This table is from v14.)

On the recording, two up to 875 Hz puts 99.9% of its energy below
3.6 kHz. The rest is more than 58 dB down.

CPU (valgrind instructions, effect only, vs the Terrarium port): 1.4x
with Knobs 4 and 5 at zero (their voices are skipped), 1.8x with all
four voices. Firmware: 86.0% of 128 KB flash. Pedal CPU not measured yet:
`make flash-log EFFECT=octave_organ`.

## Known limitations

- Two up stops at 875 Hz input, so high notes on the B and E strings get
  no two-up.
- The organ comparison uses modelled organ voices and synthetic chords.
  It tells you which direction to move the EQ, but your ears decide.

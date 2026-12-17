# octave_organ

**What it does:** polyphonic octaves with four octave voices: one and two
octaves down, and one and two octaves up. This is **version 14** of the
poly-octave comparison. It is built on v13C
([octave_sub](../octave_sub/README.md) with Toggle 3 down), which Shiv
picked as the best sub. On top of that it has:

- a sub EQ matched to organ bass notes, as a pre-octave and a post-octave
  filter (Toggle 2);
- two octaves down with v13C's treatment, plus a quarter-turn version of
  the sign lock;
- two octaves up (Knob 5, Toggle 3).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon (the Terrarium's up) |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Two octaves up level | 0 to 200%, unity at noon |
| Knob 6 | Sub high-pass | 0 = off, 1 = 250 Hz (noon = 125 Hz), by band centre, both down voices |
| Toggle 1 | Up EQ (both up voices) | up = Terrarium (-11 dB highs, +5 dB lows), middle = half, down = flat |
| Toggle 2 | Sub EQ (both down voices) | up = v13C as heard (v12 voicing + half shelves), middle = organ match, post only, down = organ match, pre + post |
| Toggle 3 | Two-up input range | up = input to 875 Hz (brightest), middle = to 600 Hz, down = to 400 Hz (darkest) |

The band gate is fixed at v13's default (Knob 5 noon there). In v13 the
Terrarium shelves (Toggle 1) applied to the subs too. Here they apply to
the up voices only, because the subs have their own EQ.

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
  note doesn't have. Worse, they meet the other partials in the tube and
  intermodulate there, and no EQ after the tube can undo that. In the
  v13 tests, cutting them before octaving made the sub 1-2.5 dB cleaner
  (less energy away from the true sub partials). The post part then
  rebuilds definition from the tube's clean harmonics of the notes:
  +6.5 dB at 750 Hz, -2.5 dB at 100 and 300 Hz, and +1.8 dB overall to
  match v13C's level.

## Two octaves

**Two down** halves the sub's angle again. That leaves a four-way
ambiguity (x1, xi, x-1, x-i), so each band's sub2 arrow is turned by the
quarter turn that best agrees with its stronger neighbour's. The check
allows for a quarter of the two filters' phase difference. The lock mostly
makes neighbouring bands add instead of cancel (single notes come out
about 3 dB louder), and it makes the sound neither cleaner nor rougher.
Envelope follow, compressor and tube are the same as on the sub, with
their own compressor and tube.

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
tube's harmonics, which are there on purpose.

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

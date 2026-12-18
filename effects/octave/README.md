# octave

**The finished polyphonic octave pedal.** It plays your guitar together
with up to four octave voices (one and two octaves down, one and two
octaves up), works on chords as well as single notes, and adds a Leslie
or doubling chorus and an "aging" stage on top. This is version 17 of a
long comparison: the `dev/octave/` folder holds the experiments
that led here (see [dev/octave/README.md](../../dev/octave/README.md)).

Build it for the pedal (it is the default effect):

```sh
make firmware                       # = make firmware EFFECT=octave
make flash                          # pedal in DFU mode: hold both footswitches 2 s
make flash-log                      # same, and prints the real CPU load over USB
make render IN=my_di.wav ARGS='--k1 1 --k3 0.85 --t1 up'   # hear it on a laptop
```

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Octave down level | 0 to 200%, unity at noon |
| Knob 2 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Knob 5 | Toggle 1 effect intensity | Leslie: 0 = still speaker, 1 = deepest. Chorus: 0 = off, 1 = copies as loud as the original |
| Knob 6 | Two octaves up level | 0 to 200%, unity at noon |
| Toggle 1 | Effect | up = Leslie, middle = none, down = doubling chorus |
| Toggle 2 | Aging | up = vintage EQ (band-pass), middle = normal, down = mild hiss |
| Toggle 3 | Octave EQ | up = **transposed guitar**: each of the 4 octave voices gets its own EQ so it sounds like a guitar played 1-2 octaves higher/lower (v18, see below), middle = organ match on the subs (nearly flat), down = organ match on the subs, pre + post (lighter low mids, more definition) |
| Footswitch 1 | Leslie speed | press: fast (tremolo) / slow (chorale). Starts fast |
| Footswitch 2 | The pedal's, not the effect's | hold 0.5 s = bypass; tap = next effect (reserved for the multi-effect build) |

Every knob is smoothed, every toggle change fades over ~30 ms, and a
voice whose knob is at zero (and has faded out) is not computed at all,
which saves CPU. Fixed settings that used to have controls: sub input
high-pass 125 Hz, half of the Terrarium's octave-up EQ, two-up input up
to 600 Hz.

## Signal flow

```
in -+---------------------------------------------- x Knob 2 (dry) -------+
    |                                                                     |
    +-> 48 kHz -> 8 kHz --> 80 Terrarium bands (60 Hz - 1.7 kHz) --+       |
                       +-> 32 fine bass bands (60 - 300 Hz) ------+       |
                                                                  |       |
      octave up    Re(y^2/|y|) per band -> up EQ ---- x Knob 3 --+        |
      two up       Re(y^4/|y|^3), bands <= 600 Hz -> wide 48k x K6 +      |
      octave down  sign * sqrt(y) per band -> sign lock -> gate          |
                   -> + own 2nd/3rd harmonics -> sum -> envelope         |
                   -> compressor -> sub EQ (Toggle 3) -- x Knob 1 --+     |
      two down     sqrt again, quarter-turn lock, same chain x K4 --+     |
                                                                    |     |
                                          8 kHz -> 48 kHz <---------+     |
                                                    |                     |
                                                    +-------> (+) <-------+
                                                               |
                         Toggle 1: Leslie / - / doubling chorus (Knob 5, FS1)
                         Toggle 2: vintage EQ / - / hiss
                         soft limiter -> out L / out R
```

## How it works

### 1. Split the guitar into narrow bands (the Terrarium filterbank)

The octave voices come from the poly-octave design by Steven Schulteis
(the "Terrarium" poly octave, MIT licence; our faithful port is
`dev/octave/octave_terrarium`). The guitar is resampled to 8 kHz (only
0-1.8 kHz matters for making octaves) and fed to 80 complex band-pass
filters, about a semitone apart at the bottom and wider at the top. Each
band's output y is a complex number: an arrow whose length is that band's
level and whose angle turns at that band's frequency.

The trick that makes it polyphonic: if the bands are narrow enough that
each holds **one partial** of one note, you can change that partial's
pitch just by changing how fast its arrow turns, and every note of a
chord is handled at the same time, by its own bands. No pitch detection,
no FFT frames, so it is fast and has no "frame" latency.

We added a second, finer bank of 32 bands below 300 Hz (1.5x as dense),
because in the bass two notes' partials are only a few Hz apart and the
Terrarium's bands there are wide enough to hold both, which is what made
the sub muddy.

### 2. Make the octaves

- **Octave up**: double each band's angle: y^2 / |y| (squaring doubles
  the angle; dividing by |y| keeps the level). The real part is the sound.
  Each band first undoes its filter's phase at the note's frequency, so
  neighbouring bands add in step from the start (v17's fast up: about
  twice as fast as the Terrarium's; see Latency).
- **Two up**: double it again: y^4 / |y|^3. Only bands up to 600 Hz are
  used, because the result must stay below 4 kHz (half of 8 kHz); it
  goes back to 48 kHz through a wider interpolator
  (`core/fx/upsample6_wide.h`) than the octave up's.
- **Octave down**: halve each band's angle: sqrt(y). Halving has two
  answers (pointing opposite ways), and picking the wrong one flips the
  sub's polarity mid-note, which is a click. The Terrarium keeps it
  continuous by flipping a sign every time y crosses the negative real
  axis.
- **Two down**: halve again, with a four-way choice (x1, xi, x-1, x-i).

### 3. Clean up the sub

The octave down is the hardest voice and got the most work (versions 13
to 15):

1. **Sign lock.** Each band's sign is independent, so a note spread over
   neighbouring bands can come out with its bands half cancelling. Each
   band's sub is checked against its stronger neighbour's (after
   allowing for the two filters' phase difference) and flipped to agree,
   with a 10 ms crossfade. Guards (only on a clear partial, never in a
   dip, only past 120 degrees of disagreement) stop it flipping back and
   forth. Two down uses a quarter-turn version.
2. **Band gate.** A band more than 14 dB below the strongest band near it,
   or nearly silent, holds only leakage and noise, so it is turned down
   (a 1:3 expander).
3. **Per-band harmonics** (v15). A sine sub sounds dull, so v13 added a
   tube saturator, but a tube distorts the *sum* of all the sub notes:
   on a chord it also makes sum and difference tones between the notes,
   heard as a "crinkle". Now each band adds its own 2nd and 3rd harmonic
   (z^2 and z^3 of its own arrow), so there is warmth without any
   intermodulation (about 30 dB less, measured below).
4. **Envelope follow.** The narrow filters smear attacks (the sub swells
   in and hangs on). The sub's gain follows (E / E_20ms_ago)^2 of its own
   envelope, which sharpens the attack and the release back towards the
   guitar's.
5. **Compressor** (3:1, 5 ms attack, 120 ms release): evens out the
   sub's level, like a bass player's compressor.
6. **Sub EQ** (Toggle 3): voiced by comparing the sub with organ bass
   notes (middle and down), or "transposed guitar" (up; details below).

### 4. Effects stage

Signal order: octaves + dry, then the Toggle 1 effect (it sees the whole
mix, as if the pedal fed a Leslie cabinet or a chorus pedal), then aging
(last, like a recording of the whole rig), then a soft limiter.

- **Leslie** (`core/fx/leslie.h`): an 800 Hz crossover into a horn rotor
  and a drum rotor. Each rotor has tremolo (loudest when pointing at the
  mic) and Doppler vibrato (a delay that swings with the rotor's distance,
  up to 0.9 ms for the horn). Two mics on opposite sides give stereo.
  Fast = 6.7 Hz horn / 5.8 Hz drum, slow = 0.83 / 0.7 Hz; the light horn
  changes speed in under a second, the heavy drum takes a few seconds.
- **Doubling chorus** (`core/fx/doubler.h`): two copies at 16 and 23 ms,
  each drifting by 1-2 ms with two slow unrelated sines (more like a
  second player than a regular wobble). Left = original + copy 1, right =
  original + copy 2. Loudness is held constant as Knob 5 brings them in.
- **Vintage EQ** (`core/fx/aging.h`): 120 Hz high-pass (12 dB/octave),
  +3 dB at 1.2 kHz, 3.5 kHz low-pass (24 dB/octave), level-matched to the
  normal setting.
- **Hiss**: shaped white noise (1-9 kHz), independent per side, at about
  -60 dBFS RMS: heard in quiet moments, buried while playing.

Shared helpers: `core/fx/mod_delay.h` (modulated delay with cubic
interpolation, and `Rotor`, a trig-free sine oscillator),
`core/fx/biquad.h`, `core/fx/resample6.h` (the Terrarium's resampler),
`core/fx/sub_band.h`.

## Why this design (and not the others)

We built and listened to 15 other versions first
([dev/octave/README.md](../../dev/octave/README.md)). In short:

- **FFT phase vocoders** (v1, v7, v8, v9) need a long analysis frame for
  clean bass, which means latency, and short frames smear low notes. The
  best (v9b) reached ~16-25 ms but stayed noisier than the Terrarium.
- **Filterbanks with pitch tracking or resynthesis** (v2-v5) were fast
  but rough or glitchy on real chords.
- **The Terrarium port** (v6a) was the cleanest from the start, and its
  per-band processing is cheap and immediate. Everything since then
  improved its sub (v11-v15), and added voices and effects (v14, v16).

## Latency

Time from a note's start until each voice reaches half its level (10 ms
RMS window; plucked tone with harmonics; the dry signal has none):

| Voice | Low E (82 Hz) | A (110 Hz) | A (220 Hz) | A (440 Hz) |
| --- | --- | --- | --- | --- |
| Octave down | 28 ms | 22 ms | 15 ms | 14 ms |
| Octave up | 31 ms | 30 ms | 25 ms | 21 ms |
| Two down | 45 ms | 40 ms | 21 ms | 13 ms |
| Two up | 40 ms | 38 ms | 33 ms | 26 ms |

The sound starts earlier than these numbers: this is when it is half
up. Narrow bass bands take longer to ring up (that is the physics of a
narrow filter), and the fixed 125 Hz sub high-pass makes low E's sub
start softer.

**Fast octave up (v17).** The Terrarium's octave up took 41-78 ms. A
partial reaches several neighbouring bands, each shifting it by its own
filter phase; doubling doubles those shifts, so the bands' octaves only
add in step once the filters have fully rung up. Each band now measures
its frequency (the averaged one-sample turn of its arrow) and rotates its
output back by its filter's phase there before doubling (the idea of
`dev/octave/octave_terrarium`'s "fast up" mode). The Terrarium port
averaged over 2 ms, which here made chords 3-7 dB rougher; a 64 ms
average is just as fast (only the turn's direction is used) and measured
cleanest: recording -13.4 -> -14.0 dB, chords E5 / G / Am -19.9 / -18.1 /
-18.1 -> -28.1 / -17.5 / -20.6 dB.

## CPU and memory on the Seed3

Estimated from instruction counts of the ARM build (Cortex-M7, same
flags as the firmware) under an emulator, per 1 ms block (48 samples,
480,000 cycles available):

| Setting | Instructions per block | Estimated load |
| --- | --- | --- |
| Octave down + up | 221k | 50-65% |
| + Leslie | 234k | 50-65% |
| Everything on (4 voices, Leslie, vintage EQ) | 287k | 62-83% |

The range covers how well the core pairs instructions and how much
memory waits; the estimate is good to roughly ±20%. What keeps it down:
the effect's 34 KB of state lives in the zero-wait DTCM memory, square
roots and divides use a fast approximation (`FastRsqrt`, error under
5e-6), the resampler uses ring buffers, gated bands and unused voices
are skipped. Flash: 92% of 128 KB. `make flash-log` prints the real load
once a second.

## Measurements and design notes

### Less crinkle (v15)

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

### The sub EQ: comparing with organ bass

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
- **Post (Toggle 3 middle)** is an EQ on the sub, like on a bass amp.
  The organ match is nearly flat: a 40 Hz rumble high-pass, -1 dB at
  100 Hz and +1 dB at 280 Hz.
- **Pre + post (Toggle 3 down)** adds a filter before octaving. The pre
  part is a low-pass at 1.1 kHz on which input bands make a sub. The
  guitar's partials above 1.1 kHz make subs at 550-850 Hz, which an organ
  note doesn't have. In v14 they also met the other partials in the tube
  and intermodulated there (v15 has no tube). In the v13 tests, cutting them before octaving made the sub 1-2.5 dB cleaner
  (less energy away from the true sub partials). The post part then
  rebuilds definition from the harmonics of the sub notes themselves:
  +6.5 dB at 750 Hz, -2.5 dB at 100 and 300 Hz, and +1.8 dB overall to
  match v13C's level.

### Transposed-guitar EQ (Toggle 3 up, v18)

Goal: make each octave voice sound like a guitar **played** an octave (or
two) higher or lower, rather than the same guitar slid up or down.

A guitar note's harmonic levels come from two things:
- **s(k)**, the string and the pluck. They depend on the harmonic number
  k, so they move with the pitch, and octaving already keeps them right.
- **b(F)**, the pickup, body and amp. They depend on the absolute
  frequency F. A guitar played higher keeps them where they are, but
  octaving moves them by the octave, so an octave up sounds "small and
  honky" and an octave down sounds "boomy and dull".

We fitted dB(k, F) = s(k) + b(F) + note level to about 1000 notes (11,600
partials) found in Shiv's recording. A voice that multiplies frequencies
by R then needs G(F) = b(F) - b(F / R) to put b back. The fit can't tell
a tilt in b from a tilt in s, but a tilt only changes a voice's level, and
each voice is trimmed to keep v17's loudness anyway. The curves were
smoothed over half an octave, used at 60% strength (the fit is noisiest at
the ends of the range) and matched with 2-3 biquads per voice (0.3-0.6 dB
RMS error):

| Voice | EQ | Trim |
|---|---|---|
| One up | low shelf 144 Hz +10 dB, peak 833 Hz -3.8 dB | -4.7 dB |
| Two up | low shelf 376 Hz +10 dB, peaks 1.08 kHz -3.1 dB and 1.9 kHz -2.2 dB | -4.7 dB |
| One down | high-pass 30 Hz, low shelf 60 Hz -10 dB, peak 400 Hz +4.3 dB | -0.4 dB |
| Two down | high-pass 25 Hz, low shelf 83 Hz -8.4 dB, peak 350 Hz +7.9 dB | -1.1 dB |

In words: the up voices keep more of their body and lose honk at 0.5-2
kHz; the down voices lose boom below 100 Hz and gain body at 200-600 Hz,
more like a baritone guitar than a bass or an organ. In this mode the two
down voices get separate EQs (one extra EQ chain; the other modes share
one). It replaces v13C's sub EQ, which had been on Toggle 3 up.

### Two octaves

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

### Measured (desktop, 2026-12-17)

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


## Known limitations

- Two up only uses input up to 600 Hz, so high notes on the B and E
  strings get no two-up.
- Where two partials share one band (a detuned unison, very close bass
  notes) no per-band method can separate them; the sound gets rougher.
- The organ comparison uses modelled organ voices and synthetic chords.
  It tells you which direction to move the EQ, but your ears decide.

## Credits

The filterbank, the octave up and the sign unwrapping are from Steven
Schulteis's Terrarium Poly Octave
(github.com/schult/terrarium-poly-octave, MIT licence).

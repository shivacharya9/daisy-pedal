# glitch

A short sampler and micro-looper: Hologram Microcosm style modes, and a set
of tricks from other glitch pedals. It records onto a 5.12 s "tape" in internal RAM, so it works
on the 1 MB Daisy Seed3 (no SDRAM).

These are approximations. Hologram has not published its algorithms: the list
of modes comes from the manual, and the behaviour was fitted to recordings of
the real pedal (see "Fitted to recordings" below). The random choices are ours.

## Modes

| Toggle 1 | Toggle 2 | Toggle 3 up | Toggle 3 middle | Toggle 3 down |
|---|---|---|---|---|
| **Up or middle: Microcosm** | Up: micro loop | Mosaic: overlapping loops at several speeds | Seq: last beats reshuffled in 8 steps | Glide: loops that hold, then swoop to another pitch on the beat |
| | Middle: granules | Haze: grain cloud, a pad | Tunnel: each note becomes a drone | Strum: chains of repeated picks |
| | Down: glitch | Blocks: playing triggers rearranged blocks | Interrupt: bursts replace the dry signal | Arp: recent notes as an arpeggio |
| **Down: other** | Up: stutter | Pick stutter: each note repeats itself | CD skip | Ratchet: beat repeat, finer and finer |
| | Middle: stretch | Smear: time-stretch | Slip: resampling at another speed | Reverse |
| | Down: slice | Shuffle: random slices | Scatter: grains with their own pitch | Three heads: three speeds at once |

## Controls

| Control | What it does |
|---|---|
| Knob 1 | Mix, dry to wet (noon = wet full, dry slightly lower) |
| Knob 2 | Repeats: how long events live, or how often (Interrupt, Ratchet) |
| Knob 3 | Time: one beat, 60 ms to 1.2 s. Once you have tapped a tempo it divides that instead, in six steps: x1/4, x1/2, x1, x2, x4, x8 speed (x1 is just left of noon) |
| Knob 4 | Activity: density or variation |
| Knob 5 | Variation A, B, C, D from left to right; within each, the envelope goes from plucked to swelling |
| Knob 6 | Noon = neutral, left = darker, right = reverb |
| Footswitch 1 | Tap = tempo, hold = freeze |
| LED 1 | Flashes the beat, solid while frozen |

### Knob 5 per mode

| Mode | A | B | C (noon) | D |
|---|---|---|---|---|
| Mosaic | + octave up | + octave down | all octave up | -1 to +2 octaves |
| Seq | filtered steps | half-speed steps | wide, overlapping, dark | crushed layer |
| Glide | half to normal | double to half | normal to double | both ways |
| Haze | stretched | random | + octave up | + octave down |
| Tunnel | loop length drifts | sub-octave, filter sweep | resonant sweep | length follows picking |
| Strum | last note | phasing copies | cascade of notes | cascade + octave up |
| Blocks | dark, forwards | mostly backwards, octaves | bright | bright, octaves, haze between hits |
| Interrupt | rearranged | octave jumps and falls | filter sweep + echo | crushed |
| Arp | plain | octave jumps | random filter | crushed |
| Stutters | same pitch | steps up | steps down | random |
| Smear | crawl speed: backwards, frozen at about 1/3, up to 0.9x | | | |
| Slip | eight speeds: -2 -1 -1/2 1/2 3/4 3/2 2 4 | | | |
| Reverse | -1x | -2x | -1/2x | -3/2x |
| Shuffle, Scatter | as played | octaves | fifths and octaves | anything |
| Three heads | 1, 1/2, 2 | 1, 3/2, 1/2 | 1, 2, 4 | 1, -1, -1/2 |

## Fitted to recordings

The source is the set of clips in
[Amazona.de's Microcosm review](https://www.amazona.de/test-hologram-electronics-microcosm-effekt-looperpedal/).
Its drum loop (100 BPM, so one beat is 0.6 s) repeats exactly every 32 beats.
Averaging the untouched parts gives the dry loop, and subtracting that from
the rest leaves the effect on its own. Our effect was then run on the same
dry loop and compared. "Wet level" is relative to the dry loop; "treble" is
the share above 4 kHz compared with the dry loop.

| Mode | Found in the recording | Wet level: pedal / before / now | Treble: pedal / before / now |
|---|---|---|---|
| Blocks A | pieces of 1/2, 1/4, 1/8 beat, all forwards, dark | +8 / +1 / +5 dB | -19 / -3 / -24 dB |
| Blocks B | mostly backwards | +8 / 0 / +5 dB | -16 / -3 / -17 dB |
| Seq B | eight short steps going round, kicks backwards | +5 / +1 / +4 dB | -12 / -2 / -10 dB |
| Seq C | widest of the four, overlapping | +6 / +2 / +3.5 dB | -19 / -19 / -28 dB |
| Strum A | steady grid through new hits, some echoes backwards, wide | +3.5 / 0 / +3 dB | -3 / -4 / -2 dB |

Also: Tunnel loops 20 to 60 ms of each hit and keeps the bass. Ours lost 7 to
23 dB of bass before and loses 0 to 9 dB now; on drums it is still 6 to 12 dB
quieter than the pedal. It starts its loop 35 ms after the pick on purpose:
earlier matches the drum loop better, but repeats the pick noise of a guitar,
which sounds like crackle. And Glide holds a pitch for about two thirds of
a beat, then slides. Mosaic has its own section below. Interrupt, Haze and Arp were only
adjusted by eye from spectrograms of guitar clips, because those have no dry
version to subtract. The recordings don't say how the pedal's knobs were set,
so differences of a few dB mean little.

### Mosaic

Measured on the guitar clip. The dry guitar in it is mono, so left minus right
leaves only the effect, and the rhythm of its onsets shows how long the loops
are (1 = repeats perfectly at that spacing):

| Spacing in beats | 1/4 | 3/8 | 1/2 | 3/4 | 1 | 1 1/2 | 2 |
|---|---|---|---|---|---|---|---|
| Real pedal | .26 | .25 | .33 | .23 | **.46** | .30 | .33 |
| Ours before | .38 | .31 | .31 | .22 | .29 | .26 | .18 |
| Ours now | .21 | .27 | .44 | .22 | **.50** | .27 | .30 |

What changed:
- Loops are exactly one beat (some half a beat) and stay on the grid. They used
  to be one crossfade too short, about 8% at that tempo, and drifted.
- Octave-up loops hold two beats of playing, so they also come round once a beat.
- Up to eight samplers instead of six, entering on different quarters of the beat.
- Every loop lives for the same number of beats (Repeats: 1 to 16) and fades.

Not known: how the pedal picks lengths and pans, and how its knobs were set in
that clip. At slow tempos ours repeats less than the pedal, because the tape is
5 s long. The longest beat is 2 s, so x1/4 only differs from x1/2 above about
117 BPM.

## Cost

- RAM: 240 KB tape + 36 KB state. Define `FX_GLITCH_RAM` to place the tape
  in another section (it fits the 256 KB of D2 RAM in a bootloader build).
- Flash: 90% of 128 KB as a single-effect build.
- CPU: on average 38,000 to 85,000 instructions per 1 ms block on an
  emulated Cortex-M7 with the knobs at their busiest, 112,000 in the worst
  block (Mosaic), out of 480,000 cycles. Not yet measured on the pedal.

## Known limitations

- Nothing older than 5.12 s exists, so very long drones aren't possible, and Mosaic layers refresh before they are recorded over.
- The wet path is limited to about 10.5 kHz.
- Scatter and Slip with much Repeats feed shifted copies back, so each lap
  climbs or falls again. A 3.5 kHz low-pass in that loop keeps it from
  folding over into static.

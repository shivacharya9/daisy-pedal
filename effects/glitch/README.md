# glitch

A short sampler and looper with three personalities on Toggle 1: Hologram
Microcosm style, Chase Bliss Blooper style, and a set of tricks from other
glitch pedals. It records onto a 5.12 s "tape" in internal RAM, so it works
on the 1 MB Daisy Seed3 (no SDRAM).

These are approximations written from the manuals and reviews. Neither
company has published its algorithms, and timings and probabilities are ours.

## Modes

| Toggle 1 | Toggle 2 | Toggle 3 up | Toggle 3 middle | Toggle 3 down |
|---|---|---|---|---|
| **Up: Microcosm** | Up: micro loop | Mosaic: overlapping loops at several speeds | Seq: last beats reshuffled in 8 steps | Glide: loops that slide in pitch |
| | Middle: granules | Haze: grain cloud, a pad | Tunnel: each note becomes a drone | Strum: chains of repeated picks |
| | Down: glitch | Blocks: playing triggers rearranged blocks | Interrupt: bursts replace the dry signal | Arp: recent notes as an arpeggio |
| **Down: other** | Up: stutter | Pick stutter: each note repeats itself | CD skip | Ratchet: beat repeat, finer and finer |
| | Middle: stretch | Smear: time-stretch | Slip: resampling at another speed | Reverse |
| | Down: slice | Shuffle: random slices | Scatter: grains with their own pitch | Three heads: three speeds at once |

**Middle: Blooper** runs two modifiers at once:

| | Up | Middle | Down |
|---|---|---|---|
| Toggle 2 (set by Knob 4) | Stepped speed: 1.5, 2, 3, 4x right; 0.75, 0.5, 0.25x, then reverse left | Smooth speed: to 2x right; stop, then reverse left | Scrambler: pattern right, random left |
| Toggle 3 (set by Knob 5) | Stutter: what comes next right, what just played left; further = shorter | Dropper: pattern right, random left | Trimmer: keep the start right, the end left, down to 1/32 |

## Controls

| Control | Microcosm and other | Blooper |
|---|---|---|
| Knob 1 | Mix, dry to wet (noon = both full) | Loop volume (noon = as recorded, full = 2x) |
| Knob 2 | Repeats: how long events live, or how often (Interrupt, Ratchet) | Repeats: how long layers last while overdubbing (full = forever) |
| Knob 3 | Time: one beat, 60 ms to 1.2 s | Stability: 0 = clean, up = wow, flutter, hiss, dull |
| Knob 4 | Activity: density or variation | Modifier 1, noon = off |
| Knob 5 | Variation A, B, C, D from left to right; within each, the envelope goes from plucked to swelling | Modifier 2, noon = off |
| Knob 6 | Noon = neutral, left = darker, right = reverb | same |
| Footswitch 1 | Tap = tempo, hold = freeze | Press = record, play, overdub, play...; hold 0.7 s = erase |
| LED 1 | Flashes the beat, solid while frozen | Solid = recording, flash = top of loop, fast blink = overdub |

### Knob 5 per mode

| Mode | A | B | C (noon) | D |
|---|---|---|---|---|
| Mosaic | + octave up | + octave down | all octave up | -1 to +2 octaves |
| Seq | filtered steps | half-speed steps | overlapping sweeps | crushed layer |
| Glide | half to normal | double to half | normal to double | both ways |
| Haze | stretched | random | + octave up | + octave down |
| Tunnel | loop length drifts | sub-octave, filter sweep | band-pass sweep | length follows picking |
| Strum | last note | phasing copies | cascade of notes | cascade + octave up |
| Blocks | rearranged | pitch-shifted | soft, filtered | pitched and crushed |
| Interrupt | rearranged | pitch-shifted | filter sweep + echo | crushed |
| Arp | plain | varied speeds | random filter | crushed |
| Stutters | same pitch | steps up | steps down | random |
| Smear | crawl speed: backwards, frozen at about 1/3, up to 0.9x | | | |
| Slip | eight speeds: -2 -1 -1/2 1/2 3/4 3/2 2 4 | | | |
| Reverse | -1x | -2x | -1/2x | -3/2x |
| Shuffle, Scatter | as played | octaves | fifths and octaves | anything |
| Three heads | 1, 1/2, 2 | 1, 3/2, 1/2 | 1, 2, 4 | 1, -1, -1/2 |

## Additive overdubbing

An overdub records the loop *as you hear it*, modifiers included. Set half
speed, overdub one pass, switch the modifier off: the loop is now an octave
lower for good.

## Cost

- RAM: 240 KB tape + 35 KB state. Define `FX_GLITCH_RAM` to place the tape
  in another section (it fits the 256 KB of D2 RAM in a bootloader build).
- Flash: 94% of 128 KB as a single-effect build.
- CPU: 35,000 to 62,000 instructions per 1 ms block on an emulated
  Cortex-M7, out of 480,000 cycles. Roughly 8 to 20%. Not yet measured on
  the pedal.

## Known limitations

- Nothing older than 5.12 s exists, so long loops and very long drones
  aren't possible, and Mosaic layers refresh before they are recorded over.
- The wet path is limited to about 10.5 kHz.
- Moving Toggle 1 to or from the Blooper position erases the loop.
- Overdubbing at high speeds stacks octaves with every pass, and soon gets
  shrill.

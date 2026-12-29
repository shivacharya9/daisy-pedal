# shimmer

**What it does:** a long hall whose tail blossoms into higher octaves, the
Brian Eno / Daniel Lanois sound. The octaves come from our own octave
pedal's filter bank, or from vintage-style grains. Mono in, stereo out.

Not part of the all-effects (multi-effect) build. Flash it alone with
`make flash EFFECT=shimmer`.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Mix | dry only to reverb only, both at full level at noon |
| Knob 2 | Decay (time to fall 60 dB, without shimmer) | 0.8 to 40 s, 5.7 s at noon, log |
| Knob 3 | Shimmer amount | none to more octaves than notes |
| Knob 4 | Tone: how long the highs ring | 6 kHz rings 0.12 to 0.9 times as long as the mids |
| Knob 5 | Low end | left: thinner and shorter lows; right: lows ring up to 1.5 times longer |
| Knob 6 | Modulation | none to lush |
| Toggle 1 | Voices | up = octave, middle = octave + the fifth above it, down = octave + two octaves |
| Toggle 2 | Mode | up = input: octaves arrive with the note; middle = both; down = regenerate: the tail is shifted again and again and climbs |
| Toggle 3 | Shifter | up = clean (octave pedal), middle = both, down = vintage grains |
| Footswitch 1 | Hold: the tail rings on until you let go; new notes stay dry | |

Settings to start from (0 = fully left, 1 = fully right):

| | K1 | K2 | K3 | K4 | K5 | K6 | T1 | T2 | T3 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Octave organ | 0.5 | 0.70 | 0.6 | 0.5 | 0.5 | 0.5 | up | up | up |
| Slow climb | 0.5 | 0.80 | 0.85 | 0.5 | 0.5 | 0.5 | up | down | up |
| Cathedral | 0.5 | 0.80 | 0.65 | 0.5 | 0.5 | 0.5 | middle | middle | up |
| 1980s | 0.5 | 0.80 | 0.85 | 0.5 | 0.5 | 0.5 | up | down | down |

## How it works

The reverb is the plate's tank (`core/fx/reverb_tank.h`) tuned as a hall:
1.8 s of delay lines, a 90 ms diffuser, more movement. The shifter listens
to the guitar, to the reverb's own output, or to both, and feeds the reverb.

**Clean shifter** (`core/fx/octave_voices.h`). The octave pedal splits the
guitar into 80 narrow bands, each holding about one partial as a rotating
arrow, and doubles each arrow's speed. The same trick gives 3x (octave +
fifth) and 4x (two octaves). It never cuts the sound into pieces, so chords
stay clear. It hears 60 Hz to 1.7 kHz.

**Vintage shifter** (`core/fx/grain_shift.h`). Two overlapping 62 ms grains
read back faster, starting at random points. Every splice blurs the pitch a
little, and each lap blurs it again: hazier, closer to the 1980s racks.

**Why it doesn't howl:** each lap moves the sound up at least an octave, so
no frequency ever feeds itself.

After the Strymon BigSky's shimmer: its three modes (input, regenerate,
both) and its two voices. The BigSky can also shift by any interval from an
octave down to two octaves up. This one has octave, octave + fifth and two
octaves.

## Review notes

- [x] Tests: each toggle position gives its interval, regenerate climbs,
      nothing runs away with every knob at maximum, the clean shifter leaves
      less haze than the grains, hold, memory.
- [ ] CPU on the pedal (`make flash-log`): not measured yet. Emulated:
      174,000 instructions per 1 ms block with everything on, against
      273,000 for the octave. A block has 480,000 clock cycles.
- RAM: 240 KB of delay memory (`FX_REVERB_RAM`, shared with `plate`) + 9 KB.
  No external SDRAM needed.
- Known limitations: the clean voices stop at ~3.5 kHz, so the vintage
  shifter is airier. No plain fifth or downward voices yet.

# plate

**What it does:** a plate reverb after the EMT 140, the 2 x 1 m sheet of
steel in most studios from 1957 on. Dense from the first millisecond, with
no sense of a room around it. Mono in, wide stereo out.

Not part of the all-effects (multi-effect) build. Flash it alone with
`make flash EFFECT=plate`.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Mix | dry only to reverb only, both at full level at noon |
| Knob 2 | Decay (time to fall 60 dB) | 0.4 to 30 s, 3.5 s at noon, log |
| Knob 3 | Pre-delay | 0 to 250 ms, finer near zero |
| Knob 4 | Tone: how long the highs ring | 6 kHz rings 0.05 to 0.8 times as long as the mids |
| Knob 5 | Low end | left: thinner and shorter lows; right: lows ring up to 1.5 times longer |
| Knob 6 | Modulation | none (like a real plate) to chorused |
| Toggle 1 | Plate | up = studio 2 x 1 m, middle = bright stainless steel, down = small |
| Toggle 2 | Chirp (dispersion) | up = as a real plate, middle = none, down = exaggerated |
| Footswitch 1 | Hold: the tail rings on until you let go; new notes stay dry | |

Changing a toggle fades the tail out and starts a fresh plate.

## How it works

1. **Pre-delay and low cut**, at 24 kHz (half rate: the tail has nothing
   above ~10 kHz, and it doubles what fits in RAM).
2. **Chirp.** Bending waves in steel travel faster the higher they are, so a
   click arrives as a quick downward "pew". Chains of 22 allpass filters
   copy that travel time over 0.35 m (left) and 0.7 m (right).
3. **Diffuser.** Three rounds of 8 short delays and an 8x8 Hadamard mix: 512
   echoes in ~60 ms.
4. **Tank.** A 16-line feedback delay network whose lines add up to 1.3 s,
   giving 1.3 resonances per Hz, the same as the steel plate. Each line
   loses exactly as much per trip as the decay time asks for.

`effect.h` and `core/fx/reverb_tank.h` explain the reasons for each step.

## Checked against

**A simulated plate.** `tools/reverb_analyze/plate_reference.py` computes
the 12965 resonances of a 2 x 1 m x 0.5 mm steel plate up to 10 kHz.
Loudness of the build-up, relative to 200-300 ms, both at 4 s decay:

| | 0-5 ms | 5-10 | 10-20 | 20-30 | 30-40 | 40-60 | 60-80 | 80-100 | 100-130 | 130-160 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Simulated plate | +8 | +8 | +8 | +7 | +7 | +6 | +5 | +5 | +3 | +3 |
| This effect | +6 | +9 | +10 | +8 | +7 | +7 | +6 | +6 | +4 | +4 |

Echo density (1 = as dense as noise) is 0.99 after 10 ms; the simulated
plate has 0.89. The simulation's decay curve was set to match the pedal's,
so decay is not evidence here, and its edges are idealised.

**A Strymon BigSky.** From bonedo.de's recording of its plate at a long
setting, decay time per octave:

| Hz | 250 | 500 | 1k | 2k | 4k | 8k |
| --- | --- | --- | --- | --- | --- | --- |
| BigSky, share of its longest | 1.0 | 0.93 | 0.80 | 0.57 | 0.30 | 0.14 |
| This effect, Tone at noon | 1.0 | 0.91 | 0.80 | 0.56 | 0.31 | 0.17 |

Tone at noon was set from this. How the BigSky works inside isn't published;
this copies its decay, not its algorithm.

## Review notes

- [x] Tests: decay time follows Knob 2, highs die sooner, instant start and
      chirp, stereo width, loudness steady across decay, hold, pre-delay,
      memory.
- [ ] CPU on the pedal (`make flash-log`): not measured yet. Emulated:
      122,000-137,000 instructions per 1 ms block, against 273,000 for the
      octave. A block has 480,000 clock cycles.
- RAM: 240 KB of delay memory (`FX_REVERB_RAM`, shared with `shimmer`) + 3
  KB. No external SDRAM needed.
- Known limitations: the reverb has nothing above ~10.5 kHz. The small
  plate rings audibly on single hits, as small plates do.

# tape_echo

**What it does:** a tape echo in the spirit of the Strymon El Capistan (no
code or presets from it). Rather than a clean delay line with a wobble LFO,
it models a tape machine: a moving tape loop with a record head and a
playback head, a motor with inertia, the rotating parts that make the speed
waver, the tape's frequency response, hiss, and saturation at the record
head.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Repeats volume | 0 to 100% (linear); the dry signal always stays at full level |
| Knob 2 | How many repeats | one repeat (left) to self-oscillation (right). `knob^1.4` curve: noon gives about 4-5 audible repeats, ~93% is where the loop reaches unity and starts to sing |
| Knob 3 | Time | 50 ms to 1.5 s (log taper), 274 ms at noon. Changes the motor speed, so the pitch of the repeats glides as you turn it |
| Knob 4 | Wow & flutter | 0 = a perfectly serviced machine, full = a machine that needs a repair. `knob^1.5` taper |
| Knob 5 | Hiss level | off at 0, then -72 to -36 dBFS RMS |
| Knob 6 | Saturation | how hard the record head is driven (for the mode on Toggle 3) |
| Toggle 1 | Machine | up = studio reel deck, fresh tape; middle = worn tape echo unit; down = old cassette, stretched tape (see below) |
| Toggle 2 | Hiss type | up = reel tape hiss; middle = no hiss; down = cassette hiss with modulation noise, mains hum and motor rumble |
| Toggle 3 | Saturation type | up = tape (magnetic hysteresis model); middle = off (clean); down = lo-fi deck / vinyl (dramatic) |
| Footswitch 1 | Tap tempo; hold for infinite repeats | tap quarter notes (up to 2 s); turning Knob 3 hands control back to the knob. Hold more than 0.4 s and the repeats self-oscillate until you let go |

## How it works

### The tape transport (`effect.h`)
Two circular buffers in SDRAM hold the audio on the tape and the tape speed
at the moment each sample was recorded. Each sample, the record head lays
down `v(now)` worth of tape, so the playback head moves forward through
exactly that much tape:

    step = v(now) / v(when that bit was recorded)

Delay time = head spacing / speed, so Knob 3 sets the motor speed. That one
rule gives the real machine's behaviour:

- **Time changes glide.** The motor eases to its new speed (about 0.25 s,
  never faster than a factor of 2.7 per second), and the repeats already on
  the tape bend in pitch, down when slowing, up when speeding up.
- **Wow depends on delay time.** The pitch you hear moves with the
  *difference* between the speed at recording and at playback. Slow wow
  mostly cancels on short delays (both heads see the same drift) and is
  strongest on long ones. A real echo machine works the same way. A share of
  each wobble (35-45%) also acts at the playback head only, because tape
  tension varies between the heads. That way short delays still wobble.
- **No drift.** A running count of how much tape sits between the heads
  (always one head spacing) corrects any rounding, so the delay stays put
  over hours (tested over 30 s of the deepest wow).

Reading uses 4-point Hermite interpolation, so fast flutter doesn't turn
into grit.

### Wow & flutter: the machine's moving parts (`transport.h`, Toggle 1)
| Part | Sound | Studio deck | Worn echo | Old cassette |
| --- | --- | --- | --- | --- |
| Reels / tension: random wow (smooth noise, ~1 Hz corner, after Downing & Terjesen's RE-201 measurement) | slow drift | 0.35% | 0.6% | 1.6% |
| Motor hunting / tape stretch | very slow swell | none | 0.35% | 1.0% |
| Pinch roller: periodic, "lurchy" (2nd and 3rd harmonics) | 1-3 Hz lurch | 0.15%, near sine | 0.55%, lurchy | 0.7%, very lurchy |
| Capstan: periodic, rate jitters | 6-10 Hz flutter | 0.12% | 0.3% | 0.35% |
| Scrape flutter at the play head | grainy shimmer | light | medium | most |
| Tape-loop splice | bump once per lap (7 x delay time) | none | yes | none (no loop) |
| Dropouts (shed oxide) | brief level and treble dips | none | 0.6 per s | 2 per s, deeper |
| Tape bandwidth (gap loss) | darkness of repeats | 11 kHz | 7.5 kHz | 5.2 kHz |

Depths are percent of tape speed with Knob 4 fully up. Roller and capstan
rates rise with tape speed, as they do on a real machine. Flipping the
toggle glides between machines over ~0.15 s.

### Tape EQ on every pass
45 Hz high-pass, a +1 dB head bump (50-180 Hz, rising with tape speed) and
the gap-loss low-pass above. Repeats get thinner and darker as they
recirculate.

### Saturation at the record head (`saturation.h`, Toggle 3, Knob 6)
It sits inside the echo loop, so each repeat is driven again and gets
rounder than the one before. It also turns runaway feedback into a stable,
singing oscillation. The dry signal never goes through it.

- **Tape:** pre-emphasis (+6 dB treble shelf), then a Jiles-Atherton
  magnetic hysteresis model (`core/fx/hysteresis.h`), then the matching
  de-emphasis. The knob raises the drive (-3 to +18 dB) and lowers the
  model's reversibility, which is like under-biasing the deck: more
  compression, grit and loop lag.
- **Lo-fi deck / vinyl:** turn-down-only Automatic Level Control (the
  pumping of cheap cassette recorders), a 120 Hz to 4.8 kHz band limit, an
  asymmetric tube-like clipper (even harmonics), a +2 dB vinyl low-mid
  bloom, and crackle (dust clicks and scratch pops) that grows with the knob.

Gain staging: inside the loop, quiet signals pass at or just under unity,
so the saturation can never make repeats grow. Loudness makeup (up to
+3.5 dB for tape, more for lo-fi) applies only to the echo you hear.

### Hiss (`noise.h`, Toggle 2, Knob 5)
- **Reel:** white noise with a +4 dB treble shelf from 4 kHz, rolled off at
  14 kHz and high-passed at 150 Hz: a smooth "shhh".
- **Cassette:** a +9 dB hump at 6.5 kHz on a thinner base (400 Hz
  high-pass, 11 kHz low-pass): a brighter "ssss". It also has modulation
  noise (extra noise that follows the echo's level), 60 Hz mains hum with
  harmonics, and motor rumble.

Both are level-matched (RMS). Hiss and crackle are gated: they fade in while
you play or while echoes ring, and fade out about 2 s after everything is
quiet, so an idle pedal is silent.

## Not modelled (yet)
The El Capistan's head modes (fixed / multi-head / single sliding head),
sound-on-sound looping, its tape crinkle / low end contour / bias / spring
reverb secondaries, and stereo. All could be added. Multi-head would need a
toggle, and there are none spare.

## Review notes
- [x] Echo timing, one-repeat setting, decay and darkening, steady pitch with
      wow off, machine ordering, no drift, motor glide, tap tempo, hold,
      hiss per toggle and gating, and tape compression are tested
      (`test.cpp`), plus the generic safety tests.
- [x] SDRAM: 2 x 211,200 floats (1.65 MB, sized for 96 kHz). Flash 85%.
- [x] CPU estimate (qemu Cortex-M7 instruction count, divides and square
      roots weighted 14 cycles, 48-sample blocks): about 11% with saturation
      and hiss off, 18% with tape saturation, 18-21% with lo-fi saturation
      and cassette hiss.
- [ ] CPU on the pedal: avg __ % / max __ %
- Known limitation: the hysteresis runs at 48 kHz without oversampling.
  At full tape saturation, loud treble can alias slightly. The tape
  bandwidth low-pass on the next pass hides most of it.

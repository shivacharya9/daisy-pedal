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
| Knob 4 | Wow & flutter | how worn the machine is: 0 = perfectly serviced, noon = about the published flutter of a worn unit (0.2-0.35% pitch spread), full = about 3x that. `knob^1.5` taper |
| Knob 5 | Hiss level | off at 0, then -72 to -36 dBFS RMS (at full Repeats volume). On the repeats only |
| Knob 6 | Saturation | how hard the record head is driven (for the mode on Toggle 3) |
| Toggle 1 | Machine | up = worn tape echo unit (Echoplex / Space Echo style loop); middle = worn reel-to-reel / broadcast tape station; down = worn belt-driven cassette deck (see below) |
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

### Wow & flutter: a worn machine's moving parts (`transport.h`, Toggle 1)
Real flutter isn't a sine. A measured flutter spectrum shows the capstan's
line plus its harmonics, slow wow from the reels that drifts as they change
size, and a broadband random floor. Each part is modelled separately:

| Part | Heard as | Tape echo (up) | Reel-to-reel (mid) | Cassette (down) |
| --- | --- | --- | --- | --- |
| Random wow (mean-reverting noise, ~1 Hz corner, as Downing & Terjesen measured on an RE-201) | drifting pitch | 0.45% | 0.25% | 0.8% |
| Drift: motor hunting, tape stretch | slow sag | 0.25% | 0.15% | 0.6% |
| Reel, once per turn; rate wanders as the tape winds | slow vibrato | none (loop) | 0.4% at ~0.8 Hz | 0.45% at ~0.5 Hz |
| Pinch roller, off-centre: a lurch, not a sine | wow | 0.6% at 1.5 Hz | 0.15% at 3 Hz | 0.55% at 2.2 Hz, lurchiest |
| Capstan: line + 2nd (0.35) and 3rd (0.43) harmonics, from ChowTape's measurements | flutter | 0.35% at 4.2 Hz | 0.2% at 12 Hz | 0.3% at 7 Hz |
| Random flutter, 6-60 Hz | roughness | 0.10% | 0.07% | 0.15% |
| Scrape flutter, 100-400 Hz, play head only | grit | light | most | light |
| Tape-loop splice, once per lap (7 x delay time) | bump + level dip | yes | none | none |
| Belt slip: quick drop, slower catch-up | sudden sag | none | none | ~0.5 per s |
| Dropouts (shed oxide) | brief level and treble dips | 0.4 per s | 0.25 per s, light | 1.5 per s, deep |
| Tape bandwidth (gap loss) | darkness of repeats | 7 kHz | 9.5 kHz | 5.2 kHz |

Depths are percent of tape speed with Knob 4 fully up. Rates are at noon
Time and follow tape speed as on a real machine. The Echoplex rates (~1.5
Hz wow, ~4 Hz flutter) come from the "Echoplexus" write-up (Scientific
Guitarist). The scale comes from deck specs: a studio deck is ~0.05%,
hi-fi cassette up to 0.2%, cheap cassette 0.4%, and "above 0.2% it is
obvious". Measured pitch spread at full knob, 700 ms delay: reel 0.53%,
tape echo 0.71%, cassette 0.94%; noon is about a third of that. Flipping
the toggle glides between machines over ~0.15 s.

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
  de-emphasis. The knob raises the drive (-4.4 to +9.5 dB) with the model
  kept well biased, so it compresses and rounds loud notes and leaves
  quiet ones clean. Real tape is gentle (about 3% distortion at its rated
  level). The first version went to +18 dB and under-biased the model as
  the knob rose. Because every repeat is re-saturated, strummed chords
  piled up intermodulation that crinkled.
- **Lo-fi deck / vinyl:** turn-down-only Automatic Level Control (the
  pumping of cheap cassette recorders), a 120 Hz to 4.8 kHz band limit, an
  asymmetric tube-like clipper (even harmonics), a +2 dB vinyl low-mid
  bloom, and crackle (dust clicks and scratch pops) that grows with the knob.

Gain staging: inside the loop, quiet signals pass at or just under unity,
so the saturation can never make repeats grow. Loudness makeup (up to
+2.3 dB for tape, more for lo-fi) applies only to the echo you hear.

### Hiss (`noise.h`, Toggle 2, Knob 5)
- **Reel:** white noise with a +4 dB treble shelf from 4 kHz, rolled off at
  14 kHz and high-passed at 150 Hz: a smooth "shhh".
- **Cassette:** a +9 dB hump at 6.5 kHz on a thinner base (400 Hz
  high-pass, 11 kHz low-pass): a brighter "ssss". It also has modulation
  noise (extra noise that follows the echo's level), 60 Hz mains hum with
  harmonics, and motor rumble.

Both are level-matched (RMS). Hiss and crackle belong to the repeats, not
the dry signal. They are scaled by Repeats volume, play while repeats are
sounding (the hold bridges the gap between one repeat and the next), and
fade about 0.3 s after the last audible repeat. Your dry tone stays clean,
and an idle pedal is silent.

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
      roots weighted 14 cycles, 48-sample blocks): about 17% with saturation
      and hiss off, 18.5% with lo-fi saturation and cassette hiss, and 22%
      with tape saturation.
- [ ] CPU on the pedal: avg __ % / max __ %
- The hysteresis runs at 48 kHz without oversampling. A comparison
  against an 8x-oversampled run found aliasing more than 70 dB down,
  because the drive is gentle.

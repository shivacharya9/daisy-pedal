# octave_sr

**What it does:** adds an octave down, an octave up and two octaves down
to everything you play. This is **version 6b** of the poly-octave
comparison: an experiment in "super-resolution". It tries to keep notes
apart as well as the Terrarium's narrow bands (v6a) do, but with wide,
fast bands.

**Verdict:** it works on steady test tones, but on a real strummed
recording it is clearly worse than v6a. Kept as an experiment and a worked
example. For a faster Terrarium, use v6a with Toggle 3 on "fast up".

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 200% (linear), unity at noon, never delayed |
| Knob 2 | Octave down level | 0 to 200%, unity at noon |
| Knob 3 | Octave up level | 0 to 200%, unity at noon |
| Knob 4 | Two octaves down level | 0 to 200%, unity at noon |
| Toggle 1 | Speed | band width at least: up = 50 Hz (fastest), middle = 35 Hz, down = 25 Hz (holds fewer partials per band) |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz |
| Toggle 3 | Octave EQ | up = the Terrarium's (-11 dB highs, +5 dB lows), middle = half, down = flat |

## How it works

```
in -> 48k -> 8k (Terrarium filters) -> analytic signal (Hilbert pair)   [H]
   -> 66-80 complex Butterworth bands, 60 Hz to 1.7 kHz
   -> per band: fit y[n] = c1 y[n-16] + c2 y[n-32] by least squares     [LP]
                roots of z^2 - c1 z - c2 -> up to two partial frequencies
                two tuned resonators + a 2x2 solve -> each partial alone [SEP]
                play it only if this band's centre is the closest      [OWN]
   -> per partial: up = doubled angle, down = halved angle (sign kept
      in step with the louder neighbour), two down = halved again      [OCT]
   -> sum -> levels -> 48k -> octave EQ -> + dry
```

Things learnt on the way (all in the `effect.h` comments):
- Linear prediction with a 1-sample lag can't tell 82 Hz from 123 Hz at
  an 8 kHz rate: the two equations are nearly the same and float rounding
  wins. A 16-sample lag fixes it.
- A real sine is two arrows (+f and -f). The -f image was enough to bias
  the fit, so the bands get an analytic input.
- Bands sharing a partial must agree on the octave-down sign, or they
  cancel. Following the louder neighbour fixes it.

## Measured (desktop)
- Test tones: level flat within ~2 dB from 70 Hz to 1.2 kHz, purity
  37 to 60+ dB. E2 + B2: the stray sum tone in the up is 1/9 of the
  octaves (v6a original: 1/6).
- Latency to half level, 3-harmonic tone: A4 13 / 16-23 ms (sub / up),
  low E 21-25 / 19-21 ms.
- On Shiv's recording ("wrong" sound vs octave, lower is cleaner):

  | Speed | Sub | Up |
  | --- | --- | --- |
  | up | +4.8 dB | -1.0 dB |
  | middle | -4.2 dB | -3.4 dB |
  | down | -3.9 dB | -2.7 dB |
  | (v6a, for reference) | -7.5 dB | -13.4 dB |

## Known limitations
- The model allows two partials per band. A strummed chord often puts
  three or more in a band, plus pick noise and string wobble. Then the fit
  is garbage and the output is rough.
- At the fastest speed a low E power chord loses its B1 sub (three
  partials in one band).

## Review notes
- [x] Generic tests pass. Own tests: sines at every speed, E2 + B2
      separation, power chord at the down speed, nothing above 2 kHz,
      dry-only clean.
- [x] Memory: band state (~50 KB) in a static array in SRAM. Flash 85%.
- [x] CPU estimate: about the same as v2 on desktop.
- [ ] CPU on the pedal.

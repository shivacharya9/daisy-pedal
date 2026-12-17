# octave_fb

**What it does:** adds an octave down and an octave up to everything you
play, chords included, with a complex filterbank. This is **version 2** of
the poly-octave comparison and the low-latency one. v1 is `octave_pv`.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Knob 4 | Envelope match | 0 = the filterbank's own envelope, 1 = octaves follow the dry guitar's envelope (attacks up to 2x, ring-out cut) |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (4th-order, per band, octave-down voice only) |

Knobs 1-3 and Toggle 2 match `octave_pv`, so the same settings compare the
two versions directly.

## How it works

```
in -> 37-tap low-pass -> keep every 4th sample (12 kHz)
   -> 42 complex band-pass filters, 50 Hz to 2.4 kHz, 2 per ERB
   -> per band: measure frequency, undo the filter's phase shift,
                up = |z| at double the angle, down = |z| at half the angle
   -> sum bands -> gentle high-pass -> envelope match -> levels
   -> 96-tap polyphase interpolation back to 48 kHz -> + dry -> soft limit
```

The method follows Thuillier (2016, Aalto University, "Real-time polyphonic
octave doubling for the guitar"), which phase-doubles each band of an ERB
filterbank. The header comment in `effect.h` explains the idea step by step.
Three details make it work:

1. **12 kHz internal rate.** It's 4x cheaper, and nothing above ~3 kHz gets
   octaved. That band-limits the octave up for free.
2. **Phase correction per band.** Each band undoes its own filter's phase
   shift at the frequency it measures. Without this, overlapping bands
   cancel after doubling. It needs no trig: the correction is `d^2/|d|^2`
   with `d = 1 - p e^(-iw)`.
3. **Square-root sign.** For the octave down, each band picks the root
   closest to its own and its neighbours' previous output. That keeps the
   sub continuous and the bands in step.

## Measured (desktop)
- Level is flat within about ±0.5 dB from 70 Hz to 1.8 kHz (sine in, octave
  out).
- Purity on a single sine: the octave is 28 to 49 dB above everything else.
  The phase vocoder manages 40 to 60 dB. The leftovers are a 3f/2 product
  in the sub and a 4f product in the up.
- Latency depends on pitch, because a narrow band needs time to respond.
  A 440 Hz octave reaches half level in under 10 ms (tested). The low E's
  bands are about 25 ms. The phase vocoder is 27 to 107 ms for every note.

## Known limitations
- Two partials in one band (close notes in a chord) multiply into extra
  tones. On dense chords that's a slight roughness. It's the filterbank's
  counterpart to the phase vocoder's blur.
- No content above ~2.4 kHz is octaved. That's deliberate.

## Review notes
- [x] Generic tests pass. Own tests: sines down and up at 98 Hz to 1 kHz,
      power chord gives E1 + B1, latency under 10 ms at 440 Hz, sub low cut,
      envelope match tightens the release, dry-only is clean.
- [x] Memory: 22 KB internal SRAM (the whole firmware), no SDRAM. Flash
      75.0%.
- [x] CPU estimate: about 25% on the pedal. That's ~96 M instructions per
      second of audio, profiled on desktop; 42 bands x 12 kHz, each with
      4 square roots or divides.
- [ ] CPU on the pedal: avg __ % / max __ %
- [ ] Listen with a real DI recording.

# harmtrem_vintage

**What it does:** harmonic tremolo modelled on the 1960-63 Fender
"brownface" amps. The guitar is split into a bass band and a treble band,
and the two are turned up and down in opposite phase, so the tone swings
between dark and bright with a phasey sweep instead of a plain volume
throb. This is **approach 1** of the harmonic tremolo comparison (see also
[harmtrem_neural](../harmtrem_neural/README.md) and
[harmtrem_modern](../harmtrem_modern/README.md)).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Speed | 1 to 10 Hz (log taper), about 3.2 Hz at noon |
| Knob 2 | Intensity | 0 to 100% (linear) |
| Knob 3 | Crossover | both split filters x0.5 to x2 (log), noon = stock 145 Hz / 637 Hz |
| Knob 4 | Level | -9 to +9 dB, 0 dB at noon |
| Knob 5 | Tube bias | how far full intensity drives the triodes: soft (never reaches cut-off) to deep throb with a little grit |
| Toggle 1 | LFO | up = tube phase-shift oscillator (slightly flattened, lopsided sine), middle = pure sine, down = rounded square |
| Toggle 2 | Stereo | up = mono, middle = wide (right LFO 90 deg ahead), down = swap (right LFO 180 deg ahead: bass left while treble right) |
| Toggle 3 | Listen | up = both bands, middle = low band only, down = high band only (to hear what each half is doing) |
| Footswitch 1 | Tap tempo | two taps set the speed; move Knob 1 to go back to the knob |

## How it works

1. **Split** with the circuit's own component values: a 220 k / 5 nF
   low-pass (145 Hz) and a 250 pF / 1 M high-pass (637 Hz), both gentle
   first-order filters. The gap between them leaves the low mids (around
   300 Hz) about 8 dB down even with the LFO stopped: that scoop is part
   of the brownface sound, and it's why the sweep sounds phasey.
2. **LFO**: a sine pushed slightly off-centre into a soft saturator, like
   the 12AX7 phase-shift oscillator, plus an inverted copy at 0.85x gain
   (the inverter triode isn't a perfect mirror).
3. **Triode gain**: each band's gain is sqrt(1 + swing x LFO), the
   textbook triode law. Dips are sharper than peaks, and past swing = 1 the
   tube is cut off for part of the cycle. Because gain squared averages to
   1, intensity doesn't change the average loudness.
4. **Recombine**, with a soft saturator per band for the tube's gentle
   peak rounding.

Which parts are measured facts and which are assumptions is listed at the
top of `core/fx/brownface.h`.

## Seed3 CPU (estimate)

Counted on an emulated Cortex-M7 (qemu, one 48-sample block, divides and
square roots weighted at 14 cycles): about **30k cycles per block, 6% of
the 480k budget**, the same in every mode (both channels always run).
Confidence about +-25%: qemu doesn't model the M7's dual issue (which makes
it faster) or memory waits (slower). Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_vintage`.

## Known limitations

- Not modelled: the amp's tone stack, power amp and speaker, and the faint
  low "tick" of LFO bleeding into the audio.
- The LFO shape and inverter mismatch are educated guesses, not
  measurements of a real amp. Fender's harmonic vibrato also differed
  between models (Concert, Pro, Super, Vibrasonic ...); this uses one set
  of published values.

## Review notes
- [x] Opposite-phase bands, steady at zero intensity, mid scoop, triode
      asymmetry, stereo swap and tap tempo each have a test.
- [ ] CPU on the pedal: avg __ % / max __ %

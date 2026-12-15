# overdrive

**What it does:** a classic overdrive. Boosts the signal into a clipper
that rounds off the peaks, which adds harmonics (the "dirt").

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Drive | 0 to +36 dB gain into the clipper (dB taper) |
| Knob 2 | Tone | low-pass after the clipper, 800 Hz to 8 kHz (log taper) |
| Knob 3 | Level | output, -30 to -2 dB (dB taper) |
| Toggle 1 | Clip shape | up = soft (tanh), middle = asymmetric, down = hard |

## How it works
`in -> 120 Hz high-pass -> drive -> clip -> DC blocker -> tone -> level`.
Cutting lows before clipping keeps chords clear. Asymmetric clipping makes
even harmonics (warmer, more "tube") but also a DC offset, hence the DC
blocker.

## Review notes
- [x] Generic tests pass; drive, tone and level each have a test.
- [ ] Known limitation: no oversampling, so high drive + hard clip aliases
      (a slightly grainy fizz on high notes). A good next lesson: 2x or 4x
      oversampling around the clipper.
- [ ] CPU on the pedal: avg __ % / max __ %

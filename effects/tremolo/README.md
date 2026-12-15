# tremolo

**What it does:** rhythmic volume wobble, like an amp's built-in tremolo.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Rate | 0.5 to 15 Hz (log taper) |
| Knob 2 | Depth | 0 to 100% (linear) |
| Toggle 1 | Shape | up = sine, middle = triangle, down = rounded square |
| Toggle 2 | Stereo | up = both sides together, down = pan (opposite phase) |

## How it works
A phase accumulator (`phase += rate / sample_rate`) drives a low-frequency
oscillator. Output = input x (1 - depth x lfo), so the gain is never above 1
and the effect cannot clip. The "square" uses tanh on a sine so its edges
are steep but not instant: an instant edge would click.

## Review notes
- [x] Rate, depth and pan behaviour each have a test.
- [ ] CPU on the pedal: avg __ % / max __ %

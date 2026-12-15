# delay

**What it does:** digital echo with repeats that get darker as they fade,
plus tap tempo on footswitch 1.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Time | 40 ms to 1.5 s (log taper) |
| Knob 2 | Feedback | 0 to 95% (linear) |
| Knob 3 | Mix | echo level, 0 to 100% (dry stays at full level) |
| Knob 4 | Tone | low-pass on the repeats, 1 to 12 kHz (log taper) |
| Footswitch 1 | Tap tempo | tap twice; turning Time takes control back |

## How it works
A circular buffer of 192,000 floats lives in SDRAM (`FX_SDRAM`). Each sample
is written at the write head and read back `time x sample_rate` samples
behind it, with linear interpolation between samples. Delay time glides at
up to 0.5 s per second, so turning the knob bends the pitch of the repeats
like a tape echo instead of clicking. The feedback path has a tone filter
(DaisySP `OnePole`) and a soft clipper so it can never run away. The output
uses `SoftLimit`, which is transparent below 70% of full scale.

## Review notes
- [x] Echo timing, tap tempo and feedback decay are tested.
- [x] 750 KB SDRAM, confirmed in the firmware memory report.
- [ ] CPU on the pedal: avg __ % / max __ %

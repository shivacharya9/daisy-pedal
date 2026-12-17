# octave_track

**What it does:** adds an octave down and an octave up to everything you
play, chords included. This is **version 3** of the poly-octave comparison:
the v2 filterbank (`octave_fb`) rebuilt to make less "wrong" sound on
chords. v1 is `octave_pv` (phase vocoder).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Knob 4 | Pick-attack duck | 0 = off, 1 = the octaves dip on each pick attack and recover over ~15 ms |
| Toggle 1 | Tracking | up = fast (~9 ms on low E), middle = balanced (~18 ms), down = clean (~24 ms). Flipping it fades the octaves out and back in (~10 ms) |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (4th-order, per band, octave-down voice only) |

Knobs 1-3 and Toggle 2 match `octave_pv` and `octave_fb`, so the same
settings compare all three versions.

## How it works

```
in -> low-pass, 48k -> 12k -> 55 Hz high-pass
   -> 49 complex band-pass filters, 60 Hz to 1.4 kHz, 3 per ERB, 2 or 4 poles
   -> per band: measure the frequency it hears (averaged over a few ms)
                play it only if this band's centre is the closest one   (ownership)
                turn it down if the frequency wobbles (two partials)    (stability)
                undo the filter's phase and gain at that frequency
                up = |z| at double the angle, down = |z| at half the angle
   -> sum bands -> gentle high-pass -> attack duck -> levels
   -> back to 48 kHz -> + dry -> soft limit
```

Why v1 and v2 make extra sounds: both assume that each analysis slot holds
one sine. When two partials share a slot, squaring them (octave up) also
creates their sum frequency, and the square root of two beating partials
(octave down) crackles each time the beat passes through zero. v3 attacks
that from four sides. The `effect.h` header comment has the details:

1. **Guitar-only input.** Nothing below 55 Hz or above 1.4 kHz (the 24th
   fret of the high E) is octaved. The crowded upper harmonics, where most
   collisions happen, stay in the dry signal only.
2. **Sharper, denser bands** (Toggle 1), so more partials get a band to
   themselves. Sharper bands are slower to respond: that's the trade-off
   you pick with the toggle.
3. **One band per partial.** In v2 every band that heard a partial played
   it, each with a slightly different error. In v3 only the band whose
   centre is closest plays it, at the corrected level.
4. **Stability gate** (balanced and clean modes). A band holding two
   partials measures a wobbling frequency. Those bands are turned down.
   You lose a little content instead of getting crackle. In fast mode the
   wide bands collide so often that the gate only made things quieter, so
   it's off there.

## Measured (desktop)
- Level is flat within about ±1 dB from 82 Hz to 1.32 kHz (sine in,
  octave out). It drops ~1.5 dB at 70 Hz.
- Purity on a single sine: the octave is 35 to 60 dB above everything else
  (v2: 28 to 49 dB).
- "Wrong" sound on test chords (E5, G, D, Em), in dB below the octave,
  higher is cleaner:

  | Version | Sub | Up |
  | --- | --- | --- |
  | v1 PV 2048 | 2-21 | 1-19 |
  | v1 PV 4096 | 11-47 | 8-40 |
  | v2 | 6-20 | 2-8 |
  | v3 fast | 9-18 | 3-6 |
  | v3 balanced | 12-31 | 5-20 |
  | v3 clean | 17-39 | 10-29 |

- E2 + B2 together: the out-of-place sum tone in the octave up is 16 dB
  lower than v2's in clean mode (tested).
- Latency to half level, low E / A4: fast 9 / 5 ms, balanced 18 / 7 ms,
  clean 24 / 11 ms. v2 is 10 / 6 ms; the phase vocoder is 27 to 107 ms.

## Known limitations
- Selectivity costs latency. Telling 82 Hz from 123 Hz takes a filter that
  listens for tens of milliseconds; no setting avoids that.
- The stability gate removes partials that collide (for example the 490 Hz
  and 494 Hz harmonics of a G chord). On dense chords the octaves get a
  bit thinner rather than rough.
- Fast mode is about as clean as v2; its point is latency.
- In balanced and clean modes the octaves on chords come out 1-4 dB
  quieter than v2's, because colliding partials are left out. Turn
  Knobs 2-3 up a little to match.
- The synthetic test chords use plucked-string models with noisy attacks.
  A real DI recording will tell more.

## Review notes
- [x] Generic tests pass. Own tests: sines down and up from 82 Hz to
      1.32 kHz in every mode, nothing above the guitar range, power chord
      gives E1 + B1 in every mode, less intermodulation than v2, latency
      per mode, sub low cut, attack duck dips then recovers, mode switch
      recovers, dry-only is clean.
- [x] Memory: 27 KB internal SRAM (the whole firmware), no SDRAM. Flash
      77.0%.
- [x] CPU estimate: fast mode about the same as v2 (~25% on the pedal),
      balanced and clean about 1.3x that (~33%). Profiled on desktop.
- [ ] CPU on the pedal (build with `LOG=1`): avg __ % / max __ % per mode
- [ ] Listen with a real DI recording.

# synth

**What it does:** turns your guitar into a synthesizer, chords included.
Every note becomes a sawtooth, square or pulse wave, at pitch or an octave
up or down, through a resonant filter that your picking opens and closes.
Hold Footswitch 1 to freeze what you're playing as a pad and play over it.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear). Fully left = synth only |
| Knob 2 | Synth level | 0 to 200% (linear), unity at noon: about as loud as the dry guitar (RMS) on the test recording |
| Knob 3 | Filter cutoff | 80 Hz to 6 kHz (log taper), ~690 Hz at noon |
| Knob 4 | Filter resonance | Q 0.5 to 10 (log taper), Q 2.2 at noon. High settings give the vocal "quack" |
| Knob 5 | Filter envelope | how far each pick sweeps the cutoff: 0 to 4 octaves. The sweep follows your picking strength and closes as the note dies |
| Knob 6 | Attack | swell time on every pick: instant (left) to 1.5 s (log taper, ~55 ms at noon). Re-triggers on each new pick, even over a ringing note |
| Toggle 1 | Waveform | up = sawtooth (bright, brassy) / middle = square (hollow, clarinet-like) / down = 25% pulse (nasal) |
| Toggle 2 | Octave | up = one octave up / middle = at pitch / down = one octave down |
| Toggle 3 | Filter | up = low-pass, picking opens it / middle = band-pass, picking sweeps it up / down = low-pass, picking closes it (the filter starts at Knob 3 and dips on each pick) |
| Footswitch 1 | Freeze (hold) | while held, the chord you were playing at the press keeps sounding as a steady pad (30 ms fade in, 300 ms fade out). The live synth keeps playing on top |

Footswitch 2 is the pedal's (effect switching, bypass on hold), as for every
effect.

## How it works

The full explanation is in the header of `effect.h`. In short:

1. **Find the partials without finding the notes.** The input runs through
   the same 80-band complex filter bank as `effects/octave` (from the
   Terrarium poly octave, 60 Hz to 1.7 kHz at an 8 kHz rate). Each band's
   output is an arrow `y = |y| e^{i phi}` that turns with one partial.
2. **Soft peak pick.** Each band is weighted by `m^4 / (m_left^4 + m^4 +
   m_right^4)` so a partial that spills over 2-3 bands counts once.
3. **A waveform per partial.** `u = y / |y|` raised to the power k is that
   partial's k-th harmonic, locked to it. `sum Im(u^k) / k` is a sawtooth;
   odd k only is a square. Harmonics stop below 3.4 kHz, so nothing
   aliases. `u^2` and `sqrt(u)` give the octaves.
4. **Level from the input, shape from the bands.** The narrow bands take
   20-60 ms to ring up, which would make every note fade in. So the bands
   only set the balance between partials (each band's share of the total),
   and the loudness follows the input's envelope, which reacts in ~1 ms,
   compressed 4:1 so notes sustain like a synth. A gate closes the synth
   below about -63 dBFS.
5. **Filter.** A resonant state-variable filter (trapezoidal / Simper SVF)
   at 48 kHz, with the cutoff moved by a picking envelope.

### Why it handles chords

Each band only ever works on its own arrow; no two notes are ever
multiplied together. A fuzz on a chord makes sum and difference tones
(intermodulation), which is why distorted chords get muddy. Here a major
third measures more than 30 dB clean of its 57 Hz difference tone
(`synth_chord_makes_no_intermodulation`).

### Is this a "real" polyphonic synth?

Partly. A keyboard synth has one oscillator per note. Doing that from a
guitar means separating the notes of a chord first, which needs either a
hexaphonic pickup (one output per string, like Roland's GK system) or
polyphonic pitch detection, which is slow and error-prone on a guitar's
inharmonic, quickly changing chords. This effect does the next best thing:
one waveform per *partial*. For a single note the fundamental's waveform
dominates, and the upper partials add their own waveforms on the same
harmonic series, with phases that drift slowly against each other (a string's
partials are slightly sharp). So it sounds like a synth voice with a little
built-in movement, and it stays clean on chords, but every note keeps a
trace of the guitar's own tone balance.

## Measurements (desktop)

- **Onset** (time to half of the steady level, sine burst, filter open):
  low E 9 ms, A4 10 ms at pitch; 10 / 6 ms an octave down; 17 ms for low E
  an octave up.
- **Level:** Knob 2 at noon gives -20 to -22 dBFS RMS on
  `recordings/guitar-1.wav` (dry: -21.3 dBFS), peaks -6 to -9 dBFS.
- **CPU:** 257 ns/sample on the desktop test machine, less than the
  Terrarium port (379 ns) and about a fifth of `effects/octave`. A rough
  Seed3 estimate is 25-40% load; confirm with `make flash-log`.
- **Memory:** about 12 KB of state, all internal RAM (no SDRAM needed).

## Review notes

- [x] Listened to `make render EFFECT=synth` at extreme knob settings
      (clips: project files `synth/`)
- [ ] CPU on the pedal (`make flash-log`): avg __ % / max __ %
- [ ] Known limitations:
  - The synth's top end stops at ~3.4 kHz (the 8 kHz processing rate).
    With the filter at the top of its range it sounds like an analogue
    synth with its filter open to about there, not a buzzy digital saw.
  - Only input from 60 Hz to 1.7 kHz is used: higher frets on the high E
    lose their fundamentals' upper partials first.
  - Freeze captures each band's frequency over the last ~4 ms; a note
    whose pitch is bending at the press holds a slightly off pitch.

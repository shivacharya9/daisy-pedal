# octave_pv

**What it does:** adds an octave down and an octave up to everything you
play, including full chords, using a phase vocoder (FFT, 4x overlap). This
is **version 1** of a poly-octave comparison: the quality reference for
sustained chords. It is not the low-latency version.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Dry level | 0 to 100% (linear), never delayed |
| Knob 2 | Octave down level | 0 to 100% (linear) |
| Knob 3 | Octave up level | 0 to 100% (linear) |
| Toggle 1 | Frame size N | up = 1024 (27 ms lag), middle = 2048 (53 ms), down = 4096 (107 ms) |
| Toggle 2 | Sub low cut | up = off, middle = 120 Hz, down = 200 Hz (4th-order, on the octave-down voice's input) |

The octave levels are applied once per frame. Overlap-add crossfades the
frames, so turning a knob glides over about N samples without clicking.
Flipping Toggle 1 fades the octaves out for a few ms, restarts the phase
vocoder at the new size, and fades back in as the first frames arrive.

## How it works

```
in -> ring buffer -> every H = N/4 samples:
        Hann window -> FFT -> find peaks -> for each peak region:
            copy to f/2 (sub) and 2f (up), rotate phase -> IFFT ->
        Hann window -> overlap-add -> x fade -> + dry -> soft limit -> out
```

1. **Frames.** Every H = N/4 samples, take the last N samples, window them
   and take the FFT. With 4x overlap, every sample is in 4 frames.
2. **Peaks.** Each partial of each note is a peak in |X|: a bin louder than
   its two neighbours on each side. A peak "owns" the bins halfway to the
   next peaks (its *region*).
3. **True frequency.** A bin only says "near k x 48000 / N Hz". How far the
   peak's phase moved since the last frame, compared with what bin k would
   do, gives the exact frequency. That measurement is the "phase vocoder".
4. **Shift.** Each region is copied whole to the bin nearest f/2 or 2f, then
   rotated by a phase that advances by (ratio - 1) x w x H per frame. That is
   Laroche & Dolson's (1999) peak-based pitch shifting. Moving whole
   regions keeps the bins of one note in phase with each other, which avoids
   most of the "phasey" sound of the textbook per-bin method.
5. **Back to sound.** Inverse FFT, window again, overlap-add. Two Hann
   windows at 4x overlap sum to 1.5, so the result is scaled by 1/1.5.

**Zero-phase windowing.** Each frame is rotated by N/2 before the FFT, so
phases are measured at the frame's centre. With that, all bins of a peak
share one phase and a region can be moved without per-bin phase fixes.

**Paced CPU.** One frame costs two FFTs plus the peak work. Done in a
single go, that is most of a 1 ms audio block. Instead the job is split into
about 150 to 300 small steps of roughly equal cost, and `Pace()` runs just
enough of them per sample to finish by the next hop. That keeps every audio
block's CPU about equal. The price is one extra hop of latency.

The FFT (`core/fx/fft.h`) is a plain radix-2 real FFT that can be run in
steps. CMSIS-DSP's would be faster but cannot be paused.

## Expected sound and limitations

- **Latency.** The octaves arrive N + H - 1 samples after the dry note: 27,
  53 or 107 ms. 2048 is the usual compromise. Above ~10 ms the octave
  feels detached from the pick, a bit like a short slapback. This is the
  main reason to build the filterbank version next.
- **Low-note resolution vs speed.** Bins are 47, 23 or 12 Hz apart, and a
  peak is about 4 bins wide. With N = 1024, the low E (82 Hz) and B (123 Hz)
  of a power chord blur into one peak, so the sub warbles. N = 4096 keeps
  them apart but lags 107 ms. Compare `20/21/22-chords-sub-only-*.wav`.
- **Transient smearing.** A pick attack is spread over a whole frame, so the
  octaves have soft attacks.
- **Close peaks shifted down overlap.** The regions of two notes can land
  on top of each other after f/2, which adds a little roughness on dense
  chords.
- **Sub low cut (Toggle 2).** The sub of the lowest fundamentals (41 to
  55 Hz) is mostly rumble, and it is where the PV is least accurate. The
  low cut drops those peaks before they are shifted. The sub of the 2nd
  and 3rd harmonics still makes you hear the octave down (the "missing
  fundamental" effect), so it sounds tighter, not thinner. Phone speakers
  cannot play below ~100 Hz at all, so judge subs on headphones.
- Phase locking keeps the "phasiness" low but not zero. The octave up is
  the most exposed, because shifting up doubles any phase error.

## Review notes
- [x] Generic tests pass. Own tests: FFT vs naive DFT and round trip, sine
      down/up at all three sizes, power chord gives E1 + B1, latency is
      N + H - 1, toggle switch recovers, dry-only is clean.
- [x] Memory: about 147 KB SDRAM (rings, spectra, phases) and 32 KB
      internal SRAM (FFT buffer, twiddles, bit-reverse table).
      Firmware: 75.5% of the 128 KB flash (delay: 72.5%).
- [x] CPU estimate: ~115 ns/sample on a desktop core with noise input (the
      worst case, the most peaks). The Daisy is roughly 25x slower, so that
      is ~15% average with every block about equal.
- [ ] CPU on the pedal: avg __ % / max __ % at N = 1024 / 2048 / 4096
- [ ] Listen with a real DI recording (`make render EFFECT=octave_pv
      IN=my_di.wav ARGS='--k2 0.8 --k3 0.5 --t1 mid'`).

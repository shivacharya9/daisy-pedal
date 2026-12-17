# harmtrem_neural

**What it does:** the same brownface harmonic tremolo as
[harmtrem_vintage](../harmtrem_vintage/README.md), but the audio is made
by a small neural network instead of filters and gain formulas. This is
**approach 2** of the harmonic tremolo comparison (see also
[harmtrem_modern](../harmtrem_modern/README.md)).

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Speed | 1 to 10 Hz (log taper), about 3.2 Hz at noon |
| Knob 2 | Intensity | 0 to 100% (linear); fed to the network as an input |
| Knob 4 | Level | -9 to +9 dB, 0 dB at noon |
| Toggle 1 | LFO | up = tube phase-shift oscillator, middle = pure sine, down = rounded square |
| Toggle 2 | Stereo | up = mono, middle = wide (90 deg), down = swap (180 deg). Stereo runs a second copy of the network |
| Footswitch 1 | Tap tempo | two taps set the speed; move Knob 1 to go back to the knob |

Knobs 3, 5, 6 and Toggle 3 do nothing: the network learned the circuit
only at harmtrem_vintage's stock Crossover and Tube bias (both noon).

## How it was trained

There's no recording of a real brownface amp, so the teacher is the
circuit model. That's the honest limit of this approach: it can only be as
authentic as harmtrem_vintage. It does prove that a network small enough
for the Seed3 can learn a harmonic tremolo, and the same code and script
could learn from a real amp if you ever record one (feed test audio
through the amp's vibrato channel, with the amp's LFO signal or a clicked
reference to recover its phase).

1. **Data** (`tools/neural_trem/gen_data.cpp`): 55 s of audio: the first
   10 s of `recordings/guitar-1.wav`, synthetic notes and chords, a pluck,
   a sine sweep and noise. Every 1 s segment gets a random speed (1-10 Hz),
   intensity (30% of segments at full), LFO shape and input gain. For each
   sample it saves (guitar, LFO value, intensity) as inputs and the circuit
   model's output as the target.
2. **Network**: a GRU with 8 hidden values and one linear output (321
   weights). Its gates can act as adjustable one-pole filters (to learn the
   145 Hz / 637 Hz split) and they multiply (to apply the LFO gains).
3. **Training** (`tools/neural_trem/train.py`, PyTorch, CPU): 3000 steps of
   32 random 85 ms excerpts, Adam with a cosine learning-rate decay, loss =
   error-to-signal ratio (ESR) on the audio plus ESR on a high-passed copy
   so the treble counts as much as the bass. About 40 minutes on 4 cores.
4. **Export**: the script writes `weights.h`. The C++ GRU reproduces
   PyTorch's maths and is checked against the circuit model in `test.cpp`.

### How close it gets

ESR = energy of (network - circuit model) / energy of circuit model.
0.01 means the error is 20 dB below the signal.

| Network | Held-out guitar (last 6.7 s, never trained on) | Seed3 load (mono) |
| --- | --- | --- |
| GRU, 8 hidden (shipped) | 0.0145 (-18.4 dB) | ~20% |
| GRU, 16 hidden (tried) | 0.0112 (-19.5 dB) | ~55-60% |

Rendered through the pedal code at stock settings, the error is -19.2 dB on
the part it trained on and -19.8 dB on the part it never saw, so it
generalises rather than memorising. You can hear the leftover error in
`harmonic-tremolo/23-neural-error-vs-vintage-x4.wav` (turned up 12 dB).

## Seed3 CPU (estimate)

Counted on an emulated Cortex-M7 (qemu, 48-sample blocks, divides weighted
at 14 cycles, no credit for dual issue, so if anything high):

| Mode | Cycles / block | Load |
| --- | --- | --- |
| Mono (Toggle 2 up) | ~96k | ~20% |
| Wide or swap stereo (two networks) | ~186k | ~39% |

It fits, but it is 3-6x the cost of the circuit model it imitates (~6%).
The 16-unit network would need about 110% in stereo, so it doesn't fit.
Storing the weights transposed and fully unrolling the loops (so the
sums stay in FPU registers) trimmed about 10%. Most of what's left is
weight loads, multiply-adds and the 24 sigmoid/tanh, each with one divide. Pedal measurement not done yet:
`make flash-log EFFECT=harmtrem_neural`.

## Retraining

```
c++ -O2 -std=c++17 -Icore -Ihost tools/neural_trem/gen_data.cpp host/wav.cpp -o /tmp/gen_data
/tmp/gen_data /tmp/train.f32 train1.wav train2.wav ...
/tmp/gen_data /tmp/test.f32 heldout.wav
pip install torch numpy
NT=4 python3 tools/neural_trem/train.py /tmp/train.f32 /tmp/test.f32 8 effects/harmtrem_neural/weights.h 3000
```

## Known limitations

- Only as authentic as its teacher (harmtrem_vintage at stock settings).
- Stereo costs a second network.
- With no input the network still hums faintly at the LFO rate (about
  -51 dBFS, mostly below hearing): nothing in training told it that
  silence must give exactly silence. A gate that only acts below -80 dBFS
  input removes it. Retraining with silent stretches would fix it properly.

## Review notes
- [x] Opposite-phase bands and closeness to the teacher have tests.
- [ ] CPU on the pedal: avg __ % / max __ %

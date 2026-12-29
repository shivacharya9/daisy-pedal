# Daisy pedal effects

Guitar effects for the **Electrosmith Daisy Seed3** in a **Cleveland Music
Co. Hothouse** pedal, built so every effect can be written, heard and tested
on a laptop before it goes near the hardware.

```
core/fx/        hardware-free framework (effect interface, smoothing, DSP helpers)
effects/<name>/ one folder per effect: effect.h, test.cpp, README.md
dev/<project>/   experiments kept for comparison (dev/octave: 16 octave versions)
host/           desktop tools: fxrender (effect -> WAV), fxgen (test signals)
tests/          tiny test framework + safety tests run on every effect
firmware/       wires ONE effect to the Hothouse (bypass, LEDs, DFU, CPU meter)
hothouse/       Cleveland Music Co.'s Hothouse hardware class (GPL-3.0)
lib/            libDaisy v9.0.0 and DaisySP (git submodules)
docs/           REVIEW_CHECKLIST.md
```

## Effects

| Effect | What it is |
| --- | --- |
| [octave](effects/octave/README.md) | Polyphonic octave pedal: one and two octaves up and down, Leslie / doubling chorus, aging. The default build |
| [glitch](effects/glitch/README.md) | Glitch sampler: Microcosm-style and other micro-looping modes, in 5 s of internal RAM |
| [pulse_wah](effects/pulse_wah/README.md) | Tempo-synced filter pulse and auto-wah, after the AdrenaLinn sounds on "I Don't Trust Myself" |
| [plate](effects/plate/README.md) | Plate reverb after the EMT 140, tuned against a simulated steel plate |
| [shimmer](effects/shimmer/README.md) | Shimmer reverb: a long hall with octaves from the octave pedal's filter bank |
| [delay](effects/delay/README.md) | Digital echo; repeats get darker as they fade |
| [overdrive](effects/overdrive/README.md) | Classic overdrive |
| [tremolo](effects/tremolo/README.md) | Amp-style tremolo |
| [passthrough](effects/passthrough/README.md) | Does nothing: for testing the hardware |

The octave's development history and its 16 earlier versions are in
[dev/octave](dev/octave/README.md).

## Desktop quick start (no hardware)

Needs a C++17 compiler, CMake and Make (macOS: `xcode-select --install` and
`brew install cmake`).

```sh
git clone --recursive <this repo>
make test                                   # build + run all tests
make sounds                                 # synthetic riff, strummed chords etc. in audio/
make render EFFECT=overdrive ARGS='--k1 0.8 --t1 mid'
open audio/out/overdrive.wav                # listen
make render EFFECT=tremolo ARGS='--sweep k1'   # hear the rate knob sweep
make render EFFECT=delay IN=my_di_guitar.wav ARGS='--tap 0.375 --tail 3'
```

Record a dry (DI) guitar track in any DAW, export it as WAV and use it as
`IN=`: that is the closest thing to playing through the pedal.

## Adding an effect

```sh
make new NAME=fuzz      # creates effects/fuzz/ from tools/effect_template
make test               # fuzz is already included in every safety test
```

## Pedal

One-time setup: install the Daisy toolchain (see
[docs.daisy.audio](https://docs.daisy.audio/)), then `make libs`.

```sh
make firmware EFFECT=delay      # -> firmware/build/delay/delay.bin
make flash EFFECT=delay         # pedal in DFU mode: hold both footswitches 2 s
make flash-log EFFECT=delay     # prints CPU load over USB serial
```

On the pedal: footswitch 2 is reserved for switching effects (tap = next
effect, once the pedal holds several; hold 0.5 s = bypass, LED 2 on =
effect on), footswitch 1 belongs to the effect, both held for 2 s =
reboot into flash mode.

The `.bin` files also work with the browser-based
[Hothouse Flasher](https://clevelandmusicco.github.io/HothouseFlasher/) and
Electrosmith's Daisy Web Programmer (linked from docs.daisy.audio), so you
can flash without the command line.

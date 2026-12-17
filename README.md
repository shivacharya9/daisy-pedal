# Daisy pedal effects

Guitar effects for the **Electrosmith Daisy Seed3** in a **Cleveland Music
Co. Hothouse** pedal, built so every effect can be written, heard and tested
on a laptop before it goes near the hardware.

```
core/fx/        hardware-free framework (effect interface, smoothing, DSP helpers)
effects/<name>/ one folder per effect: effect.h, test.cpp, README.md
host/           desktop tools: fxrender (effect -> WAV), fxgen (test signals)
tests/          tiny test framework + safety tests run on every effect
firmware/       wires ONE effect to the Hothouse (bypass, LEDs, DFU, CPU meter)
hothouse/       Cleveland Music Co.'s Hothouse hardware class (GPL-3.0)
lib/            libDaisy v9.0.0 and DaisySP (git submodules)
docs/           REVIEW_CHECKLIST.md
```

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

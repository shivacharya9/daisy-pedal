# Notes for Claude (and humans) working in this repo

Guitar effects for an Electrosmith Daisy Seed3 in a Cleveland Music Co.
Hothouse pedal. The owner is learning DSP and embedded C++ while building
this: explain the *why* in comments and in replies, without dumbing it down.

## Layout
- `core/fx/` hardware-free framework: `EffectBase`, `Controls`, smoothing,
  DSP helpers, `FX_SDRAM`. Builds for desktop and ARM.
- `effects/<name>/` one folder per effect: `effect.h` (class
  `fx::<name>::Effect`), `test.cpp`, `README.md`. Folder names are
  snake_case. CMake and the firmware find effects by folder name; no
  registration needed.
- `dev/<project>/<name>/` experiments kept for comparison, same layout as
  an effect (e.g. `dev/octave/` holds the 16 versions that led to
  `effects/octave`; its README.md is the development history). CMake, the
  tests and `make firmware EFFECT=<name>` find them too, so folder names
  must be unique across `effects/` and `dev/`. When an experiment becomes
  the finished effect, move it to `effects/` and document the history in
  the dev folder.
- `host/` desktop tools: `fxrender` (effect on a WAV), `fxgen` (test
  signals), WAV I/O, generated registry.
- `tests/` tiny test framework + `generic_tests.cpp`, which runs safety
  checks on every effect automatically.
- `firmware/` `main.cpp` wires one effect to the Hothouse. Footswitch 2
  belongs to the pedal, never to an effect: it is reserved for switching
  between effects (the pedal will become a multi-effect). Tap = next
  effect (not built yet), hold 0.5 s = bypass. Both footswitches held
  2 s = DFU mode. Effects may only use footswitch 1.
- `hothouse/` Cleveland Music Co.'s `Hothouse` class (GPL-3.0), copied
  from HothouseExamples.
- `lib/` submodules: libDaisy (v9.0.0, needed for Seed3) and DaisySP.

## Commands
- `make test` build and run all desktop tests (always run before
  finishing a change).
- `make render EFFECT=x ARGS='--k1 0.7 --t1 down'` -> `audio/out/x.wav`
- `make new NAME=x` scaffold a new effect from `tools/effect_template/`.
- `make firmware EFFECT=x` ARM build (needs `make libs` once).

## Rules for effect code
- Never allocate, lock, log or do I/O in `Process()` or `SetControls()`.
- Effects get footswitch 1 only (`fs1_pressed`, `fs1_held`). Footswitch 2
  is the pedal's (effect switching, bypass on hold); don't add it to
  `Controls` or give it effect jobs.
- Smooth every knob (`fx::Smoothed`, or `fx::Slewed` for delay time). The
  click test will fail otherwise.
- Peak output must stay <= 1.0 for a 0.5-peak input at any setting.
- Large buffers: `static FX_SDRAM float buf[N];` at namespace scope,
  cleared in `Init()`.
- Only MIT-licensed DaisySP modules (`daisysp.h`). The LGPL ones
  (`Tone`, `ReverbSc`, `Biquad`, ...) are not enabled.
- When adding or changing an effect, update its README controls table and
  keep `Info()` labels in sync, then work through docs/REVIEW_CHECKLIST.md.
- Explain the DSP idea in the `effect.h` header comment: this repo is also
  a learning notebook.

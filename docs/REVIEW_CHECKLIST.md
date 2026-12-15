# Effect review checklist

Use this when reviewing any effect, especially one Claude wrote. The
automated tests cover the items marked (auto); the rest need a human ear or
the pedal.

## 1. Does it do what it says?
- [ ] `effect.h` header comment explains the signal flow in plain words.
- [ ] `Info()` knob/toggle labels match what the code actually reads
      (`c.knob[0]` is Knob 1, `c.toggle[0]` is Toggle 1).
- [ ] Knob ranges feel right: frequency, time and gain use `MapExp`/`MapDb`
      (log taper); mix, depth and feedback use `MapLin`.
- [ ] `test.cpp` has at least one test proving the core behaviour (an echo
      arrives at the right time, a filter cuts highs, and so on).
- [ ] You listened: `make render EFFECT=name ARGS='...'` at minimum, maximum
      and middle settings, plus `--sweep kN` for each knob.

## 2. Real-time safety (the audio callback must never stall)
- [ ] No `new`, `malloc`, `std::vector::push_back`, `std::string`, or
      anything else that allocates inside `Process()` or `SetControls()`.
- [ ] No `printf`/logging, locks, or file access in `Process()`.
- [ ] Loops are bounded by `n` (the block size) or a fixed constant.
- [ ] Big buffers (> a few KB) are `FX_SDRAM` static arrays, cleared in
      `Init()`.

## 3. Sound quality
- [ ] (auto) Every knob change is smoothed: no clicks or zipper noise.
      Toggles may switch instantly, but listen for clicks when flipping them.
- [ ] (auto) Output never exceeds full scale with a hot guitar input.
- [ ] (auto) No NaN/inf, even with random knob mashing.
- [ ] (auto) Returns to silence; no DC offset; no denormals.
- [ ] Anything that clips or saturates gets a DC blocker if asymmetric, and
      the "Known limitations" note mentions aliasing if it clips hard
      without oversampling.
- [ ] Feedback loops have a saturator or a gain below 1 so they cannot run
      away.

## 4. CPU budget
At 48 kHz with 48-sample blocks the effect gets about 1 ms per block. A
single effect should stay under ~50% average so there is room to chain
more later.
- [ ] (auto) Desktop ns/sample in the test report is sane (a rough guide:
      the Daisy is roughly 20-50x slower than a laptop core).
- [ ] On the pedal: `make flash-log EFFECT=name`, open the USB serial port,
      record avg/max CPU in the effect's README.
- [ ] Per-sample `std::pow`, `std::exp`, `std::sin` are fine in moderation
      on the Daisy's FPU, but hoist them out of the loop when the value only
      changes per block.

## 5. Code clarity
- [ ] Someone learning DSP can follow it: named constants, short comments on
      *why*, no clever tricks without a comment.
- [ ] Uses `core/fx` helpers instead of re-inventing them.

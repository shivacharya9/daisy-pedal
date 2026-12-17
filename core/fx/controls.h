// Controls: a hardware-free snapshot of the pedal's knobs, toggles and footswitch.
//
// On the pedal, firmware/main.cpp fills this from the Hothouse once per audio
// block. On the desktop, host/render.cpp fills it from command-line flags.
// Effects only ever see this struct, never the hardware.
#pragma once
#include <cstdint>

namespace fx {

constexpr int kNumKnobs = 6;
constexpr int kNumToggles = 3;

// Three-position toggle. ON-ON switches only ever report Up or Down.
enum class Toggle : uint8_t { Up = 0, Middle = 1, Down = 2 };

struct Controls {
  // Knob positions, 0.0 (fully counter-clockwise) to 1.0 (fully clockwise).
  float knob[kNumKnobs] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
  Toggle toggle[kNumToggles] = {Toggle::Up, Toggle::Up, Toggle::Up};
  // Footswitch 1 belongs to the effect (tap tempo, hold, etc.).
  // Footswitch 2 is never passed to effects: the pedal reserves it for
  // switching effects (tap) and bypass (hold).
  bool fs1_pressed = false;  // true for exactly one block when pressed
  bool fs1_held = false;     // true while held down
};

}  // namespace fx

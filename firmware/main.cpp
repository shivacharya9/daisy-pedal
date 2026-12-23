// Pedal firmware: connects ONE effect from effects/ to the Hothouse hardware.
//
// You normally never edit this file. Pick the effect at build time:
//   make -C firmware EFFECT=tremolo
//
// What this file does, so effects don't have to:
//   - reads the 6 knobs, 3 toggles and footswitch 1 into fx::Controls
//   - footswitch 2 belongs to the PEDAL, not the effect: it is reserved
//     for switching between effects once the pedal is a multi-effect.
//     Tap = next effect (does nothing yet: a build holds one effect).
//     Hold 0.5 s = bypass on/off (click-free crossfade); LED 2 shows on/off
//   - LED 1 shows what the effect asks for (Led1() in fx/effect.h): by
//     default it lights while footswitch 1 is held
//   - holding BOTH footswitches for 2 s reboots into flash (DFU) mode
//   - measures CPU load; build with LOG=1 to print it over USB serial
#include <cstring>
#include <new>

#include "daisy_seed.h"
#include "fx/bypass.h"
#include "fx/controls.h"
#include "hothouse.h"

// FX_HEADER and FX_CLASS are set by the Makefile from EFFECT=<name>.
#include FX_HEADER

using clevelandmusicco::Hothouse;
using daisy::AudioHandle;

namespace {

Hothouse hw;
// The effect lives in zeroed RAM (.bss) and is constructed at the top of
// main(). A plain global `FX_CLASS effect;` with non-zero member defaults
// is stored as an initialised image in FLASH (.data): for the octave
// effects that was 9-18 KB of the 128 KB, mostly zeros.
//
// If it fits, that RAM is the DTCM: 128 KB wired straight to the CPU core,
// read and written in one cycle with no cache in between. The default
// RAM (AXI SRAM) runs at half the CPU clock behind a 16 KB data cache, so
// an effect whose state is bigger than the cache (octave_organ: 22 KB,
// touched every 8 kHz step) keeps waiting on cache misses. The stack also
// lives at the top of the DTCM, so we only move effects up to 96 KB and
// leave it 32 KB. Bigger effects stay in AXI SRAM. (DMA can't reach the
// DTCM, but the audio buffers are separate, so that doesn't matter here.)
constexpr bool kEffectInDtcm = sizeof(FX_CLASS) <= 96 * 1024;
template <bool kDtcm>
struct EffectStorage {
  alignas(FX_CLASS) static unsigned char bytes[sizeof(FX_CLASS)];
};
template <>
struct EffectStorage<true> {
  alignas(FX_CLASS) static unsigned char bytes[sizeof(FX_CLASS)];
};
template <bool kDtcm>
alignas(FX_CLASS) unsigned char EffectStorage<kDtcm>::bytes[sizeof(FX_CLASS)];
alignas(FX_CLASS) unsigned char EffectStorage<true>::bytes[sizeof(FX_CLASS)]
    __attribute__((section(".dtcmram_bss")));
unsigned char* const effect_storage = EffectStorage<kEffectInDtcm>::bytes;
FX_CLASS& effect = *reinterpret_cast<FX_CLASS*>(effect_storage);
fx::BypassFader bypass;
daisy::Led led_fs1, led_bypass;
daisy::CpuLoadMeter cpu;

// Hothouse stereo kit: guitar is mono, so by default the LEFT input jack
// feeds both channels and effects can still produce stereo output (the
// "mono-to-stereo" mode on the Hothouse wiki). Build with STEREO_IN=1 for
// true stereo input, e.g. after a stereo chorus earlier in the chain.
#ifndef FX_STEREO_IN
#define FX_STEREO_IN 0
#endif

fx::Controls ReadControls() {
  fx::Controls c;
  for (int i = 0; i < fx::kNumKnobs; ++i)
    c.knob[i] = hw.GetKnobValue(static_cast<Hothouse::Knob>(i));
  for (int i = 0; i < fx::kNumToggles; ++i)
    c.toggle[i] = static_cast<fx::Toggle>(
        hw.GetToggleswitchPosition(static_cast<Hothouse::Toggleswitch>(i)));
  c.fs1_pressed = hw.switches[Hothouse::FOOTSWITCH_1].RisingEdge();
  c.fs1_held = hw.switches[Hothouse::FOOTSWITCH_1].Pressed();
  return c;
}

// Footswitch 2: tap = next effect (reserved), hold = bypass. The hold
// acts as soon as it passes kBypassHoldMs, so you don't have to guess when
// to let go; the tap acts on release, since only then do we know it
// wasn't a hold. Neither fires while footswitch 1 is also down, so the
// two-footswitch DFU gesture doesn't toggle anything on its way.
constexpr float kBypassHoldMs = 500.0f;
void NextEffect() {
  // Reserved for the multi-effect build: cycle to the next effect here.
}
void HandleFootswitch2() {
  static bool hold_used = false;
  const daisy::Switch& fs1 = hw.switches[Hothouse::FOOTSWITCH_1];
  const daisy::Switch& fs2 = hw.switches[Hothouse::FOOTSWITCH_2];
  if (fs2.RisingEdge()) hold_used = fs1.Pressed();
  if (fs1.Pressed()) hold_used = true;
  if (fs2.Pressed() && !hold_used && fs2.TimeHeldMs() >= kBypassHoldMs) {
    bypass.Set(!bypass.Bypassed());
    hold_used = true;
  }
  if (fs2.FallingEdge() && !hold_used) NextEffect();
}

void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out,
                   size_t size) {
  cpu.OnBlockStart();
  hw.ProcessAllControls();

  HandleFootswitch2();

  const fx::Controls c = ReadControls();
  const float* in_r = FX_STEREO_IN ? in[1] : in[0];

  effect.SetControls(c);
  effect.Process(in[0], in_r, out[0], out[1], size);
  bypass.Apply(in[0], in_r, out[0], out[1], size);

  led_fs1.Set(effect.Led1(c.fs1_held));
  led_bypass.Set(bypass.Bypassed() ? 0.0f : 1.0f);
  cpu.OnBlockEnd();
}

}  // namespace

int main() {
  // The DTCM isn't zeroed at start-up like .bss: clear it first, so any
  // member without a default value starts at 0 as it did before.
  std::memset(effect_storage, 0, sizeof(FX_CLASS));
  new (effect_storage) FX_CLASS();  // see effect_storage above
  hw.Init(true);  // true = run the CPU at full 480 MHz
  hw.SetAudioBlockSize(48);  // 1 ms per block at 48 kHz
  hw.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);

  led_fs1.Init(hw.seed.GetPin(Hothouse::LED_1), false);
  led_bypass.Init(hw.seed.GetPin(Hothouse::LED_2), false);

  effect.Init(hw.AudioSampleRate());
  bypass.Init(hw.AudioSampleRate(), /*bypassed=*/false);
  cpu.Init(hw.AudioSampleRate(), hw.AudioBlockSize());

#if defined(FX_LOG)
  hw.seed.StartLog(false);  // USB serial; open it with any serial monitor
#endif

  hw.StartAdc();
  hw.StartAudio(AudioCallback);

  uint32_t ticks = 0;
  while (true) {
    hw.DelayMs(10);
    led_fs1.Update();
    led_bypass.Update();
    hw.CheckResetToBootloader();
#if defined(FX_LOG)
    if (++ticks % 100 == 0)  // once a second
      hw.seed.PrintLine("cpu avg " FLT_FMT3 "%%  max " FLT_FMT3 "%%",
                        FLT_VAR3(cpu.GetAvgCpuLoad() * 100.0f),
                        FLT_VAR3(cpu.GetMaxCpuLoad() * 100.0f));
#else
    (void)ticks;
#endif
  }
}

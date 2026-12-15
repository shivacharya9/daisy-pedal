// Small differences between the pedal (ARM, libDaisy) and the desktop build.
#pragma once

// FX_SDRAM puts a large static buffer in the Daisy's 64 MB external SDRAM.
// Internal RAM is only ~512 KB, so anything over a few KB (delay lines,
// loopers, reverbs) should use this. Rules for SDRAM buffers:
//   - must be a plain array (no constructor), declared at namespace scope
//   - its contents are garbage at boot: clear it in Init()
// On the desktop it is an ordinary static array.
#if defined(FX_FIRMWARE)
#define FX_SDRAM __attribute__((section(".sdram_bss")))
#else
#define FX_SDRAM
#endif

// fxgen: write synthetic test signals to WAV files.
//
//   fxgen <dir>     writes pluck.wav, chords.wav, sine440.wav, impulse.wav,
//                   noise.wav
#include <cstdio>
#include <string>

#include "signals.h"
#include "wav.h"

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : ".";
  struct {
    const char* name;
    host::Audio audio;
  } files[] = {
      {"pluck.wav", host::Pluck(0.5f)},
      {"chords.wav", host::Chords(0.5f)},
      {"sine440.wav", host::Sine(440.0f, 0.4f, 3.0f)},
      {"impulse.wav", host::Impulse(2.0f)},
      {"noise.wav", host::Noise(0.25f, 3.0f)},
  };
  for (auto& f : files) {
    const std::string path = dir + "/" + f.name;
    host::WriteWav(path, f.audio, /*mono=*/true);
    std::printf("wrote %s\n", path.c_str());
  }
  return 0;
}

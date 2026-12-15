// Minimal WAV file reader/writer for the desktop tools. Not used on the pedal.
#pragma once
#include <string>
#include <vector>

namespace host {

struct Audio {
  float sample_rate = 48000.0f;
  std::vector<float> left, right;  // mono files fill both with the same data
  size_t frames() const { return left.size(); }
};

// Reads 16/24/32-bit PCM or 32-bit float WAV, mono or stereo.
// Throws std::runtime_error with a readable message on failure.
Audio ReadWav(const std::string& path);

// Writes a stereo (or mono if `mono` is true) 24-bit PCM WAV.
void WriteWav(const std::string& path, const Audio& audio, bool mono = false);

}  // namespace host

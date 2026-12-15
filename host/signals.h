// Synthetic test signals, so tests and listening sessions don't depend on
// recorded audio. "Pluck" is a Karplus-Strong string: crude, but it has a
// guitar-like attack and decay, which is what effects need to be judged on.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

#include "wav.h"

namespace host {

inline Audio Silence(float seconds, float sr = 48000.0f) {
  Audio a;
  a.sample_rate = sr;
  a.left.assign(size_t(seconds * sr), 0.0f);
  a.right = a.left;
  return a;
}

inline Audio Sine(float hz, float amp, float seconds, float sr = 48000.0f) {
  Audio a = Silence(seconds, sr);
  for (size_t i = 0; i < a.frames(); ++i)
    a.left[i] = a.right[i] = amp * std::sin(6.2831853f * hz * i / sr);
  return a;
}

inline Audio Impulse(float seconds, float sr = 48000.0f) {
  Audio a = Silence(seconds, sr);
  a.left[0] = a.right[0] = 1.0f;
  return a;
}

// Deterministic white noise (same every run, so tests are repeatable).
inline Audio Noise(float amp, float seconds, float sr = 48000.0f) {
  Audio a = Silence(seconds, sr);
  uint32_t s = 12345;
  for (size_t i = 0; i < a.frames(); ++i) {
    s = s * 1664525u + 1013904223u;
    a.left[i] = a.right[i] = amp * ((s >> 8) / 8388608.0f - 1.0f);
  }
  return a;
}

// A short riff of plucked notes (E2 power chord, then a few higher notes),
// normalised to `peak`. 0.5 is a reasonable stand-in for a hot pickup.
inline Audio Pluck(float peak = 0.5f, float sr = 48000.0f) {
  const float notes[] = {82.4f, 123.5f, 164.8f, 196.0f, 246.9f, 329.6f, 220.0f, 110.0f};
  const float note_len = 0.5f;
  Audio a = Silence(note_len * 8 + 1.5f, sr);
  uint32_t rng = 777;
  for (int n = 0; n < 8; ++n) {
    const size_t period = size_t(sr / notes[n]);
    std::vector<float> line(period);
    for (auto& v : line) {
      rng = rng * 1664525u + 1013904223u;
      v = (rng >> 8) / 8388608.0f - 1.0f;
    }
    const size_t start = size_t(n * note_len * sr);
    const size_t len = size_t((n == 7 ? 2.0f : note_len) * sr);
    size_t idx = 0;
    for (size_t i = 0; i < len && start + i < a.frames(); ++i) {
      const size_t next = (idx + 1) % period;
      const float out = line[idx];
      line[idx] = 0.996f * 0.5f * (line[idx] + line[next]);
      idx = next;
      a.left[start + i] += out;
    }
  }
  float max = 1e-9f;
  for (float v : a.left) max = std::fmax(max, std::fabs(v));
  for (size_t i = 0; i < a.frames(); ++i)
    a.right[i] = a.left[i] = a.left[i] * peak / max;
  return a;
}

// Strummed chords, for judging polyphonic effects (octavers, harmonisers):
// E5 power chord, open G, open D, open E minor, each strummed down with
// 15 ms between strings and left to ring for 2 s. Same Karplus-Strong
// strings as Pluck(), normalised to `peak`.
inline Audio Chords(float peak = 0.5f, float sr = 48000.0f) {
  const std::vector<std::vector<float>> chords = {
      {82.41f, 123.47f, 164.81f},                                  // E5
      {98.00f, 123.47f, 146.83f, 196.00f, 246.94f, 392.00f},       // G
      {146.83f, 220.00f, 293.66f, 369.99f},                        // D
      {82.41f, 123.47f, 164.81f, 196.00f, 246.94f, 329.63f},       // Em
  };
  const float chord_len = 2.0f, strum = 0.015f;
  Audio a = Silence(chord_len * chords.size() + 1.0f, sr);
  uint32_t rng = 4242;
  for (size_t c = 0; c < chords.size(); ++c) {
    for (size_t s = 0; s < chords[c].size(); ++s) {
      const size_t period = size_t(sr / chords[c][s]);
      std::vector<float> line(period);
      for (auto& v : line) {
        rng = rng * 1664525u + 1013904223u;
        v = (rng >> 8) / 8388608.0f - 1.0f;
      }
      const size_t start = size_t((c * chord_len + s * strum) * sr);
      const size_t len = size_t((chord_len - s * strum) * sr);
      size_t idx = 0;
      for (size_t i = 0; i < len && start + i < a.frames(); ++i) {
        const size_t next = (idx + 1) % period;
        const float out = line[idx];
        line[idx] = 0.998f * 0.5f * (line[idx] + line[next]);
        idx = next;
        a.left[start + i] += out;
      }
    }
  }
  float max = 1e-9f;
  for (float v : a.left) max = std::fmax(max, std::fabs(v));
  for (size_t i = 0; i < a.frames(); ++i)
    a.right[i] = a.left[i] = a.left[i] * peak / max;
  return a;
}

}  // namespace host

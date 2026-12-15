#include "wav.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace host {
namespace {

uint32_t U32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}
uint16_t U16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

void Put32(std::ofstream& f, uint32_t v) {
  const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16),
                        uint8_t(v >> 24)};
  f.write(reinterpret_cast<const char*>(b), 4);
}
void Put16(std::ofstream& f, uint16_t v) {
  const uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)};
  f.write(reinterpret_cast<const char*>(b), 2);
}

}  // namespace

Audio ReadWav(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + path);
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
  if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) ||
      std::memcmp(d.data() + 8, "WAVE", 4))
    throw std::runtime_error(path + " is not a WAV file");

  uint16_t format = 0, channels = 0, bits = 0;
  uint32_t rate = 0;
  const uint8_t* data = nullptr;
  size_t data_len = 0;
  for (size_t pos = 12; pos + 8 <= d.size();) {
    const uint32_t len = U32(&d[pos + 4]);
    const uint8_t* body = &d[pos + 8];
    if (pos + 8 + len > d.size()) break;
    if (!std::memcmp(&d[pos], "fmt ", 4) && len >= 16) {
      format = U16(body);
      channels = U16(body + 2);
      rate = U32(body + 4);
      bits = U16(body + 14);
      if (format == 0xFFFE && len >= 26) format = U16(body + 24);  // extensible
    } else if (!std::memcmp(&d[pos], "data", 4)) {
      data = body;
      data_len = len;
    }
    pos += 8 + len + (len & 1);
  }
  if (!data || !channels) throw std::runtime_error(path + ": missing fmt/data");
  if (channels > 2) throw std::runtime_error(path + ": only mono/stereo supported");
  const bool is_float = format == 3;
  if (!(format == 1 || is_float))
    throw std::runtime_error(path + ": unsupported WAV encoding");
  if (is_float && bits != 32) throw std::runtime_error(path + ": float must be 32-bit");
  if (!is_float && bits != 16 && bits != 24 && bits != 32)
    throw std::runtime_error(path + ": unsupported bit depth");

  const size_t bytes = bits / 8, frame = bytes * channels;
  const size_t frames = data_len / frame;
  Audio a;
  a.sample_rate = float(rate);
  a.left.resize(frames);
  a.right.resize(frames);
  for (size_t i = 0; i < frames; ++i) {
    for (uint16_t c = 0; c < channels; ++c) {
      const uint8_t* p = data + i * frame + c * bytes;
      float v;
      if (is_float) std::memcpy(&v, p, 4);
      else if (bits == 16) v = int16_t(U16(p)) / 32768.0f;
      else if (bits == 24) v = (int32_t(uint32_t(p[0] << 8 | p[1] << 16 | uint32_t(p[2]) << 24)) >> 8) / 8388608.0f;
      else v = int32_t(U32(p)) / 2147483648.0f;
      (c == 0 ? a.left : a.right)[i] = v;
    }
    if (channels == 1) a.right[i] = a.left[i];
  }
  return a;
}

void WriteWav(const std::string& path, const Audio& a, bool mono) {
  std::ofstream f(path, std::ios::binary);
  if (!f) throw std::runtime_error("cannot write " + path);
  const uint16_t ch = mono ? 1 : 2;
  const uint32_t rate = uint32_t(std::lround(a.sample_rate));
  const uint32_t data_len = uint32_t(a.frames() * ch * 3);
  f.write("RIFF", 4);
  Put32(f, 36 + data_len);
  f.write("WAVEfmt ", 8);
  Put32(f, 16);
  Put16(f, 1);  // PCM
  Put16(f, ch);
  Put32(f, rate);
  Put32(f, rate * ch * 3);
  Put16(f, uint16_t(ch * 3));
  Put16(f, 24);
  f.write("data", 4);
  Put32(f, data_len);
  for (size_t i = 0; i < a.frames(); ++i) {
    for (uint16_t c = 0; c < ch; ++c) {
      float v = (c == 0 ? a.left : a.right)[i];
      v = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);  // the codec clips too
      const int32_t s = int32_t(std::lround(v * 8388607.0f));
      const uint8_t b[3] = {uint8_t(s), uint8_t(s >> 8), uint8_t(s >> 16)};
      f.write(reinterpret_cast<const char*>(b), 3);
    }
  }
}

}  // namespace host

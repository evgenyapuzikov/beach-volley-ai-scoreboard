// SPDX-License-Identifier: MIT
#include "voice_core/pcm.hpp"

#include <algorithm>
#include <cmath>

namespace beachref::voice {

namespace {

constexpr double kPi = 3.14159265358979323846;

void put_u16(std::string& s, uint16_t v) {
  s.push_back(static_cast<char>(v & 0xFF));
  s.push_back(static_cast<char>((v >> 8) & 0xFF));
}

void put_u32(std::string& s, uint32_t v) {
  for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

int16_t clamp16(double v) {
  if (v > 32767.0) return 32767;
  if (v < -32768.0) return -32768;
  return static_cast<int16_t>(std::lround(v));
}

/// 0..1 envelope: linear fade in over `in` samples and out over `out`.
double envelope(std::size_t i, std::size_t n, std::size_t in, std::size_t out) {
  double e = 1.0;
  if (in > 0 && i < in) e = static_cast<double>(i) / static_cast<double>(in);
  if (out > 0 && i + out > n) e = std::min(e, static_cast<double>(n - i) / static_cast<double>(out));
  return e;
}

}  // namespace

std::string wav_file(const int16_t* samples, std::size_t count, uint32_t sample_rate, uint16_t channels) {
  const uint32_t data_bytes = static_cast<uint32_t>(count * 2);
  std::string s;
  s.reserve(44 + data_bytes);
  s += "RIFF";
  put_u32(s, 36 + data_bytes);
  s += "WAVE";
  s += "fmt ";
  put_u32(s, 16);  // PCM fmt chunk size
  put_u16(s, 1);   // PCM
  put_u16(s, channels);
  put_u32(s, sample_rate);
  put_u32(s, sample_rate * channels * 2u);           // byte rate
  put_u16(s, static_cast<uint16_t>(channels * 2u));  // block align
  put_u16(s, 16);                                     // bits per sample
  s += "data";
  put_u32(s, data_bytes);
  for (std::size_t i = 0; i < count; ++i) put_u16(s, static_cast<uint16_t>(samples[i]));
  return s;
}

std::vector<int16_t> referee_whistle(uint32_t sample_rate, uint32_t ms, int16_t peak) {
  const std::size_t n = static_cast<std::size_t>(sample_rate) * ms / 1000;
  std::vector<int16_t> out(n);
  const double rate = static_cast<double>(sample_rate);
  const std::size_t attack = sample_rate * 15 / 1000;
  const std::size_t release = sample_rate * 80 / 1000;
  double phase = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / rate;
    // The pea: ~30 Hz rattle in loudness (40..100 %) and a slight pitch wobble.
    const double rattle = std::sin(2 * kPi * 31.0 * t);
    const double hz = 3150.0 + 70.0 * rattle;
    phase += 2 * kPi * hz / rate;
    if (phase > 2 * kPi) phase -= 2 * kPi;
    const double amp = 0.7 + 0.3 * rattle;
    // A little second harmonic makes it sound less like a pure beep.
    const double v = std::sin(phase) + 0.18 * std::sin(2 * phase);
    out[i] = clamp16(v / 1.18 * amp * envelope(i, n, attack, release) * peak);
  }
  return out;
}

std::vector<int16_t> sine_tone(uint32_t sample_rate, double hz, uint32_t ms, int16_t peak) {
  const std::size_t n = static_cast<std::size_t>(sample_rate) * ms / 1000;
  const std::size_t fade = sample_rate / 100;
  std::vector<int16_t> out(n);
  for (std::size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / static_cast<double>(sample_rate);
    out[i] = clamp16(std::sin(2 * kPi * hz * t) * envelope(i, n, fade, fade) * peak);
  }
  return out;
}

std::vector<int16_t> mono_to_stereo(const std::vector<int16_t>& mono) {
  std::vector<int16_t> out(mono.size() * 2);
  for (std::size_t i = 0; i < mono.size(); ++i) out[2 * i] = out[2 * i + 1] = mono[i];
  return out;
}

std::vector<ChannelLevel> channel_levels(const int16_t* samples, std::size_t count, uint16_t channels) {
  std::vector<ChannelLevel> levels(channels);
  if (channels == 0) return levels;
  std::vector<double> sum(channels, 0.0);
  const std::size_t frames = count / channels;
  for (std::size_t f = 0; f < frames; ++f) {
    for (uint16_t c = 0; c < channels; ++c) {
      const int v = samples[f * channels + c];
      levels[c].peak = std::max(levels[c].peak, v < 0 ? -v : v);
      sum[c] += static_cast<double>(v) * v;
    }
  }
  if (frames > 0)
    for (uint16_t c = 0; c < channels; ++c) levels[c].rms = std::sqrt(sum[c] / static_cast<double>(frames));
  return levels;
}

namespace {

uint32_t le32(const std::string& s, std::size_t at) {
  return static_cast<uint32_t>(static_cast<uint8_t>(s[at])) | static_cast<uint32_t>(static_cast<uint8_t>(s[at + 1])) << 8 |
         static_cast<uint32_t>(static_cast<uint8_t>(s[at + 2])) << 16 |
         static_cast<uint32_t>(static_cast<uint8_t>(s[at + 3])) << 24;
}
uint16_t le16(const std::string& s, std::size_t at) {
  return static_cast<uint16_t>(static_cast<uint8_t>(s[at]) | static_cast<uint8_t>(s[at + 1]) << 8);
}

}  // namespace

bool parse_wav(const std::string& wav, std::vector<int16_t>* mono, uint32_t* sample_rate) {
  mono->clear();
  *sample_rate = 0;
  if (wav.size() < 12 || wav.compare(0, 4, "RIFF") != 0 || wav.compare(8, 4, "WAVE") != 0) return false;
  uint16_t channels = 0, bits = 0, format = 0;
  for (std::size_t at = 12; at + 8 <= wav.size();) {
    const std::string id = wav.substr(at, 4);
    const std::size_t size = le32(wav, at + 4);
    const std::size_t body = at + 8;
    const std::size_t avail = std::min(size, wav.size() - body);  // streamed WAVs may say 0xFFFFFFFF
    if (id == "fmt " && avail >= 16) {
      format = le16(wav, body);
      channels = le16(wav, body + 2);
      *sample_rate = le32(wav, body + 4);
      bits = le16(wav, body + 14);
    } else if (id == "data") {
      if (format != 1 || bits != 16 || channels == 0 || *sample_rate == 0) return false;
      const std::size_t frames = avail / (2u * channels);
      mono->resize(frames);
      for (std::size_t i = 0; i < frames; ++i) (*mono)[i] = static_cast<int16_t>(le16(wav, body + i * 2u * channels));
      return true;
    }
    at = body + avail + (avail & 1u);
  }
  return false;
}

std::vector<int16_t> resample(const int16_t* in, std::size_t count, uint32_t from_rate, uint32_t to_rate) {
  std::vector<int16_t> out;
  if (count == 0 || from_rate == 0 || to_rate == 0) return out;
  // Going down: a [1 2 1]/4 low-pass first, so little above the new Nyquist
  // folds back. Worked out per sample, not into a copy of the input (a 5 s
  // reply at 24 kHz would take 960 KB of doubles).
  const bool smooth = to_rate < from_rate && count > 2;
  const auto x = [&](std::size_t i) -> double {
    if (!smooth) return in[i];
    const double a = in[i == 0 ? 0 : i - 1], b = in[i], c = in[i + 1 < count ? i + 1 : i];
    return (a + 2 * b + c) / 4;
  };
  const std::size_t n = static_cast<std::size_t>(static_cast<uint64_t>(count) * to_rate / from_rate);
  out.resize(n);
  const double step = static_cast<double>(from_rate) / to_rate;
  for (std::size_t j = 0; j < n; ++j) {
    const double t = static_cast<double>(j) * step;
    const std::size_t i = static_cast<std::size_t>(t);
    const double f = t - static_cast<double>(i);
    const double v = i + 1 < count ? x(i) * (1 - f) + x(i + 1) * f : x(count - 1);
    out[j] = static_cast<int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
  }
  return out;
}

}  // namespace beachref::voice

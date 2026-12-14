// SPDX-License-Identifier: MIT
#include "voice_core/clip_pack.hpp"

#include <cstring>

namespace beachref::voice {

namespace {

constexpr std::size_t kHeader = 12;
constexpr std::size_t kEntry = ClipPack::kIdBytes + 8;

uint32_t u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

bool ClipPack::open(const uint8_t* data, std::size_t size, std::string* error) {
  auto fail = [&](const char* why) {
    if (error) *error = why;
    data_ = nullptr;
    count_ = 0;
    return false;
  };
  if (!data || size < kHeader || std::memcmp(data, "BRC1", 4) != 0) return fail("not a clip pack");
  const uint32_t count = u32(data + 4);
  if (u32(data + 8) == 0) return fail("no sample rate");
  if (count > (size - kHeader) / kEntry) return fail("truncated entry table");
  const std::size_t pcm_at = kHeader + count * kEntry;
  const std::size_t pcm_samples = (size - pcm_at) / 2;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* e = data + kHeader + i * kEntry;
    if (e[0] == 0 || e[kIdBytes - 1] != 0) return fail("bad clip id");
    const uint32_t off = u32(e + kIdBytes), n = u32(e + kIdBytes + 4);
    if (off > pcm_samples || n > pcm_samples - off) return fail("clip outside the pack");
  }
  data_ = data;
  count_ = count;
  rate_ = u32(data + 8);
  pcm_ = data + pcm_at;
  return true;
}

std::string ClipPack::id(std::size_t i) const {
  if (i >= count_) return {};
  const char* p = reinterpret_cast<const char*>(data_ + kHeader + i * kEntry);
  std::size_t n = 0;
  while (n < kIdBytes && p[n] != 0) ++n;
  return std::string(p, n);
}

bool ClipPack::find(const std::string& clip_id, Clip* out) const {
  if (clip_id.empty() || clip_id.size() >= kIdBytes) return false;
  for (std::size_t i = 0; i < count_; ++i) {
    const uint8_t* e = data_ + kHeader + i * kEntry;
    if (std::memcmp(e, clip_id.data(), clip_id.size()) != 0 || e[clip_id.size()] != 0) continue;
    out->pcm = pcm_ + static_cast<std::size_t>(u32(e + kIdBytes)) * 2;
    out->samples = u32(e + kIdBytes + 4);
    return true;
  }
  return false;
}

void ClipPack::copy_samples(const Clip& clip, std::size_t from, std::size_t n, int16_t* out) {
  const uint8_t* p = clip.pcm + from * 2;
  for (std::size_t i = 0; i < n; ++i, p += 2)
    out[i] = static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8)));
}

std::vector<std::string> ClipPack::missing(const std::vector<std::string>& wanted) const {
  std::vector<std::string> out;
  Clip c;
  for (const std::string& w : wanted)
    if (!find(w, &c)) out.push_back(w);
  return out;
}

}  // namespace beachref::voice

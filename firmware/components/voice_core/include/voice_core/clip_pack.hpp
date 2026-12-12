// SPDX-License-Identifier: MIT
//
// ClipPack — the board's pre-recorded clips (prompts/clips.json, WAVs in
// prompts/clips/) in one read-only blob, built by
// firmware/components/voice_agent/tools/pack_clips.py and embedded in the app.
//
// Format (little endian):
//   "BRC1"  u32 count  u32 sample_rate
//   count x { char id[24] (NUL padded)  u32 offset  u32 samples }   offsets in
//                                       samples from the start of the PCM block
//   PCM block: 16-bit mono samples
// The blob may sit at any address (no alignment assumed): samples are read
// byte-wise (copy_samples).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace beachref::voice {

class ClipPack {
 public:
  static constexpr std::size_t kIdBytes = 24;

  /// Checks the header and every entry against `size`; false with a reason.
  bool open(const uint8_t* data, std::size_t size, std::string* error);

  std::size_t count() const { return count_; }
  uint32_t sample_rate() const { return rate_; }
  std::string id(std::size_t i) const;

  struct Clip {
    const uint8_t* pcm = nullptr;  // little-endian int16, maybe unaligned
    std::size_t samples = 0;
  };
  /// False if there is no clip with this id.
  bool find(const std::string& id, Clip* out) const;
  /// Copies samples [from, from + n) of `clip` into `out` (host byte order).
  static void copy_samples(const Clip& clip, std::size_t from, std::size_t n, int16_t* out);

  /// Ids from `wanted` that the pack lacks.
  std::vector<std::string> missing(const std::vector<std::string>& wanted) const;

 private:
  const uint8_t* data_ = nullptr;
  std::size_t count_ = 0;
  uint32_t rate_ = 0;
  const uint8_t* pcm_ = nullptr;
};

}  // namespace beachref::voice

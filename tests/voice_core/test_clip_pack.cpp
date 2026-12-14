// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "voice_core/clip_pack.hpp"
#include "voice_core/local_commands.hpp"

using namespace beachref::voice;

namespace {

void put32(std::vector<uint8_t>& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

/// A pack the way pack_clips.py writes it.
std::vector<uint8_t> make_pack(const std::vector<std::pair<std::string, std::vector<int16_t>>>& clips) {
  std::vector<uint8_t> b = {'B', 'R', 'C', '1'};
  put32(b, static_cast<uint32_t>(clips.size()));
  put32(b, 16000);
  uint32_t off = 0;
  for (const auto& c : clips) {
    std::string id = c.first;
    id.resize(ClipPack::kIdBytes, '\0');
    b.insert(b.end(), id.begin(), id.end());
    put32(b, off);
    put32(b, static_cast<uint32_t>(c.second.size()));
    off += static_cast<uint32_t>(c.second.size());
  }
  for (const auto& c : clips)
    for (int16_t s : c.second) {
      b.push_back(static_cast<uint8_t>(static_cast<uint16_t>(s) & 0xFF));
      b.push_back(static_cast<uint8_t>(static_cast<uint16_t>(s) >> 8));
    }
  return b;
}

}  // namespace

TEST(ClipPack, FindsClipsAndCopiesSamples) {
  const auto blob = make_pack({{"n1", {1, -2, 300}}, {"set_point", {-32768, 32767}}});
  ClipPack p;
  std::string err;
  ASSERT_TRUE(p.open(blob.data(), blob.size(), &err)) << err;
  EXPECT_EQ(p.count(), 2u);
  EXPECT_EQ(p.sample_rate(), 16000u);
  EXPECT_EQ(p.id(1), "set_point");
  ClipPack::Clip c;
  ASSERT_TRUE(p.find("set_point", &c));
  ASSERT_EQ(c.samples, 2u);
  int16_t s[2];
  ClipPack::copy_samples(c, 0, 2, s);
  EXPECT_EQ(s[0], -32768);
  EXPECT_EQ(s[1], 32767);
  ASSERT_TRUE(p.find("n1", &c));
  ClipPack::copy_samples(c, 1, 2, s);
  EXPECT_EQ(s[0], -2);
  EXPECT_EQ(s[1], 300);
  EXPECT_FALSE(p.find("n", &c)) << "no prefix matches";
  EXPECT_FALSE(p.find("n10", &c));
  EXPECT_EQ(p.missing({"n1", "ace", "set_point"}), (std::vector<std::string>{"ace"}));
}

TEST(ClipPack, UnalignedBlob) {
  const auto blob = make_pack({{"a", {4660, -4660}}});
  std::vector<uint8_t> shifted(1, 0);
  shifted.insert(shifted.end(), blob.begin(), blob.end());
  ClipPack p;
  ASSERT_TRUE(p.open(shifted.data() + 1, blob.size(), nullptr));
  ClipPack::Clip c;
  ASSERT_TRUE(p.find("a", &c));
  int16_t s[2];
  ClipPack::copy_samples(c, 0, 2, s);
  EXPECT_EQ(s[0], 4660);
  EXPECT_EQ(s[1], -4660);
}

TEST(ClipPack, RejectsBrokenPacks) {
  ClipPack p;
  std::string err;
  EXPECT_FALSE(p.open(nullptr, 0, &err));
  auto blob = make_pack({{"a", {1, 2}}});
  blob[0] = 'X';
  EXPECT_FALSE(p.open(blob.data(), blob.size(), &err));
  EXPECT_EQ(err, "not a clip pack");
  blob = make_pack({{"a", {1, 2}}});
  EXPECT_FALSE(p.open(blob.data(), blob.size() - 2, &err)) << "last sample cut off";
  EXPECT_EQ(err, "clip outside the pack");
  blob = make_pack({{"a", {1}}});
  blob[4] = 200;  // count far beyond the table
  EXPECT_FALSE(p.open(blob.data(), blob.size(), &err));
  EXPECT_EQ(err, "truncated entry table");
  blob = make_pack({{"a", {1}}});
  blob[12] = 0;  // empty id
  EXPECT_FALSE(p.open(blob.data(), blob.size(), &err));
  EXPECT_EQ(err, "bad clip id");
  blob = make_pack({{"a", {1}}});
  blob[8] = blob[9] = blob[10] = blob[11] = 0;  // sample rate 0
  EXPECT_FALSE(p.open(blob.data(), blob.size(), &err));
  EXPECT_EQ(err, "no sample rate");
  EXPECT_EQ(p.count(), 0u);
}

#ifdef BEACHREF_CLIP_PACK
// The pack the firmware embeds (pack_clips.py over prompts/clips): every clip
// the board can say is in it.
TEST(ClipPack, RealPackHasEveryClip) {
  std::ifstream f(BEACHREF_CLIP_PACK, std::ios::binary);
  ASSERT_TRUE(f.good()) << BEACHREF_CLIP_PACK;
  const std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  ClipPack p;
  std::string err;
  ASSERT_TRUE(p.open(blob.data(), blob.size(), &err)) << err;
  EXPECT_EQ(p.sample_rate(), 16000u);
  std::vector<std::string> wanted = SpokenReply::vocabulary(999);
  wanted.push_back("whistle");
  EXPECT_EQ(p.missing(wanted), std::vector<std::string>{});
}
#endif

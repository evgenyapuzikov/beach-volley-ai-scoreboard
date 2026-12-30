// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "voice_core/clip_pack.hpp"
#include "voice_core/local_commands.hpp"
#include "voice_core/loudness.hpp"
#include "voice_core/pcm.hpp"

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

// pack_clips.py makes the clips loud (limiter): no clip is left much quieter
// than the others, and none goes over the peak.
TEST(ClipPack, RealPackIsLoud) {
  std::ifstream f(BEACHREF_CLIP_PACK, std::ios::binary);
  const std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  ClipPack p;
  ASSERT_TRUE(p.open(blob.data(), blob.size(), nullptr));
  std::vector<double> levels;
  for (std::size_t i = 0; i < p.count(); ++i) {
    const std::string id(p.id(i));
    ClipPack::Clip c;
    ASSERT_TRUE(p.find(id, &c));
    std::vector<int16_t> x(c.samples);
    ClipPack::copy_samples(c, 0, x.size(), x.data());
    int peak = 0;
    for (int16_t v : x) peak = std::max(peak, std::abs(static_cast<int>(v)));
    EXPECT_LE(peak, 30000) << id;
    EXPECT_GE(peak, 24000) << id;
    // Mean power of the 20 ms frames within 20 dB of the loudest one.
    constexpr std::size_t kFrame = 320;
    std::vector<double> power;
    for (std::size_t at = 0; at + kFrame <= x.size(); at += kFrame) {
      double sum = 0;
      for (std::size_t k = at; k < at + kFrame; ++k) sum += static_cast<double>(x[k]) * x[k];
      power.push_back(sum / kFrame);
    }
    ASSERT_FALSE(power.empty()) << id;
    const double top = *std::max_element(power.begin(), power.end());
    double sum = 0;
    int n = 0;
    for (double v : power)
      if (v >= top / 100) {
        sum += v;
        ++n;
      }
    levels.push_back(10 * std::log10(sum / n / (32768.0 * 32768.0)));
    EXPECT_GE(levels.back(), -17.0) << id;
  }
  std::sort(levels.begin(), levels.end());
  EXPECT_GE(levels[levels.size() / 2], -11.5) << "median speech level, dBFS";
}

// The board's make_loud (AI replies) does what pack_clips.py does (clips).
TEST(ClipPack, MakeLoudMatchesPackScript) {
  std::ifstream f(BEACHREF_CLIP_PACK, std::ios::binary);
  const std::vector<uint8_t> blob((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  ClipPack p;
  ASSERT_TRUE(p.open(blob.data(), blob.size(), nullptr));
  int compared = 0;
  for (std::size_t i = 0; i < p.count(); ++i) {
    const std::string id(p.id(i));
    if (id == "whistle" || id == "chime") continue;  // tones: peak only
    std::ifstream w(std::string(BEACHREF_PROMPTS_DIR) + "/clips/" + id + ".wav", std::ios::binary);
    const std::string wav((std::istreambuf_iterator<char>(w)), std::istreambuf_iterator<char>());
    std::vector<int16_t> x;
    uint32_t rate = 0;
    ASSERT_TRUE(parse_wav(wav, &x, &rate)) << id;
    ClipPack::Clip c;
    ASSERT_TRUE(p.find(id, &c));
    ASSERT_EQ(x.size(), c.samples) << id;
    std::vector<int16_t> packed(c.samples);
    ClipPack::copy_samples(c, 0, packed.size(), packed.data());
    make_loud(&x);
    double diff = 0, power = 0;
    for (std::size_t k = 0; k < x.size(); ++k) {
      diff += std::pow(static_cast<double>(x[k]) - packed[k], 2);
      power += std::pow(static_cast<double>(packed[k]), 2);
    }
    EXPECT_LT(diff, power * 0.001) << id << ": differs by more than -30 dB";
    ++compared;
  }
  EXPECT_GT(compared, 100);
}
#endif

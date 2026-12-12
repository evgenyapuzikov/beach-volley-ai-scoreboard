// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "voice_core/pcm.hpp"

using namespace beachref::voice;

namespace {

uint32_t u32_at(const std::string& s, std::size_t at) {
  uint32_t v = 0;
  for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<uint8_t>(s[at + static_cast<std::size_t>(i)]);
  return v;
}

uint16_t u16_at(const std::string& s, std::size_t at) {
  return static_cast<uint16_t>(static_cast<uint8_t>(s[at]) | (static_cast<uint8_t>(s[at + 1]) << 8));
}

}  // namespace

TEST(Pcm, WavHeaderAndData) {
  const int16_t samples[] = {1, -1, 32767, -32768, 0, 258};
  const std::string w = wav_file(samples, 6, 16000, 2);
  ASSERT_EQ(w.size(), 44u + 12u);
  EXPECT_EQ(w.substr(0, 4), "RIFF");
  EXPECT_EQ(u32_at(w, 4), 36u + 12u);
  EXPECT_EQ(w.substr(8, 8), "WAVEfmt ");
  EXPECT_EQ(u32_at(w, 16), 16u);
  EXPECT_EQ(u16_at(w, 20), 1u);       // PCM
  EXPECT_EQ(u16_at(w, 22), 2u);       // channels
  EXPECT_EQ(u32_at(w, 24), 16000u);   // sample rate
  EXPECT_EQ(u32_at(w, 28), 64000u);   // byte rate
  EXPECT_EQ(u16_at(w, 32), 4u);       // block align
  EXPECT_EQ(u16_at(w, 34), 16u);      // bits
  EXPECT_EQ(w.substr(36, 4), "data");
  EXPECT_EQ(u32_at(w, 40), 12u);
  EXPECT_EQ(static_cast<int16_t>(u16_at(w, 44)), 1);
  EXPECT_EQ(static_cast<int16_t>(u16_at(w, 46)), -1);
  EXPECT_EQ(static_cast<int16_t>(u16_at(w, 50)), -32768);
  EXPECT_EQ(u16_at(w, 54), 258u);
}

TEST(Pcm, WavEmpty) {
  const std::string w = wav_file(nullptr, 0, 16000, 1);
  ASSERT_EQ(w.size(), 44u);
  EXPECT_EQ(u32_at(w, 40), 0u);
}

TEST(Pcm, WhistleLengthLevelAndEdges) {
  const auto w = referee_whistle(16000, 700, 12000);
  ASSERT_EQ(w.size(), 11200u);
  const auto lv = channel_levels(w.data(), w.size(), 1);
  EXPECT_LE(lv[0].peak, 12000);
  EXPECT_GT(lv[0].peak, 9000);
  EXPECT_GT(lv[0].rms, 3000);
  // Soft edges: no click at either end.
  EXPECT_LT(std::abs(w.front()), 200);
  EXPECT_LT(std::abs(w.back()), 200);
}

TEST(Pcm, WhistleRattles) {
  // Loudness swings with the pea: 10 ms windows differ clearly.
  const auto w = referee_whistle(16000, 700, 12000);
  int lo = 1 << 30, hi = 0;
  for (std::size_t start = 1600; start + 160 < 9600; start += 160) {
    const auto lv = channel_levels(w.data() + start, 160, 1);
    lo = std::min(lo, lv[0].peak);
    hi = std::max(hi, lv[0].peak);
  }
  EXPECT_GT(hi - lo, 3000);
}

TEST(Pcm, SineTone) {
  const auto t = sine_tone(16000, 1000.0, 500, 8000);
  ASSERT_EQ(t.size(), 8000u);
  const auto lv = channel_levels(t.data() + 800, 6400, 1);
  EXPECT_NEAR(lv[0].peak, 8000, 10);
  EXPECT_NEAR(lv[0].rms, 8000 / 1.41421356, 60);
  EXPECT_EQ(t.front(), 0);
}

TEST(Pcm, MonoToStereoAndLevels) {
  const std::vector<int16_t> mono = {100, -300, 50};
  const auto st = mono_to_stereo(mono);
  ASSERT_EQ(st.size(), 6u);
  EXPECT_EQ(st[2], -300);
  EXPECT_EQ(st[3], -300);
  const int16_t mixed[] = {10, -1000, -20, 0, 30, 500};
  const auto lv = channel_levels(mixed, 6, 2);
  ASSERT_EQ(lv.size(), 2u);
  EXPECT_EQ(lv[0].peak, 30);
  EXPECT_EQ(lv[1].peak, 1000);
  EXPECT_NEAR(lv[0].rms, std::sqrt((100.0 + 400 + 900) / 3), 1e-9);
}

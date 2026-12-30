// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "voice_core/loudness.hpp"

using namespace beachref::voice;

namespace {

std::vector<int16_t> tone(std::size_t n, double amplitude, double hz) {
  std::vector<int16_t> x(n);
  for (std::size_t i = 0; i < n; ++i)
    x[i] = static_cast<int16_t>(amplitude * std::sin(6.283185307 * hz * static_cast<double>(i) / 16000.0));
  return x;
}

int peak_of(const std::vector<int16_t>& x) {
  int p = 0;
  for (int16_t v : x) p = std::max(p, std::abs(static_cast<int>(v)));
  return p;
}

}  // namespace

TEST(Loudness, OneLoudSyllableNoLongerKeepsTheRestQuiet) {
  auto x = tone(32000, 4000, 700);  // 17 dB below the burst: the level meter counts it as speech (20 dB)
  const auto burst = tone(800, 28000, 700);
  std::copy(burst.begin(), burst.end(), x.begin() + 8000);
  const std::vector<int16_t> rest_before(x.begin() + 20000, x.begin() + 28000);
  make_loud(&x);
  ASSERT_EQ(x.size(), 32000u);
  EXPECT_LE(peak_of(x), 30000);
  const std::vector<int16_t> rest(x.begin() + 20000, x.begin() + 28000);
  EXPECT_GT(speech_level_db(rest), speech_level_db(rest_before) + 9.0f);
}

TEST(Loudness, QuietSpeechComesUpToTheTarget) {
  auto x = tone(16000, 1500, 700);
  make_loud(&x);
  EXPECT_GE(speech_level_db(x), -10.5f);
  EXPECT_LE(peak_of(x), 30000);
  EXPECT_LT(std::abs(static_cast<int>(x.back())), 1500) << "faded out";
}

TEST(Loudness, LongReplyIsLoudToTheEnd) {
  auto x = tone(16000 * 12, 3000, 700);  // only the first 5 s are measured
  const auto burst = tone(800, 28000, 700);
  std::copy(burst.begin(), burst.end(), x.begin() + 16000 * 9);
  make_loud(&x);
  EXPECT_LE(peak_of(x), 30000);
  EXPECT_GE(speech_level_db(std::vector<int16_t>(x.begin(), x.begin() + 16000)), -10.5f);
  EXPECT_GE(speech_level_db(std::vector<int16_t>(x.end() - 16000, x.end())), -10.5f);
}

TEST(Loudness, SilenceAndTinyInputsAreSafe) {
  std::vector<int16_t> x;
  make_loud(&x);
  EXPECT_TRUE(x.empty());
  EXPECT_LT(speech_level_db(x), -80.0f);
  std::vector<int16_t> quiet(1000, 20);
  make_loud(&quiet);
  EXPECT_EQ(quiet, std::vector<int16_t>(1000, 20));
  for (std::size_t n : {1u, 5u, 31u, 32u, 33u, 319u, 321u}) {
    std::vector<int16_t> s(n, -32768);
    make_loud(&s);
    EXPECT_EQ(s.size(), n);
    EXPECT_LE(peak_of(s), 30000) << n;
  }
}

// SPDX-License-Identifier: MIT
#include "admin_core/board_chips.hpp"

#include <gtest/gtest.h>

using namespace beachref::admin::chips;

TEST(BoardChips, Shtc3CrcMatchesTheDatasheet) {
  const uint8_t beef[] = {0xBE, 0xEF};
  EXPECT_EQ(shtc3_crc(beef, 2), 0x92);
}

TEST(BoardChips, Shtc3Decode) {
  // T raw 0x6666 = 25.0 °C (-45 + 175 * 26214 / 65536), RH raw 0x8000 = 50 %.
  uint8_t raw[6] = {0x66, 0x66, 0, 0x80, 0x00, 0};
  raw[2] = shtc3_crc(raw, 2);
  raw[5] = shtc3_crc(raw + 3, 2);
  double t = 0, rh = 0;
  ASSERT_TRUE(shtc3_decode(raw, &t, &rh));
  EXPECT_NEAR(t, 25.0, 0.01);
  EXPECT_NEAR(rh, 50.0, 0.01);
  raw[5] ^= 1;  // a bit flipped on the bus
  t = rh = -1;
  EXPECT_FALSE(shtc3_decode(raw, &t, &rh));
  EXPECT_EQ(t, -1);  // untouched
}

TEST(BoardChips, RtcRoundTrip) {
  // 2026-12-13 16:05:09 UTC, a Sunday.
  const int64_t t = 1797177909;
  uint8_t regs[kRtcTimeBytes] = {};
  ASSERT_TRUE(rtc_encode(t, regs));
  const uint8_t expected[kRtcTimeBytes] = {0x09, 0x05, 0x16, 0x13, 0, 0x12, 0x26};
  for (std::size_t i = 0; i < kRtcTimeBytes; ++i) EXPECT_EQ(regs[i], expected[i]) << i;
  int64_t back = 0;
  ASSERT_TRUE(rtc_decode(regs, &back));
  EXPECT_EQ(back, t);
  // Leap day and the century's ends.
  for (int64_t u : {int64_t{951782400} /* 2000-02-29 */, int64_t{946684800}, int64_t{4102444799}}) {
    ASSERT_TRUE(rtc_encode(u, regs)) << u;
    ASSERT_TRUE(rtc_decode(regs, &back)) << u;
    EXPECT_EQ(back, u);
  }
  EXPECT_FALSE(rtc_encode(946684799, regs));   // 1999
  EXPECT_FALSE(rtc_encode(4102444800, regs));  // 2100
}

TEST(BoardChips, RtcRejectsLostOrBadTime) {
  uint8_t regs[kRtcTimeBytes] = {0x09, 0x05, 0x16, 0x13, 0, 0x12, 0x26};
  int64_t t = 0;
  ASSERT_TRUE(rtc_decode(regs, &t));
  regs[0] |= 0x80;  // oscillator stopped (no coin cell)
  EXPECT_FALSE(rtc_decode(regs, &t));
  regs[0] = 0x09;
  regs[3] = 0x31;
  regs[5] = 0x02;  // 31 February
  EXPECT_FALSE(rtc_decode(regs, &t));
  regs[3] = 0x1A;  // not BCD
  EXPECT_FALSE(rtc_decode(regs, &t));
}

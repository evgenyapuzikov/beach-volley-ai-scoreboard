// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "admin_core/log_ring.hpp"

using beachref::admin::LogRing;

TEST(LogRing, KeepsLinesInOrder) {
  std::vector<char> mem(256);
  LogRing ring(mem.data(), mem.size());
  EXPECT_EQ(ring.text(), "");
  ring.append("I (10) beachref: one\n");
  ring.append("W (20) web_admin: two\n");
  EXPECT_EQ(ring.text(), "I (10) beachref: one\nW (20) web_admin: two\n");
}

TEST(LogRing, DropsColourCodesAndCarriageReturns) {
  std::vector<char> mem(256);
  LogRing ring(mem.data(), mem.size());
  ring.append("\x1b[0;32mI (10) beachref: green\x1b[0m\r\n");
  EXPECT_EQ(ring.text(), "I (10) beachref: green\n");
}

TEST(LogRing, ACutColourCodeDoesNotSwallowTheNextLine) {
  std::vector<char> mem(256);
  LogRing ring(mem.data(), mem.size());
  ring.append("I (10) long line cut here\x1b[0");  // shortened in the middle of the reset code
  ring.append("...\n");
  ring.append("I (20) next\n");
  EXPECT_EQ(ring.text(), "I (10) long line cut here...\nI (20) next\n");
  ring.append("\x1b[01234567890123456789 not a colour code\n");  // gives up after 16 bytes
  EXPECT_NE(ring.text().find("not a colour code"), std::string::npos);
}

TEST(LogRing, WhenFullTheOldestLinesGoAndNoCutLineIsShown) {
  std::vector<char> mem(32);
  LogRing ring(mem.data(), mem.size());
  for (int i = 0; i < 10; ++i) ring.append("line " + std::to_string(i) + " xxxx\n");  // 12 bytes each
  const std::string t = ring.text();
  EXPECT_EQ(t, "line 8 xxxx\nline 9 xxxx\n");
}

TEST(LogRing, AppendAcrossCallsAndClear) {
  std::vector<char> mem(64);
  LogRing ring(mem.data(), mem.size());
  ring.append("par");
  ring.append("tial\n");
  EXPECT_EQ(ring.text(), "partial\n");
  ring.clear();
  EXPECT_EQ(ring.text(), "");
}

TEST(LogRing, NoBufferIsHarmless) {
  LogRing ring(nullptr, 100);
  ring.append("ignored\n");
  EXPECT_EQ(ring.text(), "");
}

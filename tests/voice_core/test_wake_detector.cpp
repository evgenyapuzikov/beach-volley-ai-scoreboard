// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "voice_core/wake_detector.hpp"

using beachref::voice::wake_feature_to_int8;
using beachref::voice::WakeDetector;
using beachref::voice::WakeModelSettings;

TEST(WakeFeature, MapsFrontendRangeOntoInt8) {
  EXPECT_EQ(wake_feature_to_int8(0), -128);
  EXPECT_EQ(wake_feature_to_int8(333), 0);    // 333 * 256 / 666 = 128
  EXPECT_EQ(wake_feature_to_int8(664), 127);  // just below full scale
  EXPECT_EQ(wake_feature_to_int8(5000), 127);  // clamped
  EXPECT_EQ(wake_feature_to_int8(3), -127);    // rounds to nearest
}

namespace {
WakeModelSettings settings(uint8_t cutoff, int window, int cooloff) {
  WakeModelSettings s;
  s.cutoff = cutoff;
  s.window = window;
  s.cooloff = cooloff;
  return s;
}
}  // namespace

TEST(WakeDetector, FiresWhenWindowAverageReachesCutoff) {
  WakeDetector d(settings(200, 3, 2));
  EXPECT_FALSE(d.push(0));
  EXPECT_FALSE(d.push(0));    // cooled off now
  EXPECT_FALSE(d.push(255));  // average 85
  EXPECT_FALSE(d.push(255));  // 170
  EXPECT_TRUE(d.push(255));   // 255
}

TEST(WakeDetector, OneLoudInferenceIsNotEnough) {
  WakeDetector d(settings(200, 5, 0));
  for (int i = 0; i < 10; ++i) EXPECT_FALSE(d.push(i == 5 ? 255 : 10));
}

TEST(WakeDetector, NoDetectionBeforeCoolOff) {
  WakeDetector d(settings(200, 2, 4));
  // Right after start the model may still be settling: high values only.
  for (int i = 0; i < 20; ++i) EXPECT_FALSE(d.push(255));
}

TEST(WakeDetector, FiresOncePerUtterance) {
  WakeDetector d(settings(200, 2, 3));
  for (int i = 0; i < 3; ++i) d.push(0);
  int detections = 0;
  for (int i = 0; i < 10; ++i) detections += d.push(250) ? 1 : 0;
  EXPECT_EQ(detections, 1);
  for (int i = 0; i < 3; ++i) d.push(0);  // quiet again
  d.push(250);
  EXPECT_TRUE(d.push(250));
}

TEST(WakeDetector, PeakAndReset) {
  WakeDetector d(settings(200, 2, 0));
  d.push(40);
  d.push(90);
  EXPECT_EQ(d.average(), 65);
  EXPECT_EQ(d.take_peak(), 90);
  EXPECT_EQ(d.take_peak(), 0);
  d.push(90);
  d.reset();
  EXPECT_EQ(d.average(), 0);
  EXPECT_EQ(d.take_peak(), 0);
}

TEST(WakeDetector, PeakIgnoresCoolOff) {
  WakeDetector d(settings(200, 2, 2));
  d.push(250);  // stale audio right after start
  EXPECT_EQ(d.take_peak(), 0);
  d.push(0);
  d.push(0);  // cooled off
  d.push(120);
  EXPECT_EQ(d.take_peak(), 120);
}

TEST(WakeDetector, DefaultsMatchModelManifest) {
  const WakeModelSettings s;
  EXPECT_EQ(s.cutoff, 247);  // 0.97 * 255
  EXPECT_EQ(s.window, 5);
}

// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "display_ui/thermal.hpp"

using namespace beachref::display;

TEST(Thermal, TargetCurve) {
  ThermalGovernor g;
  EXPECT_DOUBLE_EQ(g.target(20), 1.0);
  EXPECT_DOUBLE_EQ(g.target(55), 1.0);
  EXPECT_NEAR(g.target(58.5), 0.625, 1e-9);  // halfway to 25 %
  EXPECT_NEAR(g.target(62), 0.25, 1e-9);
  EXPECT_NEAR(g.target(63.5), 0.175, 1e-9);
  EXPECT_DOUBLE_EQ(g.target(65), 0.10);
  EXPECT_DOUBLE_EQ(g.target(90), 0.10);
}

TEST(Thermal, DimsAtOnceRecoversAfterHysteresis) {
  ThermalGovernor g;
  g.update(40);
  EXPECT_DOUBLE_EQ(g.scale(), 1.0);
  g.update(62);
  EXPECT_NEAR(g.scale(), 0.25, 1e-9);
  g.update(60);  // cooler, but not by 3 C: stays dimmed
  EXPECT_NEAR(g.scale(), 0.25, 1e-9);
  g.update(59);  // 59 + 3 = 62
  EXPECT_NEAR(g.scale(), 0.25, 1e-9);
  g.update(57);  // 57 + 3 = 60
  EXPECT_NEAR(g.scale(), g.target(60), 1e-9);
  g.update(52);
  EXPECT_DOUBLE_EQ(g.scale(), 1.0);
}

TEST(Thermal, OverheatedFlagWithHysteresis) {
  ThermalGovernor g;
  g.update(64.9);
  EXPECT_FALSE(g.overheated());
  g.update(65);
  EXPECT_TRUE(g.overheated());
  EXPECT_DOUBLE_EQ(g.scale(), 0.10);
  g.update(62.5);
  EXPECT_TRUE(g.overheated());
  g.update(61.9);
  EXPECT_FALSE(g.overheated());
}

TEST(Thermal, CustomLimits) {
  ThermalLimits l;
  l.dim_start_c = 45;
  l.low_c = 52;
  l.limit_c = 55;
  ThermalGovernor g(l);
  g.update(50);
  EXPECT_LT(g.scale(), 1.0);
  g.update(55);
  EXPECT_TRUE(g.overheated());
}

TEST(Thermal, EffectiveBrightness) {
  EXPECT_EQ(effective_brightness(100, 1.0, 128), 128);
  EXPECT_EQ(effective_brightness(40, 1.0, 255), 102);  // sunset 40 %
  EXPECT_EQ(effective_brightness(100, 0.25, 200), 50);
  EXPECT_EQ(effective_brightness(5, 0.10, 128), 1);    // never dark while on
  EXPECT_EQ(effective_brightness(0, 1.0, 128), 0);
  EXPECT_EQ(effective_brightness(150, 2.0, 999), 255); // clamped
}

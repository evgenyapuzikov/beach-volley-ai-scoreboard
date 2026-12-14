// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "display_ui/frame_tap.hpp"
#include "display_ui/renderer.hpp"

using namespace beachref::display;

namespace {

constexpr Rgb kRed{255, 0, 0};
constexpr Rgb kBlue{0, 0, 255};

std::size_t at(int x, int y) { return static_cast<std::size_t>((y * 64 + x) * 3); }

}  // namespace

TEST(FrameTap, NothingPublishedYetIsBlackWithSeqZero) {
  FrameTap tap;
  const FrameCopy f = tap.read(0);
  EXPECT_EQ(f.width, 64);
  EXPECT_EQ(f.height, 32);
  EXPECT_EQ(f.seq, 0u);
  ASSERT_EQ(f.rgb.size(), 64u * 32u * 3u);
  for (char c : f.rgb) EXPECT_EQ(c, '\0');
}

TEST(FrameTap, NotWantedUntilReadAndAgainAfterIdle) {
  FrameTap tap;
  EXPECT_FALSE(tap.wanted(0));
  tap.read(1000);
  EXPECT_TRUE(tap.wanted(1000));
  EXPECT_TRUE(tap.wanted(1000 + FrameTap::kIdleMs - 1));
  EXPECT_FALSE(tap.wanted(1000 + FrameTap::kIdleMs));
}

TEST(FrameTap, SeqGrowsOnlyWhenThePictureChanges) {
  FrameTap tap;
  MemoryCanvas c;
  c.set_pixel(3, 4, kRed);
  tap.publish(c);
  const uint32_t first = tap.read(0).seq;
  EXPECT_EQ(first, 1u);
  tap.publish(c);  // same picture
  EXPECT_EQ(tap.read(0).seq, first);
  c.set_pixel(3, 4, kBlue);
  tap.publish(c);
  const FrameCopy f = tap.read(0);
  EXPECT_EQ(f.seq, first + 1);
  EXPECT_EQ(static_cast<uint8_t>(f.rgb[at(3, 4) + 2]), 255);
  EXPECT_EQ(static_cast<uint8_t>(f.rgb[at(3, 4)]), 0);
}

TEST(FrameTap, WrongSizeIsIgnored) {
  FrameTap tap;
  MemoryCanvas small(8, 8);
  small.set_pixel(0, 0, kRed);
  tap.publish(small);
  EXPECT_EQ(tap.read(0).seq, 0u);
}

TEST(TeeCanvas, DrawsOnTheTargetAlwaysAndCopiesOnlyWhileWanted) {
  MemoryCanvas panel;
  FrameTap tap;
  TeeCanvas tee(panel, tap);

  tee.begin_frame(0);  // nobody watching
  EXPECT_FALSE(tee.mirroring());
  tee.clear();
  tee.set_pixel(1, 1, kRed);
  tee.present();
  EXPECT_EQ(panel.get(1, 1), kRed);
  EXPECT_EQ(panel.present_count(), 1);
  EXPECT_EQ(tap.read(100).seq, 0u);  // not copied; now wanted

  tee.begin_frame(200);
  EXPECT_TRUE(tee.mirroring());
  tee.clear();
  tee.fill_rect(10, 2, 3, 2, kBlue);
  tee.present();
  const FrameCopy f = tap.read(300);
  EXPECT_EQ(f.seq, 1u);
  EXPECT_EQ(static_cast<uint8_t>(f.rgb[at(11, 3) + 2]), 255);
  EXPECT_EQ(static_cast<uint8_t>(f.rgb[at(1, 1)]), 0);  // cleared this frame
  EXPECT_EQ(panel.get(11, 3), kBlue);
}

TEST(TeeCanvas, FreesTheCopyWhenNobodyWatchesAndStartsAgain) {
  MemoryCanvas panel;
  FrameTap tap;
  TeeCanvas tee(panel, tap);
  tap.read(0);
  tee.begin_frame(10);
  ASSERT_TRUE(tee.mirroring());
  tee.clear();
  tee.set_pixel(2, 2, kRed);
  tee.present();
  const uint32_t shown = tap.read(20).seq;
  EXPECT_EQ(static_cast<uint8_t>(tap.read(20).rgb[at(2, 2)]), 255);

  tee.begin_frame(20 + FrameTap::kIdleMs);  // idle: released
  EXPECT_FALSE(tee.mirroring());
  tee.clear();
  tee.set_pixel(2, 2, kRed);
  tee.present();  // drawn on the panel only
  EXPECT_EQ(panel.get(2, 2), kRed);
  FrameCopy f = tap.read(30 + FrameTap::kIdleMs);  // black, as a new picture; wanted again
  EXPECT_GT(f.seq, shown);
  ASSERT_EQ(f.rgb.size(), 64u * 32u * 3u);
  EXPECT_EQ(f.rgb[at(2, 2)], '\0');

  tee.begin_frame(40 + FrameTap::kIdleMs);  // watched again: a fresh copy
  ASSERT_TRUE(tee.mirroring());
  tee.clear();
  tee.set_pixel(2, 2, kRed);
  tee.present();
  f = tap.read(50 + FrameTap::kIdleMs);
  EXPECT_EQ(static_cast<uint8_t>(f.rgb[at(2, 2)]), 255);
}

TEST(TeeCanvas, CopyMatchesTheRenderedScoreboard) {
  MemoryCanvas panel;
  FrameTap tap;
  TeeCanvas tee(panel, tap);
  tap.read(0);
  tee.begin_frame(0);
  DisplayModel model;
  model.teams[0].score = 12;
  model.teams[0].color = Rgb{0, 160, 255};
  model.teams[1].score = 9;
  model.teams[1].color = Rgb{255, 32, 32};
  BannerDirector banners;
  render_frame(tee, model, banners, 0);
  EXPECT_EQ(tap.read(0).rgb, panel.to_rgb_bytes());
}

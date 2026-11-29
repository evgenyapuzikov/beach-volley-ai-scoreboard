// SPDX-License-Identifier: MIT
#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
namespace et = beachref::test;  // engine test helpers

namespace {

struct Rig {
  MatchEngine engine;
  BannerDirector director;
  uint64_t now = 100000;

  explicit Rig(const MatchConfig& c = et::make_config()) : engine(et::make_engine(c)) { sync(); }

  void sync() { director.update(make_display_model(engine), now); }
  void point(Team t, PointReason r = PointReason::Normal) {
    engine.add_point(t, r, now);
    sync();
  }
  void points(Team t, int n) {
    for (int i = 0; i < n; ++i) point(t);
  }
  /// Alternate points so the set stays close, ending exactly at a:b.
  void play_to(int a, int b) {
    et::play_to(engine, a, b);
    sync();
  }
  const Banner* at(uint64_t offset) const { return director.current(now + offset); }
};

std::vector<BannerKind> kinds(const BannerDirector& d) {
  std::vector<BannerKind> out;
  for (const Banner& b : d.queue()) out.push_back(b.kind);
  return out;
}

}  // namespace

TEST(Banners, TextsFitAndDurations) {
  for (BannerKind k : {BannerKind::SetWon, BannerKind::Switch, BannerKind::Timeout,
                       BannerKind::MatchPoint, BannerKind::SetPoint, BannerKind::Ace}) {
    EXPECT_LE(text_width(banner_text(k), TextStyle::Banner), 64) << banner_text(k);
    EXPECT_GE(banner_duration_ms(k), 3000u);
    EXPECT_LE(banner_duration_ms(k), 4000u);
  }
}

TEST(Banners, NoneAtStartOrForOrdinaryPoints) {
  Rig r;
  EXPECT_EQ(r.at(0), nullptr);
  r.point(Team::A);
  r.point(Team::B);
  EXPECT_EQ(r.at(0), nullptr);
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, SideSwitchShowsSwitchForFourSeconds) {
  Rig r;
  r.points(Team::A, 6);
  EXPECT_EQ(r.at(0), nullptr);
  r.point(Team::B);  // total 7
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
  ASSERT_NE(r.at(3999), nullptr);
  EXPECT_EQ(r.at(4000), nullptr);
}

TEST(Banners, SeveralEventsAreQueuedInPriorityOrder) {
  Rig r;
  r.play_to(20, 15);  // 35 total: switch due, A on set (= match) point
  EXPECT_EQ(kinds(r.director),
            (std::vector<BannerKind>{BannerKind::Switch, BannerKind::MatchPoint}));
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
  EXPECT_EQ(r.at(4000)->kind, BannerKind::MatchPoint);
  EXPECT_EQ(r.at(4000)->team, Team::A);
  EXPECT_EQ(r.at(6999)->kind, BannerKind::MatchPoint);
  EXPECT_EQ(r.at(7000), nullptr);
}

TEST(Banners, TechnicalTimeoutAndSwitchAt21) {
  Rig r;
  r.play_to(11, 10);
  EXPECT_EQ(kinds(r.director), (std::vector<BannerKind>{BannerKind::Switch, BannerKind::Timeout}));
}

TEST(Banners, SetPointInFirstSetOfBestOfThree) {
  Rig r(et::make_config({"A1"}, {"B1"}, 21, 3));
  r.play_to(17, 20);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::SetPoint);
  EXPECT_EQ(r.at(0)->team, Team::B);
  EXPECT_FALSE(r.at(0)->both_teams);
}

TEST(Banners, BothTeamsOnSetPointWithCap) {
  auto c = et::make_config();
  c.point_cap = 23;
  Rig r(c);
  r.play_to(22, 22);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::MatchPoint);
  EXPECT_TRUE(r.at(0)->both_teams);
}

TEST(Banners, AceUsesScoringTeam) {
  Rig r;
  r.point(Team::B);  // side-out, B serves
  r.point(Team::B, PointReason::Ace);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Ace);
  EXPECT_EQ(r.at(0)->team, Team::B);
}

TEST(Banners, SetWonThenScoreboard) {
  Rig r(et::make_config({"A1"}, {"B1"}, 21, 3));
  r.points(Team::A, 20);
  r.point(Team::A);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::SetWon);
  EXPECT_EQ(r.at(0)->team, Team::A);
  EXPECT_EQ(r.director.queue().size(), 1u);  // no switch/set-point noise on a won set
  EXPECT_EQ(r.at(3000), nullptr);
}

TEST(Banners, MatchWonShowsNoBanner) {
  Rig r;
  r.points(Team::A, 21);
  EXPECT_TRUE(r.engine.is_match_over());
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, NewPointReplacesQueue) {
  Rig r;
  r.points(Team::A, 7);
  ASSERT_EQ(r.at(0)->kind, BannerKind::Switch);
  r.now += 1000;
  r.point(Team::A);  // ordinary point, mid-banner
  EXPECT_EQ(r.at(0), nullptr);
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, UndoAndResetClearBanners) {
  Rig r;
  r.points(Team::A, 7);
  ASSERT_NE(r.at(0), nullptr);
  r.engine.undo_last_point();
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);

  r.points(Team::A, 1);  // back to 7: switch again
  ASSERT_NE(r.at(0), nullptr);
  r.engine.reset_match(r.now);
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);
}

TEST(Banners, SwapSidesDoesNotTriggerOrClear) {
  Rig r;
  r.points(Team::A, 7);
  r.engine.swap_sides();
  r.sync();
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
}

TEST(Banners, MissedUpdatesUseLatestPointOnly) {
  Rig r;
  et::add_points(r.engine, Team::A, 7);  // 7th point is a switch...
  r.engine.add_point(Team::A);           // ...but the 8th is not, and we sync only now
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);
}

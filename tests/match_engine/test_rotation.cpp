// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

TEST(Rotation, FirstServerIsFirstPlayerOfServingTeam) {
  auto e = make_engine(make_config());
  EXPECT_EQ(e.serving_team(), Team::A);
  EXPECT_EQ(e.current_server_index(), 0);
  EXPECT_EQ(e.current_server_name(), "Anna");
}

TEST(Rotation, ServerDoesNotChangeWhileServingTeamScores) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 5);
  EXPECT_EQ(e.serving_team(), Team::A);
  EXPECT_EQ(e.current_server_name(), "Anna");
}

TEST(Rotation, SideOutsCycleThroughBothRosters2v2) {
  auto e = make_engine(make_config());
  const char* expected[] = {"Boris", "Alex", "Bea", "Anna", "Boris", "Alex"};
  Team next = Team::B;
  for (const char* name : expected) {
    e.add_point(next);
    EXPECT_TRUE(e.milestones().side_out);
    EXPECT_EQ(e.serving_team(), next);
    EXPECT_EQ(e.current_server_name(), name);
    next = other(next);
  }
}

TEST(Rotation, RotationIgnoresPointsWonByServer) {
  auto e = make_engine(make_config());
  e.add_point(Team::B);  // side-out -> Boris
  add_points(e, Team::B, 4);
  EXPECT_EQ(e.current_server_name(), "Boris");
  e.add_point(Team::A);  // side-out -> Alex (A's 2nd server)
  EXPECT_EQ(e.current_server_name(), "Alex");
  e.add_point(Team::A);
  EXPECT_EQ(e.current_server_name(), "Alex");
  e.add_point(Team::B);  // -> Bea
  EXPECT_EQ(e.current_server_name(), "Bea");
}

TEST(Rotation, ThreeAndFourPlayerRostersWrapAround) {
  auto e = make_engine(make_config({"A1", "A2", "A3"}, {"B1", "B2", "B3", "B4"}));
  std::vector<std::string> seen;
  Team next = Team::B;
  for (int i = 0; i < 10; ++i) {
    e.add_point(next);
    seen.push_back(e.current_server_name());
    next = other(next);
  }
  const std::vector<std::string> expected = {"B1", "A2", "B2", "A3", "B3",
                                             "A1", "B4", "A2", "B1", "A3"};
  EXPECT_EQ(seen, expected);
}

TEST(Rotation, SetFirstServerAtZeroZero) {
  auto e = make_engine(make_config());
  ASSERT_EQ(e.set_first_server(Team::B, 1), Status::Ok);
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_name(), "Bea");
  e.add_point(Team::A);  // side-out: A has not served yet -> its starting server
  EXPECT_EQ(e.current_server_name(), "Anna");
  e.add_point(Team::B);  // B continues its order after Bea -> Boris
  EXPECT_EQ(e.current_server_name(), "Boris");
}

TEST(Rotation, SetStartingServerForReceivingTeam) {
  auto e = make_engine(make_config());
  ASSERT_EQ(e.set_starting_server(Team::B, 1), Status::Ok);
  EXPECT_EQ(e.current_server_name(), "Anna");
  e.add_point(Team::B);
  EXPECT_EQ(e.current_server_name(), "Bea");
  e.add_point(Team::A);
  e.add_point(Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");
}

TEST(Rotation, SetStartingServerForServingTeamTakesEffectImmediately) {
  auto e = make_engine(make_config());
  ASSERT_EQ(e.set_starting_server(Team::A, 1), Status::Ok);
  EXPECT_EQ(e.current_server_name(), "Alex");
}

TEST(Rotation, ServeChangesRejectedOnceSetHasStarted) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  EXPECT_EQ(e.set_first_server(Team::B), Status::InvalidState);
  EXPECT_EQ(e.set_starting_server(Team::B, 1), Status::InvalidState);
  EXPECT_EQ(e.serving_team(), Team::A);
}

TEST(Rotation, ServeChangesRejectOutOfRangePlayer) {
  auto e = make_engine(make_config());
  EXPECT_EQ(e.set_first_server(Team::B, 2), Status::InvalidArgument);
  EXPECT_EQ(e.set_first_server(Team::B, -1), Status::InvalidArgument);
  EXPECT_EQ(e.set_starting_server(Team::A, 5), Status::InvalidArgument);
  EXPECT_EQ(e.serving_team(), Team::A);
}

TEST(Rotation, EmptyRosterHasNoServerName) {
  auto e = make_engine(make_config({}, {}));
  EXPECT_EQ(e.current_server_index(), -1);
  EXPECT_EQ(e.current_server_name(), "");
  EXPECT_EQ(e.set_first_server(Team::B, 1), Status::InvalidArgument);
  EXPECT_EQ(e.set_first_server(Team::B, 0), Status::Ok);
  e.add_point(Team::A);
  e.add_point(Team::B);
  EXPECT_EQ(e.current_server_index(), -1);
}

TEST(Rotation, SingleServerRosterAlwaysSameServer) {
  auto e = make_engine(make_config({"Solo"}, {"Duo1", "Duo2"}));
  for (int i = 0; i < 4; ++i) {
    e.add_point(Team::B);
    e.add_point(Team::A);
    EXPECT_EQ(e.current_server_name(), "Solo");
  }
}

TEST(Rotation, NewSetResetsOrderAndAlternatesFirstServer) {
  auto e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3));
  // Move rotations away from the starting players during set 1.
  e.add_point(Team::B);  // Boris
  e.add_point(Team::A);  // Alex
  add_points(e, Team::A, 20);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  ASSERT_EQ(e.start_next_set(), Status::Ok);
  EXPECT_EQ(e.current_set(), 1);
  EXPECT_EQ(e.serving_team(), Team::B);  // A served first in set 1
  EXPECT_EQ(e.current_server_name(), "Boris");
  e.add_point(Team::A);
  EXPECT_EQ(e.current_server_name(), "Anna");
}

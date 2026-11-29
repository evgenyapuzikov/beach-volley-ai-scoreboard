// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

TEST(JsonValidatorSelfTest, AcceptsAndRejects) {
  EXPECT_TRUE(JsonValidator::valid(R"({"a":[1,-2,3.5,true,false,null,"x\"y"],"b":{}})"));
  EXPECT_FALSE(JsonValidator::valid(R"({"a":1,})"));
  EXPECT_FALSE(JsonValidator::valid(R"({"a" 1})"));
  EXPECT_FALSE(JsonValidator::valid("{\"a\":\"\n\"}"));
  EXPECT_FALSE(JsonValidator::valid("[1,2"));
}

TEST(Json, StateIsValidAndComplete) {
  auto e = make_engine(make_config());
  e.add_point(Team::A, PointReason::Ace);
  const std::string j = e.to_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("phase":"in_progress")"));
  EXPECT_TRUE(contains(j, R"("score":{"A":1,"B":0})"));
  EXPECT_TRUE(contains(j, R"("sets_won":{"A":0,"B":0})"));
  EXPECT_TRUE(contains(j, R"("serving":{"team":"A","player_index":0,"player":"Anna","serve_run":1})"));
  EXPECT_TRUE(contains(j, R"("name":"Team 1")"));
  EXPECT_TRUE(contains(j, R"("color":"#00A0FF")"));
  EXPECT_TRUE(contains(j, R"("players":["Anna","Alex"])"));
  EXPECT_TRUE(contains(j, R"("points_until_side_switch":6)"));
  EXPECT_TRUE(contains(j, R"("ace":true)"));
  EXPECT_TRUE(contains(j, R"("can_undo":true)"));
  EXPECT_TRUE(contains(j, R"("left_team":"A")"));
}

TEST(Json, StateValidAcrossWholeMatch) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  int i = 0;
  while (!e.is_match_over()) {
    e.add_point(i++ % 3 == 0 ? Team::B : Team::A);
    ASSERT_TRUE(JsonValidator::valid(e.to_json()));
    ASSERT_TRUE(JsonValidator::valid(e.status_json()));
    ASSERT_TRUE(JsonValidator::valid(e.summary_json()));
  }
}

TEST(Json, EscapesSpecialCharactersAndKeepsUtf8) {
  auto c = make_config({"Ki\"rill", "back\\slash"}, {"new\nline", "\xD0\x9E\xD0\xBB\xD1\x8F"});
  c.team_a.name = "Tab\tTeam";
  c.team_b.name = std::string("Ctl") + '\x01';
  auto e = make_engine(c);
  const std::string j = e.to_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("Ki\"rill")"));
  EXPECT_TRUE(contains(j, R"("back\\slash")"));
  EXPECT_TRUE(contains(j, R"("new\nline")"));
  EXPECT_TRUE(contains(j, R"("Tab\tTeam")"));
  EXPECT_TRUE(contains(j, R"("Ctl\u0001")"));
  EXPECT_TRUE(contains(j, "\"\xD0\x9E\xD0\xBB\xD1\x8F\""));  // "Оля" verbatim
}

TEST(Json, StatusForQueryTool) {
  auto e = make_engine(make_config());
  e.add_point(Team::B);
  const std::string j = e.status_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("teams":{"A":"Team 1","B":"Team 2"})"));
  EXPECT_TRUE(contains(j, R"("set_number":1)"));
  EXPECT_TRUE(contains(j, R"("score":{"A":0,"B":1})"));
  EXPECT_TRUE(contains(j, R"("player":"Boris")"));
  EXPECT_TRUE(contains(j, R"("points_until_side_switch":6)"));
  EXPECT_TRUE(contains(j, R"("winner":null)"));
}

TEST(Json, MilestoneTeamLists) {
  auto e = make_engine(make_config());
  play_to(e, 20, 18);
  const std::string j = e.to_json();
  EXPECT_TRUE(contains(j, R"("set_point":["A"])"));
  EXPECT_TRUE(contains(j, R"("match_point":["A"])"));
}

TEST(Json, SummaryAfterMatch) {
  auto e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3));
  ASSERT_EQ(e.start_match(make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3), 1000), Status::Ok);
  uint64_t t = 1000;
  // Set 1: A wins 21-0 with Anna serving 21 straight.
  for (int i = 0; i < 21; ++i) e.add_point(Team::A, i == 0 ? PointReason::Ace : PointReason::Normal, t += 10000);
  // Set 2: B serves first; B wins 21-0 with Boris serving.
  for (int i = 0; i < 21; ++i) e.add_point(Team::B, PointReason::Block, t += 10000);
  // Set 3: A serves first; A wins 15-0.
  for (int i = 0; i < 15; ++i) e.add_point(Team::A, PointReason::Normal, t += 10000);
  ASSERT_TRUE(e.is_match_over());

  const std::string j = e.summary_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("winner":"A")"));
  EXPECT_TRUE(contains(j, R"("sets_won":{"A":2,"B":1})"));
  EXPECT_TRUE(contains(j, R"("total_points":57)"));
  EXPECT_TRUE(contains(j, R"("start_ms":1000)"));
  EXPECT_TRUE(contains(j, R"("duration_ms":570000)"));
  EXPECT_TRUE(contains(j, "\"progression\":\"" + std::string(21, 'A') + "\""));
  EXPECT_TRUE(contains(j, "\"progression\":\"" + std::string(21, 'B') + "\""));
  EXPECT_TRUE(contains(j, R"("target":15)"));
  EXPECT_TRUE(contains(j, R"("longest_serve_run":{"team":"A","player_index":0,"player":"Anna","set_number":1,"length":21})"));
  EXPECT_TRUE(contains(j, R"({"team":"B","player_index":0,"player":"Boris","longest":21})"));
  EXPECT_TRUE(contains(j, R"({"team":"A","player_index":1,"player":"Alex","longest":0})"));
  EXPECT_TRUE(contains(j, R"("A":{"normal":35,"ace":1,"block":0,"out":0,"net":0})"));
  EXPECT_TRUE(contains(j, R"("B":{"normal":0,"ace":0,"block":21,"out":0,"net":0})"));
}

TEST(Json, SummaryServeRunsSplitBySideOuts) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 2);  // Anna 2
  e.add_point(Team::B);       // Boris
  add_points(e, Team::B, 3);  // Boris 3
  e.add_point(Team::A);       // Alex
  e.add_point(Team::B);       // Bea
  e.add_point(Team::A);       // Anna
  add_points(e, Team::A, 4);  // Anna 4 (new turn, longer than 2)
  const std::string j = e.summary_json();
  EXPECT_TRUE(contains(j, R"({"team":"A","player_index":0,"player":"Anna","longest":4})"));
  EXPECT_TRUE(contains(j, R"({"team":"B","player_index":0,"player":"Boris","longest":3})"));
  EXPECT_TRUE(contains(j, R"({"team":"B","player_index":1,"player":"Bea","longest":0})"));
  EXPECT_TRUE(contains(j, R"("winner":null)"));
}

TEST(Json, SummaryWithEmptyRosters) {
  auto e = make_engine(make_config({}, {}));
  add_points(e, Team::A, 3);
  const std::string j = e.summary_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"({"team":"A","player_index":-1,"player":"","longest":3})"));
}

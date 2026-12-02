// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"
#include "match_engine/player_registry.hpp"

using namespace beachref;
using namespace beachref::test;

// ---- Adding & lookup -------------------------------------------------------

TEST(PlayerRegistry, AddAssignsIncreasingIds) {
  PlayerRegistry r;
  uint32_t a = 0, b = 0;
  ASSERT_EQ(r.add("Kirill", &a), Status::Ok);
  ASSERT_EQ(r.add("Olga", &b), Status::Ok);
  EXPECT_EQ(a, 1u);
  EXPECT_EQ(b, 2u);
  EXPECT_EQ(r.size(), 2u);
  EXPECT_EQ(r.players()[0].name, "Kirill");
  EXPECT_EQ(r.players()[1].name, "Olga");
}

TEST(PlayerRegistry, AddIsIdempotentCaseAndWhitespaceInsensitive) {
  PlayerRegistry r;
  uint32_t first = 0, again = 0;
  r.add("Kirill", &first);
  ASSERT_EQ(r.add("  kIRILL \t", &again), Status::Ok);
  EXPECT_EQ(again, first);
  EXPECT_EQ(r.size(), 1u);
  EXPECT_EQ(r.players()[0].name, "Kirill");  // original spelling kept
}

TEST(PlayerRegistry, StoresTrimmedName) {
  PlayerRegistry r;
  r.add("  Anna  ");
  EXPECT_EQ(r.players()[0].name, "Anna");
}

TEST(PlayerRegistry, RejectsInvalidNames) {
  PlayerRegistry r;
  EXPECT_EQ(r.add(""), Status::InvalidArgument);
  EXPECT_EQ(r.add("   "), Status::InvalidArgument);
  EXPECT_EQ(r.add(std::string(33, 'x')), Status::InvalidArgument);
  EXPECT_EQ(r.add("bad\x01name"), Status::InvalidArgument);
  EXPECT_EQ(r.add(std::string(32, 'x')), Status::Ok);  // exactly at the limit
  EXPECT_EQ(r.size(), 1u);
}

TEST(PlayerRegistry, Utf8NamesStoredVerbatim) {
  PlayerRegistry r;
  const std::string olya = "\xD0\x9E\xD0\xBB\xD1\x8F";  // "Оля"
  ASSERT_EQ(r.add(olya), Status::Ok);
  ASSERT_NE(r.find(olya), nullptr);
  EXPECT_EQ(r.find(olya)->name, olya);
  // Case folding is ASCII-only: lower-case Cyrillic is a different name.
  EXPECT_EQ(r.find("\xD0\xBE\xD0\xBB\xD1\x8F"), nullptr);
}

TEST(PlayerRegistry, CapacityLimit) {
  PlayerRegistry r;
  for (std::size_t i = 0; i < PlayerRegistry::kMaxPlayers; ++i)
    ASSERT_EQ(r.add("P" + std::to_string(i)), Status::Ok);
  EXPECT_EQ(r.add("One too many"), Status::CapacityExceeded);
  EXPECT_EQ(r.add("p0"), Status::Ok);  // existing name still resolves when full
  EXPECT_EQ(r.size(), PlayerRegistry::kMaxPlayers);
}

TEST(PlayerRegistry, FindAndGet) {
  PlayerRegistry r;
  uint32_t id = 0;
  r.add("Max", &id);
  ASSERT_NE(r.find("max"), nullptr);
  EXPECT_EQ(r.find("max")->id, id);
  ASSERT_NE(r.get(id), nullptr);
  EXPECT_EQ(r.get(id)->name, "Max");
  EXPECT_EQ(r.find("Maxim"), nullptr);
  EXPECT_EQ(r.get(999), nullptr);
}

// ---- Rename / remove -------------------------------------------------------

TEST(PlayerRegistry, Rename) {
  PlayerRegistry r;
  uint32_t a = 0, b = 0;
  r.add("kirill", &a);
  r.add("Olga", &b);
  EXPECT_EQ(r.rename(a, "Kirill"), Status::Ok);  // case-only change allowed
  EXPECT_EQ(r.get(a)->name, "Kirill");
  EXPECT_EQ(r.rename(a, "OLGA"), Status::InvalidArgument);  // clash
  EXPECT_EQ(r.rename(a, ""), Status::InvalidArgument);
  EXPECT_EQ(r.rename(42, "Nobody"), Status::NotFound);
  EXPECT_EQ(r.rename(a, " Kir "), Status::Ok);
  EXPECT_EQ(r.get(a)->name, "Kir");
}

TEST(PlayerRegistry, RemoveAndIdsAreNeverReused) {
  PlayerRegistry r;
  uint32_t a = 0, b = 0, c = 0;
  r.add("A", &a);
  r.add("B", &b);
  EXPECT_EQ(r.remove(a), Status::Ok);
  EXPECT_EQ(r.remove(a), Status::NotFound);
  EXPECT_EQ(r.find("A"), nullptr);
  r.add("A", &c);
  EXPECT_GT(c, b);
  r.clear();
  EXPECT_EQ(r.size(), 0u);
  uint32_t d = 0;
  r.add("D", &d);
  EXPECT_GT(d, c);
}

// ---- Recording matches -----------------------------------------------------

TEST(PlayerRegistry, RecordFinishedMatch) {
  PlayerRegistry r;
  r.add("anna");  // known already, different case
  auto e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}));
  add_points(e, Team::B, 21);
  ASSERT_TRUE(e.is_match_over());
  ASSERT_EQ(r.record_match(e, 5000), Status::Ok);

  EXPECT_EQ(r.size(), 4u);
  const Player* anna = r.find("Anna");
  ASSERT_NE(anna, nullptr);
  EXPECT_EQ(anna->name, "anna");  // matched, not duplicated
  EXPECT_EQ(anna->matches_played, 1u);
  EXPECT_EQ(anna->matches_won, 0u);
  EXPECT_EQ(anna->last_played_ms, 5000u);
  EXPECT_EQ(r.find("Boris")->matches_won, 1u);
  EXPECT_EQ(r.find("Bea")->matches_won, 1u);
  EXPECT_EQ(r.find("Alex")->matches_won, 0u);

  // A second match accumulates.
  auto e2 = make_engine(make_config({"Bea"}, {"Anna"}));
  add_points(e2, Team::A, 21);
  r.record_match(e2, 9000);
  EXPECT_EQ(r.find("Bea")->matches_played, 2u);
  EXPECT_EQ(r.find("Bea")->matches_won, 2u);
  EXPECT_EQ(r.find("Anna")->matches_played, 2u);
  EXPECT_EQ(r.find("Anna")->last_played_ms, 9000u);
}

TEST(PlayerRegistry, UnrecordTakesBackAWinUndone) {
  PlayerRegistry r;
  auto e = make_engine(make_config({"Anna", "Anna"}, {"Boris"}));  // a name twice counts once
  add_points(e, Team::B, 21);
  r.record_match(e, 5000);
  ASSERT_EQ(r.find("Boris")->matches_won, 1u);
  // The winning point is undone, then the other team comes back and wins.
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  r.unrecord_match(e, Team::B);
  EXPECT_EQ(r.find("Boris")->matches_played, 0u);
  EXPECT_EQ(r.find("Boris")->matches_won, 0u);
  EXPECT_EQ(r.find("Anna")->matches_played, 0u);
  EXPECT_EQ(r.size(), 2u);  // names stay
  add_points(e, Team::A, 22);  // 22-20
  ASSERT_TRUE(e.is_match_over());
  r.record_match(e, 6000);
  EXPECT_EQ(r.find("Anna")->matches_played, 1u);
  EXPECT_EQ(r.find("Anna")->matches_won, 1u);
  EXPECT_EQ(r.find("Boris")->matches_played, 1u);
  EXPECT_EQ(r.find("Boris")->matches_won, 0u);
  // Never below zero; unknown names are ignored.
  r.unrecord_match(make_engine(make_config({"Zed"}, {"Boris"})), Team::B);
  r.unrecord_match(make_engine(make_config({"Zed"}, {"Boris"})), Team::B);
  EXPECT_EQ(r.find("Boris")->matches_played, 0u);
  EXPECT_EQ(r.find("Boris")->matches_won, 0u);
  EXPECT_EQ(r.find("Zed"), nullptr);
}

TEST(PlayerRegistry, RecordAbandonedMatchCountsPlayedOnly) {
  PlayerRegistry r;
  auto e = make_engine(make_config({"X"}, {"Y"}));
  add_points(e, Team::A, 5);
  r.record_match(e, 1);
  EXPECT_EQ(r.find("X")->matches_played, 1u);
  EXPECT_EQ(r.find("X")->matches_won, 0u);
}

TEST(PlayerRegistry, RecordCountsDuplicateNameOnce) {
  PlayerRegistry r;
  auto e = make_engine(make_config({"Sam", "sam"}, {"SAM"}));
  r.record_match(e, 1);
  EXPECT_EQ(r.size(), 1u);
  EXPECT_EQ(r.find("Sam")->matches_played, 1u);
}

TEST(PlayerRegistry, RecordSkipsInvalidNamesButKeepsOthers) {
  PlayerRegistry r;
  auto e = make_engine(make_config({std::string(40, 'z'), "Ok"}, {""}));
  EXPECT_EQ(r.record_match(e, 1), Status::InvalidArgument);
  EXPECT_EQ(r.size(), 1u);
  EXPECT_EQ(r.find("Ok")->matches_played, 1u);
}

TEST(PlayerRegistry, RecordWithEmptyRostersIsNoop) {
  PlayerRegistry r;
  MatchEngine e;
  EXPECT_EQ(r.record_match(e, 1), Status::Ok);
  EXPECT_EQ(r.size(), 0u);
}

// ---- Persistence -----------------------------------------------------------

TEST(PlayerRegistry, JsonRoundTrip) {
  PlayerRegistry r;
  uint32_t gone = 0;
  r.add("Gone", &gone);
  r.add("Ki\"rill");
  r.add("\xD0\x9E\xD0\xBB\xD1\x8F");
  auto e = make_engine(make_config({"Ki\"rill"}, {"Max"}));
  add_points(e, Team::A, 21);
  r.record_match(e, 123456789012ull);
  r.remove(gone);

  const std::string j = r.to_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("version":1)"));

  PlayerRegistry loaded;
  std::string err;
  ASSERT_EQ(loaded.from_json(j, &err), Status::Ok) << err;
  EXPECT_EQ(loaded.to_json(), j);
  ASSERT_EQ(loaded.size(), 3u);
  EXPECT_EQ(loaded.find("ki\"rill")->matches_won, 1u);
  EXPECT_EQ(loaded.find("Max")->last_played_ms, 123456789012ull);

  // The removed id must not be handed out again after a reload.
  uint32_t fresh = 0;
  loaded.add("Fresh", &fresh);
  EXPECT_GT(fresh, r.players().back().id);
  EXPECT_NE(fresh, gone);
}

TEST(PlayerRegistry, FromJsonAcceptsEscapesAndMissingOptionalFields) {
  PlayerRegistry r;
  std::string err;
  ASSERT_EQ(r.from_json(R"({"version":1,"players":[
              {"id":7,"name":"Оля","future_field":[1,2]},
              {"id":3,"name":"  Max "}]})", &err),
            Status::Ok) << err;
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r.get(7)->name, "\xD0\x9E\xD0\xBB\xD1\x8F");
  EXPECT_EQ(r.get(7)->matches_played, 0u);
  EXPECT_EQ(r.get(3)->name, "Max");
  uint32_t id = 0;
  r.add("New", &id);
  EXPECT_EQ(id, 8u);  // max id + 1 when next_id is absent
}

TEST(PlayerRegistry, FromJsonRejectsBadInputAndKeepsCurrentData) {
  PlayerRegistry r;
  r.add("Keep");
  const std::string before = r.to_json();
  const char* bad[] = {
      "not json",
      "[]",
      R"({"players":[]})",                                          // no version
      R"({"version":2,"players":[]})",                              // future version
      R"({"version":1})",                                           // no players
      R"({"version":1,"players":[{"name":"A"}]})",                  // no id
      R"({"version":1,"players":[{"id":0,"name":"A"}]})",           // id 0
      R"({"version":1,"players":[{"id":4294967296,"name":"A"}]})",  // > uint32
      R"({"version":1,"players":[{"id":1,"name":"A"},{"id":1,"name":"B"}]})",
      R"({"version":1,"players":[{"id":1,"name":"A"},{"id":2,"name":"a"}]})",
      R"({"version":1,"players":[{"id":1}]})",
      R"({"version":1,"players":[{"id":1,"name":""}]})",
      R"({"version":1,"players":[{"id":1,"name":"A","matches_played":-1}]})",
      R"({"version":1,"players":[{"id":1,"name":"A","matches_won":1.5}]})",
      R"({"version":1,"next_id":"x","players":[]})",
      R"({"version":1,"players":[1]})",
  };
  for (const char* j : bad) {
    std::string err;
    EXPECT_EQ(r.from_json(j, &err), Status::InvalidArgument) << j;
    EXPECT_FALSE(err.empty()) << j;
    EXPECT_EQ(r.to_json(), before) << j;
  }
}

TEST(PlayerRegistry, FromJsonRejectsTooManyPlayers) {
  std::string j = R"({"version":1,"players":[)";
  for (std::size_t i = 1; i <= PlayerRegistry::kMaxPlayers + 1; ++i) {
    if (i > 1) j += ',';
    j += R"({"id":)" + std::to_string(i) + R"(,"name":"P)" + std::to_string(i) + R"("})";
  }
  j += "]}";
  PlayerRegistry r;
  EXPECT_EQ(r.from_json(j), Status::InvalidArgument);
  EXPECT_EQ(r.size(), 0u);
}

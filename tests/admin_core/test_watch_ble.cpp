// SPDX-License-Identifier: MIT
// Bluetooth LE watch link: frame codec (docs/watch_ble.md).
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "admin_core/watch_ble.hpp"

using namespace beachref::admin::ble;

namespace {

bool decode(const std::vector<uint8_t>& bytes, Intent* out) { return decode_intent(bytes.data(), bytes.size(), out); }

}  // namespace

TEST(WatchBle, DecodesIntents) {
  Intent in;
  ASSERT_TRUE(decode({kPoint, 0x2A, 0x01, 2}, &in));
  EXPECT_EQ(in.op, kPoint);
  EXPECT_EQ(in.seq, 0x012A);
  EXPECT_EQ(in.team, 2);
  ASSERT_TRUE(decode({kTimer, 5, 0, 0, 0xB4, 0x00}, &in));
  EXPECT_EQ(in.seconds, 180);
  ASSERT_TRUE(decode({kSettings, 6, 0, 1, 15, kKeep, 5, kPlayersKeep}, &in));
  EXPECT_EQ(in.win_points, 15);
  EXPECT_EQ(in.side_switch, 5);
  ASSERT_TRUE(decode({kHello, 0, 0, 1, 1, 2, 3, 4, 5, 6, 7, 8}, &in));
  EXPECT_EQ(watch_id_hex(in.watch_id), "0102030405060708");
  ASSERT_TRUE(decode({kHello, 0xFF, 0xFF, 1, 1, 2, 3, 4, 5, 6, 7, 8}, &in));
  EXPECT_EQ(in.seq, 0xFFFF);
  ASSERT_TRUE(decode({kSync, 0, 0, 0}, &in));  // sync needs no seq
}

TEST(WatchBle, RejectsBadFrames) {
  Intent in;
  EXPECT_FALSE(decode({kPoint, 1, 0}, &in));                 // too short
  EXPECT_FALSE(decode({kPoint, 1, 0, 0}, &in));              // point without a team
  EXPECT_FALSE(decode({kUndo, 0, 0, 0}, &in));               // seq 0
  EXPECT_FALSE(decode({0x7F, 1, 0, 0}, &in));                // unknown op
  EXPECT_FALSE(decode({kTimeout, 1, 0, 3}, &in));            // team 3
  EXPECT_FALSE(decode({kTimer, 1, 0, 0}, &in));              // no seconds
  EXPECT_FALSE(decode({kHello, 0, 0, 1, 1, 2, 3}, &in));     // short watch id
  EXPECT_FALSE(decode({kHello, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8}, &in));  // bad protocol version
  EXPECT_FALSE(decode({kHello, 0, 0, 2, 1, 2, 3, 4, 5, 6, 7, 8}, &in));  // future protocol version
  EXPECT_FALSE(decode(std::vector<uint8_t>(21, kSync), &in));  // longer than 20
  EXPECT_FALSE(decode_intent(nullptr, 4, &in));
}

TEST(WatchBle, MapsIntentsToWatchRequests) {
  Intent in;
  ASSERT_TRUE(decode({kPoint, 7, 0, 1}, &in));
  EXPECT_EQ(watch_request(in, "ble-ab", 70007), R"({"v":1,"id":"ble-ab","seq":70007,"do":"point","team":"A"})");
  ASSERT_TRUE(decode({kTimer, 8, 0, 0, 60, 0}, &in));
  EXPECT_EQ(watch_request(in, "w", 8), R"({"v":1,"id":"w","seq":8,"do":"timer","seconds":60})");
  ASSERT_TRUE(decode({kSettings, 9, 0, 2, kKeep, 3, kSwitchStandard, 0}, &in));
  EXPECT_EQ(watch_request(in, "w", 9),
            R"({"v":1,"id":"w","seq":9,"do":"settings","team":"B","best_of_sets":3,"side_switch_interval":-1,"players_per_team":0})");
  ASSERT_TRUE(decode({kSettings, 10, 0, 0, kKeep, kKeep, kSwitchAtFlag | 6, kPlayersKeep}, &in));
  EXPECT_EQ(watch_request(in, "w", 10), R"({"v":1,"id":"w","seq":10,"do":"settings","side_switch_at":6})");
  ASSERT_TRUE(decode({kSync, 0, 0, 0}, &in));
  EXPECT_EQ(watch_request(in, "w", 0), R"({"v":1,"id":"w","do":"sync"})");
  ASSERT_TRUE(decode({kPair, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8}, &in));
  EXPECT_EQ(watch_request(in, "w", 0), "");
}

TEST(WatchBle, EncodesTheStateFrame) {
  const std::string s =
      R"({"a":20,"b":18,"sa":1,"sb":0,"set":2,"to":21,"srv":"B","p":2,"left":"B","na":"Sharks","nb":"Gulls",)"
      R"("sp":"A","mp":"A","sw":true,"ta":1,"tb":0,"tl":25,"bt":null,"el":1312,"win":null,"bo":3,"si":-1,"pp":2})";
  const Frame f = encode_state(s, 0x1234, kOk, kNoError, 7);
  EXPECT_EQ(f[0], kStateFrameType);
  EXPECT_EQ(f[1], 20);
  EXPECT_EQ(f[2], 18);
  EXPECT_EQ(f[3], 0x10);                          // sets 1-0
  EXPECT_EQ(f[4], 2 | (1 << 3) | (1 << 5) | (1 << 6) | 0x80);  // set 2, best of 3, B serves, B left, switch
  EXPECT_EQ(f[5], 21);
  EXPECT_EQ(f[6], 2 | (2 << 3));                  // player 2, 2 per team, no winner
  EXPECT_EQ(f[7], 1 | (1 << 2) | (1 << 4));       // set point A, match point A, A took 1 timeout
  EXPECT_EQ(f[8], 255);                           // standard side switches
  EXPECT_EQ(f[9], 25);
  EXPECT_EQ(f[10] | (f[11] << 8), 0);             // no break
  EXPECT_EQ(f[12] | (f[13] << 8), 1312);
  EXPECT_EQ(f[14] | (f[15] << 8), 0x1234);
  EXPECT_EQ(f[16], kOk);
  EXPECT_EQ(f[18] | (f[19] << 8), 7);
  // Unknown match time, a winner, a break running.
  const Frame g = encode_state(R"({"a":21,"b":5,"win":"B","bt":180,"el":null,"si":0})", 0, kError, kMatchOver, 0);
  EXPECT_EQ(g[6] >> 6, 2);
  EXPECT_EQ(g[10] | (g[11] << 8), 180);
  EXPECT_EQ(g[12] | (g[13] << 8), 0xFFFF);
  EXPECT_EQ(g[8], 0);  // never switch
  EXPECT_EQ(encode_state(R"({"si":0,"sat":11})", 0, kOk, kNoError, 0)[8], kSwitchAtFlag | 11);  // once, at 11
  EXPECT_EQ(encode_state(R"({"si":-1,"sat":0})", 0, kOk, kNoError, 0)[8], 255);                // standard
  EXPECT_EQ(g[16], kError);
  EXPECT_EQ(g[17], kMatchOver);
}

TEST(WatchBle, EncodesInfoAndNames) {
  const Frame f = encode_info(4821, true, false, "Sharks United", "Gülls");
  EXPECT_EQ(f[0], kProtocolVersion);
  EXPECT_EQ(f[1] | (f[2] << 8), 4821);
  EXPECT_EQ(f[3], 1);
  EXPECT_EQ(std::string(reinterpret_cast<const char*>(&f[4]), 7), "Sharks ");  // cut to 7
  EXPECT_EQ(f[11], 0);
  EXPECT_EQ(f[12], 'G');
  EXPECT_EQ(f[13], '?');  // not ASCII
}

TEST(WatchBle, BoardNamesAndErrors) {
  EXPECT_EQ(board_name(482), "BR-0482");
  const uint8_t mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0x12, 0xD5};  // 0x12D5 = 4821
  EXPECT_EQ(board_code_from_mac(mac), 4821);
  EXPECT_EQ(error_code("match_over"), kMatchOver);
  EXPECT_EQ(error_code("nothing_to_undo"), kNothingToUndo);
  EXPECT_EQ(error_code("no timeouts left for Sharks in this set"), kNoTimeouts);
  EXPECT_EQ(error_code("the first server can only be chosen before the first point of a set"), kNotPossible);
  EXPECT_EQ(error_code(""), kNoError);
}

TEST(WatchBle, TournamentInfoAndNextGame) {
  const TournamentInfo t = tournament_info(R"({"a":0,"tg":"7/15","tq":true,"tp":"13|25"})");
  EXPECT_TRUE(t.on);
  EXPECT_TRUE(t.waiting);
  EXPECT_EQ(t.game, 7);
  EXPECT_EQ(t.total, 15);
  EXPECT_EQ(t.players, (std::array<uint8_t, 4>{1, 3, 2, 5}));
  EXPECT_FALSE(tournament_info(R"({"a":0,"tg":null})").on);

  const Frame f = encode_info(4821, false, true, "Irik+Kirill", "Misha+Volodya", t);
  EXPECT_EQ(f[3], 2 | 4 | 8);  // paired, tournament, waiting
  EXPECT_EQ(f[4], 7);
  EXPECT_EQ(f[5], 15);
  EXPECT_EQ(f[6], 0x13);
  EXPECT_EQ(f[7], 0x25);
  EXPECT_EQ(std::string(reinterpret_cast<const char*>(&f[8]), 5), "Irik+");  // cut to 5
  EXPECT_EQ(f[13], 0);
  EXPECT_EQ(std::string(reinterpret_cast<const char*>(&f[14]), 5), "Misha");
  EXPECT_EQ(f[19], 0);

  Intent in;
  ASSERT_TRUE(decode({kNextGame, 9, 0, 0}, &in));
  EXPECT_EQ(watch_request(in, "ble-1", 9), R"({"v":1,"id":"ble-1","seq":9,"do":"next_game"})");
}

// SPDX-License-Identifier: MIT
//
// Bluetooth LE watch link, frame codec (docs/watch_ble.md). Pure C++17:
// 20-byte frames in and out, mapped onto the HTTPS watch protocol
// (docs/watch_protocol.md) so AdminCore applies one set of rules. The NimBLE
// peripheral (component ble_watch, ESP-IDF only) just moves these bytes.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace beachref::admin::ble {

constexpr std::size_t kFrameSize = 20;
using Frame = std::array<uint8_t, kFrameSize>;

constexpr uint8_t kProtocolVersion = 1;
constexpr uint8_t kStateFrameType = 0x01;
constexpr std::size_t kWatchIdSize = 8;
constexpr std::size_t kNameChars = 7;  // per team in the Info frame
constexpr std::size_t kTournamentNameChars = 5;  // ... during a tournament

// GATT (docs/watch_ble.md, "GATT service").
constexpr const char* kServiceUuid = "c4365b71-24b5-488d-a8cb-335703b9f34a";
constexpr const char* kIntentUuid = "c4365b72-24b5-488d-a8cb-335703b9f34a";
constexpr const char* kStateUuid = "c4365b73-24b5-488d-a8cb-335703b9f34a";
constexpr const char* kInfoUuid = "c4365b74-24b5-488d-a8cb-335703b9f34a";

enum Op : uint8_t {
  kHello = 0x01,
  kPair = 0x02,
  kSync = 0x10,
  kPoint = 0x11,
  kUndo = 0x12,
  kTimeout = 0x13,
  kEndTimeout = 0x14,
  kTimer = 0x15,
  kStopTimer = 0x16,
  kNewMatch = 0x17,
  kSettings = 0x18,
  kNextGame = 0x19,  // tournament: start the waiting game (docs/tournament.md)
};

enum Result : uint8_t { kOk = 0, kDup = 1, kError = 2 };

enum ErrorCode : uint8_t {
  kNoError = 0,
  kMatchOver = 1,
  kNothingToUndo = 2,
  kNoTimeouts = 3,
  kNotPossible = 4,
  kNotPaired = 5,
  kBadFrame = 6,
  kPairingClosed = 7,
  kTooManyWatches = 8,
};

// Settings frame bytes meaning "leave unchanged" / "standard".
constexpr uint8_t kKeep = 0x00;           // win points, best of
constexpr uint8_t kSwitchKeep = 0xFE;     // side switch interval
constexpr uint8_t kSwitchStandard = 0xFF; // side switch interval: 7 / 5
constexpr uint8_t kSwitchAtFlag = 0x80;    // 0x80 | N (N 1..125): once per set, at team score N
constexpr uint8_t kPlayersKeep = 0xFF;    // players per team

struct Intent {
  uint8_t op = 0;
  uint16_t seq = 0;
  uint8_t team = 0;  // 0 none, 1 A, 2 B (HELLO: protocol version)
  std::array<uint8_t, kWatchIdSize> watch_id{};  // HELLO / PAIR
  uint16_t seconds = 0;                          // timer
  uint8_t win_points = kKeep, best_of = kKeep, side_switch = kSwitchKeep, players = kPlayersKeep;
};

/// Parses an Intent write. False for a frame that is too short, too long,
/// has an unknown op, a bad team, or a missing seq.
bool decode_intent(const uint8_t* data, std::size_t len, Intent* out);

/// The watch id as 16 lower-case hex digits; the protocol id is "ble-" + it.
std::string watch_id_hex(const std::array<uint8_t, kWatchIdSize>& id);

/// The body of the equivalent POST /watch request (docs/watch_protocol.md),
/// with a 32-bit `seq` (AdminCore widens the 16-bit one). `standard_switch`
/// is the board's standard side-switch interval now (7 or 5), used for
/// kSwitchStandard. "" for HELLO / PAIR (no /watch equivalent).
std::string watch_request(const Intent& intent, const std::string& protocol_id, uint32_t seq,
                          int standard_switch);

/// The State frame from the compact state `s` (JSON object text, as in a
/// /watch reply), the ack for this connection and the change counter.
Frame encode_state(const std::string& s_json, uint16_t ack, Result result, ErrorCode error, uint16_t counter);

/// Tournament fields of the Info frame (docs/watch_ble.md, docs/tournament.md).
struct TournamentInfo {
  bool on = false;       // a tournament is on the board
  bool waiting = false;  // the next game waits for "next game" (tq)
  uint8_t game = 0;      // game number and total (tg "7/15")
  uint8_t total = 0;
  std::array<uint8_t, 4> players{};  // tp: team A's two player numbers, then team B's (0 = none)
};

/// The Info frame. Names are cut to 7 ASCII characters (others become '?'),
/// or to 5 during a tournament (bytes 4-7 then hold the tournament fields).
Frame encode_info(uint16_t board_code, bool pairing_open, bool paired, const std::string& name_a,
                  const std::string& name_b, const TournamentInfo& tournament = {});

/// The Info frame's tournament fields from the compact state (`tg`, `tq`,
/// `tp`).
TournamentInfo tournament_info(const std::string& s_json);

/// Error code for a /watch reply's "error" text.
ErrorCode error_code(const std::string& error_text);

/// "BR-0482" (four digits, zero-padded).
std::string board_name(uint16_t board_code);

/// Board code from the Bluetooth address: low 16 bits modulo 10000.
uint16_t board_code_from_mac(const uint8_t mac[6]);

}  // namespace beachref::admin::ble

// SPDX-License-Identifier: MIT
#include "admin_core/watch_ble.hpp"

#include <cstdlib>

#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::admin::ble {

using json::JsonValue;
using json::JsonWriter;

namespace {

/// Integer of a JSON number, or `fallback` (null, missing, not a number).
long int_of(const JsonValue* v, long fallback) {
  if (!v || !v->is(JsonValue::Type::Number)) return fallback;
  char* end = nullptr;
  const long n = std::strtol(v->text.c_str(), &end, 10);
  return (end && *end == '\0') ? n : fallback;
}

uint8_t clamp_u8(long v, long hi = 255) {
  return static_cast<uint8_t>(v < 0 ? 0 : (v > hi ? hi : v));
}

uint16_t clamp_u16(long v) {
  return static_cast<uint16_t>(v < 0 ? 0 : (v > 0xFFFF ? 0xFFFF : v));
}

void put_u16(Frame* f, std::size_t at, uint16_t v) {
  (*f)[at] = static_cast<uint8_t>(v & 0xFF);
  (*f)[at + 1] = static_cast<uint8_t>(v >> 8);
}

uint16_t get_u16(const uint8_t* d, std::size_t at) {
  return static_cast<uint16_t>(d[at] | (d[at + 1] << 8));
}

/// "A" -> 0, "B" -> 1 (anything else: 0).
uint8_t team_bit(const JsonValue* v) {
  return (v && v->is(JsonValue::Type::String) && v->text == "B") ? 1 : 0;
}

/// "A" / "B" / "AB" / null -> bit 0 = A, bit 1 = B.
uint8_t team_bits(const JsonValue* v) {
  if (!v || !v->is(JsonValue::Type::String)) return 0;
  uint8_t bits = 0;
  if (v->text.find('A') != std::string::npos) bits |= 1;
  if (v->text.find('B') != std::string::npos) bits |= 2;
  return bits;
}

const char* team_name(uint8_t team) { return team == 1 ? "A" : "B"; }

}  // namespace

bool decode_intent(const uint8_t* data, std::size_t len, Intent* out) {
  if (!data || !out || len < 4 || len > kFrameSize) return false;
  Intent in;
  in.op = data[0];
  in.seq = get_u16(data, 1);
  in.team = data[3];
  switch (in.op) {
    case kHello:
    case kPair:
      if (in.op == kHello && in.team != kProtocolVersion) return false;
      if (len < 4 + kWatchIdSize) return false;
      for (std::size_t i = 0; i < kWatchIdSize; ++i) in.watch_id[i] = data[4 + i];
      *out = in;
      return true;  // seq 0 or 0xFFFF handshake tag; byte 3 = protocol version (HELLO)
    case kSync:
      break;
    case kPoint:
      if (in.team != 1 && in.team != 2) return false;
      break;
    case kUndo:
    case kEndTimeout:
    case kStopTimer:
    case kNewMatch:
    case kNextGame:
    case kTimeout:
      break;
    case kTimer:
      if (len < 6) return false;
      in.seconds = get_u16(data, 4);
      break;
    case kSettings:
      if (len < 8) return false;
      in.win_points = data[4];
      in.best_of = data[5];
      in.side_switch = data[6];
      in.players = data[7];
      break;
    default:
      return false;
  }
  if (in.team > 2) return false;
  if (in.op != kSync && in.seq == 0) return false;
  *out = in;
  return true;
}

std::string watch_id_hex(const std::array<uint8_t, kWatchIdSize>& id) {
  static const char* kHex = "0123456789abcdef";
  std::string s;
  for (uint8_t b : id) {
    s += kHex[b >> 4];
    s += kHex[b & 0x0F];
  }
  return s;
}

std::string watch_request(const Intent& in, const std::string& protocol_id, uint32_t seq) {
  const char* action = nullptr;
  switch (in.op) {
    case kSync: action = "sync"; break;
    case kPoint: action = "point"; break;
    case kUndo: action = "undo"; break;
    case kTimeout: action = "timeout"; break;
    case kEndTimeout: action = "end_timeout"; break;
    case kTimer: action = "timer"; break;
    case kStopTimer: action = "stop_timer"; break;
    case kNewMatch: action = "new_match"; break;
    case kNextGame: action = "next_game"; break;
    case kSettings: action = "settings"; break;
    default: return "";
  }
  JsonWriter w;
  w.begin_object().kv("v", 1).kv("id", protocol_id);
  if (in.op != kSync) w.kv("seq", static_cast<uint64_t>(seq));
  w.kv("do", action);
  if (in.team == 1 || in.team == 2) w.kv("team", team_name(in.team));
  if (in.op == kTimer) w.kv("seconds", static_cast<int>(in.seconds));
  if (in.op == kSettings) {
    if (in.win_points != kKeep) w.kv("win_points", static_cast<int>(in.win_points));
    if (in.best_of != kKeep) w.kv("best_of_sets", static_cast<int>(in.best_of));
    if (in.side_switch == kSwitchStandard) w.kv("side_switch_interval", -1);
    else if (in.side_switch >= kSwitchAtFlag && in.side_switch != kSwitchKeep)
      w.kv("side_switch_at", static_cast<int>(in.side_switch & 0x7F));  // once, at a team score
    else if (in.side_switch != kSwitchKeep) w.kv("side_switch_interval", static_cast<int>(in.side_switch));
    if (in.players != kPlayersKeep) w.kv("players_per_team", static_cast<int>(in.players));
  }
  w.end_object();
  return std::move(w).str();
}

Frame encode_state(const std::string& s_json, uint16_t ack, Result result, ErrorCode error, uint16_t counter) {
  Frame f{};
  f[0] = kStateFrameType;
  JsonValue s;
  std::string why;
  if (json::parse_json(s_json, &s, &why) && s.is(JsonValue::Type::Object)) {
    f[1] = clamp_u8(int_of(s.get("a"), 0));
    f[2] = clamp_u8(int_of(s.get("b"), 0));
    f[3] = static_cast<uint8_t>((clamp_u8(int_of(s.get("sa"), 0), 15) << 4) | clamp_u8(int_of(s.get("sb"), 0), 15));
    const long bo = int_of(s.get("bo"), 1);
    const uint8_t bo_code = bo >= 5 ? 2 : (bo >= 3 ? 1 : 0);
    f[4] = static_cast<uint8_t>(clamp_u8(int_of(s.get("set"), 1), 7) | (bo_code << 3) | (team_bit(s.get("srv")) << 5) |
                                (team_bit(s.get("left")) << 6));
    if (const JsonValue* sw = s.get("sw"); sw && sw->is(JsonValue::Type::Bool) && sw->boolean) f[4] |= 0x80;
    f[5] = clamp_u8(int_of(s.get("to"), 21));
    uint8_t win = 0;
    if (const JsonValue* w = s.get("win"); w && w->is(JsonValue::Type::String)) win = w->text == "A" ? 1 : 2;
    f[6] = static_cast<uint8_t>(clamp_u8(int_of(s.get("p"), 0), 7) | (clamp_u8(int_of(s.get("pp"), 0), 7) << 3) |
                                (win << 6));
    f[7] = static_cast<uint8_t>(team_bits(s.get("sp")) | (team_bits(s.get("mp")) << 2) |
                                (clamp_u8(int_of(s.get("ta"), 0), 3) << 4) | (clamp_u8(int_of(s.get("tb"), 0), 3) << 6));
    const long si = int_of(s.get("si"), -1);
    const long sat = int_of(s.get("sat"), 0);
    f[8] = sat > 0 ? static_cast<uint8_t>(kSwitchAtFlag | clamp_u8(sat, 125)) : si < 0 ? 255 : clamp_u8(si, 127);
    f[9] = clamp_u8(int_of(s.get("tl"), 0));
    put_u16(&f, 10, clamp_u16(int_of(s.get("bt"), 0)));
    const long el = int_of(s.get("el"), -1);
    put_u16(&f, 12, el < 0 ? 0xFFFF : clamp_u16(el > 0xFFFE ? 0xFFFE : el));
  }
  put_u16(&f, 14, ack);
  f[16] = result;
  f[17] = error;
  put_u16(&f, 18, counter);
  return f;
}

Frame encode_info(uint16_t board_code, bool pairing_open, bool paired, const std::string& name_a,
                  const std::string& name_b, const TournamentInfo& t) {
  Frame f{};
  f[0] = kProtocolVersion;
  put_u16(&f, 1, board_code);
  f[3] = static_cast<uint8_t>((pairing_open ? 1 : 0) | (paired ? 2 : 0) | (t.on ? 4 : 0) |
                              (t.on && t.waiting ? 8 : 0));
  std::size_t at = 4;
  std::size_t chars = kNameChars;
  if (t.on) {
    f[4] = t.game;
    f[5] = t.total;
    f[6] = static_cast<uint8_t>((t.players[0] & 0x0F) << 4 | (t.players[1] & 0x0F));
    f[7] = static_cast<uint8_t>((t.players[2] & 0x0F) << 4 | (t.players[3] & 0x0F));
    at = 8;
    chars = kTournamentNameChars;
  }
  auto put_name = [&f, &at, chars](const std::string& name) {
    for (std::size_t i = 0; i < name.size() && i < chars; ++i) {
      const auto c = static_cast<unsigned char>(name[i]);
      f[at++] = (c >= 0x20 && c < 0x7F) ? c : static_cast<uint8_t>('?');
    }
  };
  put_name(name_a);
  f[at++] = 0;
  put_name(name_b);  // the rest stays zero
  return f;
}

TournamentInfo tournament_info(const std::string& s_json) {
  TournamentInfo t;
  json::JsonValue s;
  std::string why;
  if (!json::parse_json(s_json, &s, &why)) return t;
  const json::JsonValue* tg = s.get("tg");
  if (!tg || !tg->is(json::JsonValue::Type::String)) return t;
  t.on = true;
  const std::size_t slash = tg->text.find('/');
  t.game = static_cast<uint8_t>(std::strtol(tg->text.c_str(), nullptr, 10));
  if (slash != std::string::npos) t.total = static_cast<uint8_t>(std::strtol(tg->text.c_str() + slash + 1, nullptr, 10));
  const json::JsonValue* tq = s.get("tq");
  t.waiting = tq && tq->is(json::JsonValue::Type::Bool) && tq->boolean;
  if (const json::JsonValue* tp = s.get("tp"); tp && tp->is(json::JsonValue::Type::String)) {
    std::size_t i = 0;
    for (char c : tp->text)
      if (c >= '1' && c <= '9' && i < 4) t.players[i++] = static_cast<uint8_t>(c - '0');
      else if (c == '|') i = 2;
  }
  return t;
}

ErrorCode error_code(const std::string& e) {
  if (e.empty()) return kNoError;
  if (e == "match_over") return kMatchOver;
  if (e == "nothing_to_undo") return kNothingToUndo;
  if (e.find("no timeouts") != std::string::npos) return kNoTimeouts;
  return kNotPossible;
}

std::string board_name(uint16_t code) {
  std::string digits = std::to_string(code % 10000);
  while (digits.size() < 4) digits = "0" + digits;
  return "BR-" + digits;
}

uint16_t board_code_from_mac(const uint8_t mac[6]) {
  // mac[0] is the most significant byte as printed (aa:bb:cc:dd:ee:ff).
  return static_cast<uint16_t>(((mac[4] << 8) | mac[5]) % 10000);
}

}  // namespace beachref::admin::ble

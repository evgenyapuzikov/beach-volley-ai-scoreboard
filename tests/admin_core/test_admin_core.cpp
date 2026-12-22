// SPDX-License-Identifier: MIT
//
// AdminCore against fake ports. The full API is also exercised end-to-end,
// with the real engine, by simulator/tests/test_admin_api.py.
#include <gtest/gtest.h>

#include <array>
#include <map>
#include <string>
#include <vector>

#include "admin_core/admin_core.hpp"
#include "admin_core/fake_updater.hpp"
#include "match_engine/json_reader.hpp"

using namespace beachref::admin;
using beachref::json::JsonValue;
using beachref::admin::testing::FakeUpdater;
using beachref::admin::testing::make_image;

namespace {

struct MapStore : Store {
  std::map<std::string, std::string> m;
  bool get(const std::string& k, std::string* v) override {
    auto it = m.find(k);
    if (it == m.end()) return false;
    *v = it->second;
    return true;
  }
  void set(const std::string& k, const std::string& v) override { m[k] = v; }
};

struct MapSecrets : SecretStore {
  std::map<std::string, std::string> m;
  bool get(const std::string& k, std::string* v) override {
    auto it = m.find(k);
    if (it == m.end()) return false;
    *v = it->second;
    return true;
  }
  void set(const std::string& k, const std::string& v) override { m[k] = v; }
  void erase(const std::string& k) override { m.erase(k); }
};

/// Scores points without real rules; "match_won" once A reaches `win`.
struct FakeMatch : MatchBackend {
  int a = 0, b = 0, win = 3;
  std::vector<char> scored;  // undo stack
  std::vector<std::string> calls;
  std::string commentary;
  std::string players = R"({"next_id":1,"players":[]})";
  std::string tool(const std::string& name, const std::string& args) override {
    calls.push_back(name + " " + args);
    if (name == "add_point") {
      if (a >= win) return R"({"ok":false,"tool":"add_point","error":"match_over"})";
      const bool to_a = args.find("\"A\"") != std::string::npos;
      (to_a ? a : b) += 1;
      scored.push_back(to_a ? 'A' : 'B');
      return std::string(R"({"ok":true,"events":{"match_won":)") + (a >= win ? "true" : "false") + "}}";
    }
    if (name == "undo_last_point") {
      if (scored.empty()) return R"({"ok":false,"tool":"undo_last_point","error":"nothing_to_undo"})";
      (scored.back() == 'A' ? a : b) -= 1;
      scored.pop_back();
      return R"({"ok":true})";
    }
    if (name == "start_match" && args.find("bad") != std::string::npos)
      return R"({"ok":false,"tool":"start_match","error":"win_points must be 5..99"})";
    return R"({"ok":true})";
  }
  bool keeps = false;
  bool keeps_match() override { return keeps; }
  std::string status;  // instead of the counted score, when set
  std::string status_json() override {
    if (!status.empty()) return status;
    return R"({"score":{"A":)" + std::to_string(a) + R"(,"B":)" + std::to_string(b) + "}}";
  }
  std::string state_json() override { return R"({"phase":"in_progress"})"; }
  std::string summary_json() override { return R"({"winner":"A"})"; }
  void display_state(std::string* screen, std::string* banner) override {
    *screen = "scoreboard";
    banner->clear();
  }
  std::string players_json() override { return players; }
  std::string player_add(const std::string& name, uint32_t* id) override {
    if (name.empty()) return "invalid_argument";
    *id = 7;
    return "";
  }
  std::string player_rename(uint32_t id, const std::string&) override { return id == 7 ? "" : "not_found"; }
  std::string player_remove(uint32_t id) override { return id == 7 ? "" : "not_found"; }
  bool players_load(const std::string& json) override {
    players = json;
    return true;
  }
  void set_commentary(const std::string& level) override { commentary = level; }
  int brightness = -1;
  std::string climate = "null";
  void set_brightness(int percent) override { brightness = percent; }
  int volume = -1;
  void set_volume(int percent) override { volume = percent; }
  std::string digit_look;  // "font/style" last applied
  void set_digit_look(const std::string& font, const std::string& style) override { digit_look = font + "/" + style; }
  std::string climate_json() override { return climate; }
  bool has_frame = false;
  PanelFrame frame;
  bool panel_frame(PanelFrame* out) override {
    if (has_frame) *out = frame;
    return has_frame;
  }
};

struct FakeDiagnostics : Diagnostics {
  bool crash = true;
  std::string info_json() override {
    return std::string(R"({"version":"1.0","reset_reason":"panic","crash":)") +
           (crash ? R"({"task":"display"})" : "null") + "}";
  }
  std::string log_text() override { return "I (10) beachref: \"hello\"\n"; }
  bool clear_crash() override {
    const bool had = crash;
    crash = false;
    return had;
  }
  bool audio = true;
  std::vector<std::string> played;
  int recorded_seconds = 0;
  std::string recorded_sound;
  bool has_audio() override { return audio; }
  bool play_test_sound(const std::string& name) override {
    played.push_back(name);
    return true;
  }
  bool record_wav(int seconds, const std::string& sound, std::string* wav) override {
    recorded_seconds = seconds;
    recorded_sound = sound;
    *wav = std::string("RIFF\0\x01", 6);
    return true;
  }
};

struct FakeNetwork : Network {
  int changes = 0;
  WifiStatus status(const std::vector<SavedNetwork>& saved) override {
    WifiStatus s;
    if (!saved.empty()) s.connected_ssid = saved[0].ssid;
    s.ip = "192.168.1.50";
    return s;
  }
  std::vector<ScanResult> scan() override { return {{"Phone", -40, true}}; }
  void networks_changed(const std::vector<SavedNetwork>&) override { ++changes; }
};

struct FakeClock : Clock {
  uint64_t ms = 1000;
  uint64_t monotonic_ms() override { return ms; }
  int64_t unix_seconds() override { return 1700000000; }
};

struct CountingRandom : Random {
  uint8_t next = 1;
  void fill(uint8_t* buf, std::size_t len) override {
    for (std::size_t i = 0; i < len; ++i) buf[i] = next++;
  }
};

class AdminCoreTest : public ::testing::Test {
 protected:
  MapStore store;
  MapSecrets secrets;
  FakeMatch match;
  FakeNetwork network;
  FakeClock clock;
  CountingRandom random;
  FakeDiagnostics diagnostics;
  FakeUpdater updater;
  Ports ports{&store, &secrets, &match, &network, &clock, &random, &diagnostics, &updater};
  AdminCore core{ports, AdminCore::Options{{"classic", "hype"}}};
  std::string cookie;

  HttpResponse req(const std::string& method, const std::string& target, const std::string& body = "",
                   bool with_cookie = true) {
    HttpRequest r;
    r.method = method;
    r.target = target;
    r.body = body;
    if (!body.empty() || method == "POST" || method == "PUT" || method == "DELETE")
      r.headers.push_back({"content-type", "application/json; charset=utf-8"});
    if (with_cookie && !cookie.empty()) r.headers.push_back({"Cookie", "other=1; " + cookie});
    HttpResponse resp = core.handle(r);
    for (const auto& h : resp.headers)
      if (h.first == "Set-Cookie") cookie = h.second.substr(0, h.second.find(';'));
    return resp;
  }

  static JsonValue parse(const HttpResponse& r) {
    JsonValue v;
    std::string why;
    EXPECT_TRUE(beachref::json::parse_json(r.body, &v, &why)) << r.body;
    return v;
  }
  static std::string err(const HttpResponse& r) {
    const JsonValue v = parse(r);
    const JsonValue* e = v.get("error");
    return e ? e->text : "";
  }

  HttpResponse upload(const std::string& image, const std::string& ctype = "application/octet-stream") {
    HttpRequest r;
    r.method = "POST";
    r.target = "/api/v1/firmware";
    r.body = image;
    r.headers.push_back({"Content-Type", ctype});
    if (!cookie.empty()) r.headers.push_back({"Cookie", cookie});
    return core.handle(r);
  }

  void set_pin(const std::string& pin) { ASSERT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":")" + pin + "\"}").status, 200); }
};

}  // namespace

TEST_F(AdminCoreTest, OpenWithoutPin) {
  const JsonValue v = parse(req("GET", "/api/v1/auth"));
  EXPECT_FALSE(v.get("pin_set")->boolean);
  EXPECT_TRUE(v.get("authenticated")->boolean);
  EXPECT_EQ(req("GET", "/api/v1/settings").status, 200);
  EXPECT_EQ(err(req("POST", "/api/v1/auth/login", R"({"pin":"1234"})")), "no PIN set");
}

TEST_F(AdminCoreTest, PinLoginLogoutAndProtection) {
  set_pin("1234");
  EXPECT_FALSE(cookie.empty()) << "setting the PIN logs this client in";
  EXPECT_EQ(req("GET", "/api/v1/settings").status, 200);

  const std::string saved = cookie;
  EXPECT_EQ(req("POST", "/api/v1/auth/logout").status, 200);
  EXPECT_EQ(cookie, "beachref_session=");
  cookie = saved;  // the old token is revoked
  EXPECT_EQ(req("GET", "/api/v1/settings").status, 401);
  cookie.clear();

  // Score controls stay open.
  EXPECT_EQ(req("POST", "/api/v1/match/point", R"({"team":"A"})").status, 200);
  EXPECT_EQ(req("GET", "/api/v1/status").status, 200);

  EXPECT_EQ(req("POST", "/api/v1/auth/login", R"({"pin":"9999"})").status, 401);
  EXPECT_EQ(req("POST", "/api/v1/auth/login", R"({"pin":"1234"})").status, 200);
  EXPECT_EQ(req("GET", "/api/v1/llm").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/auth/login/extra", R"({"pin":"1234"})").status, 404);
}

TEST_F(AdminCoreTest, PinIsHashedWithIterationsAndPersists) {
  set_pin("4321");
  const std::string& pin = store.m.at("pin");
  EXPECT_EQ(pin.find("4321"), std::string::npos);
  EXPECT_NE(pin.find("\"iter\":10000"), std::string::npos);

  AdminCore reloaded(ports);
  EXPECT_TRUE(reloaded.pin_set());
  HttpRequest r;
  r.method = "POST";
  r.target = "/api/v1/auth/login";
  r.body = R"({"pin":"4321"})";
  r.headers.push_back({"Content-Type", "application/json"});
  EXPECT_EQ(reloaded.handle(r).status, 200);
}

TEST_F(AdminCoreTest, ChangePinNeedsCurrentPin) {
  set_pin("1234");
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"5678"})").status, 403);
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"56","current_pin":"1234"})").status, 400);
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"5678","current_pin":"1234"})").status, 200);
  cookie.clear();
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"1111","current_pin":"5678"})").status, 401);
}

TEST_F(AdminCoreTest, LockoutAfterFiveFailures) {
  set_pin("1234");
  cookie.clear();
  for (int i = 0; i < 5; ++i) EXPECT_EQ(req("POST", "/api/v1/auth/login", R"({"pin":"0000"})").status, 401);
  const HttpResponse locked = req("POST", "/api/v1/auth/login", R"({"pin":"1234"})");
  EXPECT_EQ(locked.status, 429);
  EXPECT_EQ(err(locked), "too many attempts, retry in 60 s");
  EXPECT_EQ(parse(req("GET", "/api/v1/auth")).get("locked_seconds")->text, "60");
  clock.ms += AdminCore::kLockoutMs;
  EXPECT_EQ(req("POST", "/api/v1/auth/login", R"({"pin":"1234"})").status, 200);
}

TEST_F(AdminCoreTest, CurrentPinCountsTowardLockoutAndCannotChangeWhileLocked) {
  set_pin("1234");
  const std::string saved_cookie = cookie;
  for (int i = 0; i < 5; ++i)
    EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"5678","current_pin":"0000"})").status, 403);
  // 6th attempt (even with the right PIN) is locked out and leaves PIN & session unchanged.
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"5678","current_pin":"1234"})").status, 429);
  cookie = saved_cookie;
  EXPECT_EQ(req("GET", "/api/v1/settings").status, 200);  // session not cleared by failed 429
  clock.ms += AdminCore::kLockoutMs;
  EXPECT_EQ(req("PUT", "/api/v1/auth/pin", R"({"pin":"5678","current_pin":"1234"})").status, 200);
}

TEST_F(AdminCoreTest, PerClientLockoutIsIsolatedAndDecays) {
  set_pin("1234");
  auto as_client = [this](const std::string& ip, const std::string& pin) {
    HttpRequest r;
    r.method = "POST";
    r.target = "/api/v1/auth/login";
    r.body = R"({"pin":")" + pin + "\"}";
    r.client_id = ip;
    r.headers = {{"Content-Type", "application/json"}};
    return core.handle(r);
  };
  for (int i = 0; i < 5; ++i) EXPECT_EQ(as_client("192.168.4.2", "0000").status, 401);
  EXPECT_EQ(as_client("192.168.4.2", "1234").status, 429);
  // Another device is unaffected.
  EXPECT_EQ(as_client("192.168.4.3", "1234").status, 200);
  // 4 typos decay after 15 minutes so old typos do not accumulate across days.
  for (int i = 0; i < 4; ++i) EXPECT_EQ(as_client("192.168.4.4", "0000").status, 401);
  clock.ms += AdminCore::kFailDecayMs;
  for (int i = 0; i < 4; ++i) EXPECT_EQ(as_client("192.168.4.4", "0000").status, 401);
  EXPECT_EQ(as_client("192.168.4.4", "1234").status, 200);
}

TEST_F(AdminCoreTest, NoLockedClientIsForgottenWhenAllSlotsAreLocked) {
  set_pin("1234");
  auto as_client = [this](const std::string& ip, const std::string& pin) {
    HttpRequest r;
    r.method = "POST";
    r.target = "/api/v1/auth/login";
    r.body = R"({"pin":")" + pin + "\"}";
    r.client_id = ip;
    r.headers = {{"Content-Type", "application/json"}};
    return core.handle(r).status;
  };
  for (std::size_t c = 0; c < AdminCore::kMaxLockoutClients; ++c)
    for (int i = 0; i < AdminCore::kMaxFailedLogins; ++i)
      EXPECT_EQ(as_client("10.0.0." + std::to_string(c), "0000"), 401);
  EXPECT_EQ(as_client("10.0.1.1", "0000"), 429);  // no slot to count its tries in
  EXPECT_EQ(as_client("10.0.0.0", "1234"), 429);
  clock.ms += AdminCore::kLockoutMs;
  EXPECT_EQ(as_client("10.0.1.1", "1234"), 200);
}

TEST_F(AdminCoreTest, SessionExpires) {
  set_pin("1234");
  clock.ms += AdminCore::kSessionTtlMs;
  EXPECT_EQ(req("GET", "/api/v1/settings").status, 401);
}

TEST_F(AdminCoreTest, ContentTypeAndRouting) {
  HttpRequest r;
  r.method = "POST";
  r.target = "/api/v1/match/point";
  r.body = R"({"team":"A"})";
  r.headers.push_back({"Content-Type", "text/plain"});
  EXPECT_EQ(core.handle(r).status, 415);
  for (const auto& m_t : {std::pair<const char*, const char*>{"POST", "/api/v1/match/reset"},
                          std::pair<const char*, const char*>{"POST", "/api/v1/match/undo"},
                          std::pair<const char*, const char*>{"DELETE", "/api/v1/history"}}) {
    HttpRequest bodiless;
    bodiless.method = m_t.first;
    bodiless.target = m_t.second;
    EXPECT_EQ(core.handle(bodiless).status, 415) << m_t.second;
  }
  EXPECT_EQ(req("GET", "/api/v1/nope").status, 404);
  EXPECT_EQ(req("GET", "/elsewhere").status, 404);
  EXPECT_EQ(req("POST", "/api/v1/match/point", "[1]").status, 400);
  EXPECT_EQ(err(req("POST", "/api/v1/match/point", "{x")), "body must be JSON");
}

TEST_F(AdminCoreTest, ToolErrorsMapToStatusCodes) {
  EXPECT_EQ(req("POST", "/api/v1/match/undo").status, 409);
  const HttpResponse bad = req("POST", "/api/v1/match/start", R"({"win_points":"bad"})");
  EXPECT_EQ(bad.status, 400);
  EXPECT_EQ(err(bad), "win_points must be 5..99");
  ASSERT_FALSE(match.calls.empty());
  EXPECT_EQ(match.calls.back(), R"(start_match {"win_points":"bad"})");
  EXPECT_EQ(req("POST", "/api/v1/match/fly").status, 404);
}

TEST_F(AdminCoreTest, StatusAndOptions) {
  const JsonValue s = parse(req("GET", "/api/v1/status"));
  EXPECT_EQ(s.get("screen")->text, "scoreboard");
  EXPECT_TRUE(s.get("banner")->is(JsonValue::Type::Null));
  EXPECT_EQ(s.get("status")->get("score")->get("A")->text, "0");
  const JsonValue o = parse(req("GET", "/api/v1/options"));
  ASSERT_EQ(o.get("personas")->items.size(), 2u);
  EXPECT_EQ(o.get("personas")->items[1].text, "hype");
  EXPECT_EQ(o.get("commentary")->items.size(), 3u);
}

TEST_F(AdminCoreTest, SettingsValidation) {
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"colour":1})")), "unknown setting \"colour\"");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"volume":101})")), "\"volume\" must be an integer 0..100");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"volume":5.5})")), "\"volume\" must be an integer 0..100");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"brightness_day":4})")),
            "\"brightness_day\" must be an integer 5..100");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"persona":"x"})")), "\"persona\" must be one of classic, hype");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"speech_rate":3})")), "\"speech_rate\" must be a number 0.5..2.0");
  EXPECT_EQ(err(req("PUT", "/api/v1/settings", R"({"speech_rate":true})")), "\"speech_rate\" must be a number 0.5..2.0");

  const HttpResponse ok = req("PUT", "/api/v1/settings", R"({"commentary":"trash_talk","speech_rate":1.25,"volume":30})");
  ASSERT_EQ(ok.status, 200) << ok.body;
  const JsonValue s = *parse(ok).get("settings");
  EXPECT_EQ(s.get("volume")->text, "30");
  EXPECT_EQ(s.get("speech_rate")->text, "1.25");
  EXPECT_EQ(match.commentary, "trash_talk");

  // Failed validation changes nothing; settings persist.
  req("PUT", "/api/v1/settings", R"({"volume":1,"brightness_mode":"night"})");
  AdminCore reloaded(ports);
  EXPECT_EQ(match.commentary, "trash_talk");
  (void)reloaded;
  EXPECT_NE(store.m.at("settings").find("\"volume\":30"), std::string::npos);
}

TEST_F(AdminCoreTest, LlmKeyIsWriteOnlyAndSecret) {
  const HttpResponse r = req("PUT", "/api/v1/llm", R"({"provider":"groq","api_key":"  sk-secret  "})");
  ASSERT_EQ(r.status, 200);
  EXPECT_EQ(r.body.find("sk-secret"), std::string::npos);
  EXPECT_TRUE(parse(r).get("api_key_set")->boolean);
  EXPECT_EQ(secrets.m.at("llm_api_key"), "sk-secret");
  for (const auto& kv : store.m) EXPECT_EQ(kv.second.find("sk-secret"), std::string::npos) << kv.first;

  EXPECT_EQ(err(req("PUT", "/api/v1/llm", R"({"provider":"acme"})")), "\"provider\" must be one of gemini, openrouter, openrouter_audio, openai, anthropic, groq");
  // "" = the provider's default model; another provider without a model resets it.
  EXPECT_EQ(parse(req("PUT", "/api/v1/llm", R"({"model":"my-model"})")).get("model")->text, "my-model");
  EXPECT_EQ(parse(req("PUT", "/api/v1/llm", R"({"provider":"openrouter"})")).get("model")->text, "");
  EXPECT_EQ(parse(req("PUT", "/api/v1/llm", R"({"provider":"anthropic","model":"claude-opus-5-5"})")).get("model")->text,
            "claude-opus-5-5");
  EXPECT_EQ(err(req("PUT", "/api/v1/llm", "{\"model\":\"" + std::string(65, 'm') + "\"}")),
            "\"model\" must be a string of 0..64 characters (\"\" = the provider's default)");
  std::string provider, model, key;
  core.llm_config(&provider, &model, &key);
  EXPECT_EQ(provider + "/" + model + "/" + key, "anthropic/claude-opus-5-5/sk-secret");  // for the voice service
  const AdminCore::VoiceConfig vc = core.voice_config();
  EXPECT_EQ(vc.provider + "/" + vc.model + "/" + vc.api_key + "/" + vc.persona + "/" + vc.language,
            "anthropic/claude-opus-5-5/sk-secret/classic/en");
  EXPECT_EQ(err(req("PUT", "/api/v1/llm", R"({"key":"x"})")), "unknown field \"key\"");

  EXPECT_FALSE(parse(req("PUT", "/api/v1/llm", R"({"api_key":""})")).get("api_key_set")->boolean);
  EXPECT_EQ(secrets.m.count("llm_api_key"), 0u);
}

TEST_F(AdminCoreTest, WifiNetworks) {
  EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Home","password":"short"})").status, 400);
  EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Home","password":"longenough","priority":1})").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Phone","priority":5})").status, 200);
  EXPECT_EQ(secrets.m.at("wifi_pw:Home"), "longenough");
  EXPECT_EQ(network.changes, 2);

  const HttpResponse g = req("GET", "/api/v1/wifi");
  EXPECT_EQ(g.body.find("longenough"), std::string::npos);
  const JsonValue v = parse(g);
  const JsonValue& nets = *v.get("networks");
  ASSERT_EQ(nets.items.size(), 2u);
  EXPECT_EQ(nets.items[0].get("ssid")->text, "Phone");  // higher priority first
  EXPECT_FALSE(nets.items[0].get("has_password")->boolean);
  EXPECT_TRUE(nets.items[1].get("has_password")->boolean);
  EXPECT_EQ(v.get("status")->get("connected_ssid")->text, "Phone");

  // Limit is checked before anything changes; re-saving an existing SSID is fine.
  for (int i = 0; i < 3; ++i)
    EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"N)" + std::to_string(i) + "\"}").status, 200);
  EXPECT_EQ(err(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Six"})")), "at most 5 saved networks");
  EXPECT_EQ(store.m.at("wifi").find("Six"), std::string::npos);
  EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Home","priority":9})").status, 200);

  EXPECT_EQ(req("DELETE", "/api/v1/wifi/networks/Home").status, 200);
  EXPECT_EQ(secrets.m.count("wifi_pw:Home"), 0u);
  EXPECT_EQ(err(req("DELETE", "/api/v1/wifi/networks/Home")), "unknown network");
  EXPECT_EQ(req("DELETE", "/api/v1/wifi/networks/N%200").status, 404);  // decoded "N 0"
  EXPECT_EQ(req("DELETE", "/api/v1/wifi/networks/N0").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/wifi/networks", R"({"ssid":"Cafe/Bar"})").status, 200);
  EXPECT_EQ(req("DELETE", "/api/v1/wifi/networks/Cafe%2FBar").status, 200);
  const auto scan = parse(req("GET", "/api/v1/wifi/scan"));
  EXPECT_EQ(scan.get("networks")->items.size(), 1u);
  EXPECT_FALSE(scan.get("scanning")->boolean);  // the fake scans at once
}

TEST_F(AdminCoreTest, PlayersRoutes) {
  EXPECT_EQ(req("POST", "/api/v1/players", R"({"name":"Kirill"})").body, R"({"ok":true,"id":7})");
  EXPECT_EQ(req("POST", "/api/v1/players", R"({"name":""})").status, 400);
  EXPECT_EQ(req("PUT", "/api/v1/players/8", R"({"name":"X"})").status, 404);
  EXPECT_EQ(req("DELETE", "/api/v1/players/7").status, 200);
  EXPECT_EQ(req("GET", "/api/v1/players").body, R"({"ok":true,"next_id":1,"players":[]})");
  EXPECT_TRUE(store.m.count("players"));
  set_pin("1234");
  cookie.clear();
  EXPECT_EQ(req("DELETE", "/api/v1/players/7").status, 401);
  EXPECT_EQ(req("POST", "/api/v1/players", R"({"name":"Open"})").status, 200);
}

TEST_F(AdminCoreTest, HistoryRecordedOnMatchWon) {
  core.on_tool_result(R"({"ok":true,"events":{"match_won":false}})");
  EXPECT_EQ(req("GET", "/api/v1/history").body, R"({"ok":true,"history":[]})");
  core.on_tool_result(R"({"ok":true,"events":{"match_won":true}})");
  core.on_tool_result(R"({"ok":true,"events":{"match_won":true}})");
  EXPECT_EQ(req("GET", "/api/v1/history").body,
            R"({"ok":true,"history":[{"winner":"A","finished_at":1700000000},{"winner":"A","finished_at":1700000000}]})");

  AdminCore reloaded(ports);
  HttpRequest r;
  r.method = "GET";
  r.target = "/api/v1/history";
  EXPECT_EQ(parse(reloaded.handle(r)).get("history")->items.size(), 2u);

  for (int i = 0; i < 60; ++i) core.on_tool_result(R"({"ok":true,"events":{"match_won":true}})");
  EXPECT_EQ(parse(req("GET", "/api/v1/history")).get("history")->items.size(), AdminCore::kMaxHistory);
  EXPECT_EQ(req("DELETE", "/api/v1/history").status, 200);
  EXPECT_EQ(req("GET", "/api/v1/history").body, R"({"ok":true,"history":[]})");
}

TEST_F(AdminCoreTest, VolumeSettingReachesTheBoard) {
  EXPECT_EQ(match.volume, 70);  // default applied at start
  ASSERT_EQ(req("PUT", "/api/v1/settings", R"({"volume":25})").status, 200);
  EXPECT_EQ(match.volume, 25);
  EXPECT_EQ(req("PUT", "/api/v1/settings", R"({"volume":101})").status, 400);
  EXPECT_EQ(match.volume, 25);
  match.volume = -1;
  AdminCore reloaded(ports);
  EXPECT_EQ(match.volume, 25);
}

TEST_F(AdminCoreTest, BrightnessSettingReachesTheBoard) {
  EXPECT_EQ(match.brightness, 100);  // day value applied at start
  ASSERT_EQ(req("PUT", "/api/v1/settings", R"({"brightness_sunset":35,"brightness_mode":"sunset"})").status, 200);
  EXPECT_EQ(match.brightness, 35);
  ASSERT_EQ(req("PUT", "/api/v1/settings", R"({"brightness_mode":"day","brightness_day":80})").status, 200);
  EXPECT_EQ(match.brightness, 80);
  match.brightness = -1;
  AdminCore reloaded(ports);  // persisted setting applied again after a restart
  EXPECT_EQ(match.brightness, 80);
}

TEST_F(AdminCoreTest, DigitFontAndStyleReachTheBoard) {
  EXPECT_EQ(match.digit_look, "varsity/bevel_3d");  // defaults applied at start
  const JsonValue opts = parse(req("GET", "/api/v1/options"));
  ASSERT_NE(opts.get("digit_fonts"), nullptr);
  EXPECT_EQ(opts.get("digit_fonts")->items.size(), 2u);
  EXPECT_EQ(opts.get("digit_fonts")->items[0].text, "varsity");  // default first
  EXPECT_EQ(opts.get("digit_styles")->items.size(), 5u);
  EXPECT_EQ(opts.get("digit_styles")->items[0].text, "bevel_3d");
  ASSERT_EQ(req("PUT", "/api/v1/settings", R"({"digit_font":"classic","digit_style":"gradient"})").status, 200);
  EXPECT_EQ(match.digit_look, "classic/gradient");
  EXPECT_EQ(req("PUT", "/api/v1/settings", R"({"digit_style":"sparkly"})").status, 400);
  EXPECT_EQ(req("PUT", "/api/v1/settings", R"({"digit_font":3})").status, 400);
  EXPECT_EQ(match.digit_look, "classic/gradient");
  const JsonValue got = parse(req("GET", "/api/v1/settings"));
  EXPECT_EQ(got.get("settings")->get("digit_font")->text, "classic");
  EXPECT_EQ(got.get("settings")->get("digit_style")->text, "gradient");
  match.digit_look.clear();
  AdminCore reloaded(ports);  // persisted and applied again after a restart
  EXPECT_EQ(match.digit_look, "classic/gradient");
}

TEST_F(AdminCoreTest, StatusCarriesClimate) {
  EXPECT_TRUE(parse(req("GET", "/api/v1/status")).get("climate")->is(JsonValue::Type::Null));
  match.climate = R"({"temperature_c":58.5,"humidity_pct":20,"brightness_scale":0.62,"overheated":false})";
  const JsonValue s = parse(req("GET", "/api/v1/status"));
  EXPECT_EQ(s.get("climate")->get("temperature_c")->text, "58.5");
}

TEST_F(AdminCoreTest, VoiceBrightnessAndCommentaryAreStoredSettings) {
  // Day mode: the voice result sets brightness_day and the panel follows.
  core.on_tool_result(R"({"ok":true,"tool":"change_brightness","brightness":85})");
  EXPECT_EQ(match.brightness, 85);
  JsonValue got = parse(req("GET", "/api/v1/settings"));  // keep it: get() points into it
  EXPECT_EQ(got.get("settings")->get("brightness_day")->text, "85");
  EXPECT_EQ(got.get("settings")->get("brightness_sunset")->text, "40");
  // Sunset mode: the sunset value changes instead.
  set_pin("1234");
  ASSERT_EQ(req("PUT", "/api/v1/settings", R"({"brightness_mode":"sunset"})").status, 200);
  core.on_tool_result(R"({"ok":true,"tool":"change_brightness","brightness":25})");
  EXPECT_EQ(match.brightness, 25);
  got = parse(req("GET", "/api/v1/settings"));
  EXPECT_EQ(got.get("settings")->get("brightness_sunset")->text, "25");
  EXPECT_EQ(got.get("settings")->get("brightness_day")->text, "85");
  // Failed or out-of-range results change nothing.
  core.on_tool_result(R"({"ok":false,"tool":"change_brightness","brightness":90})");
  core.on_tool_result(R"({"ok":true,"tool":"change_brightness","brightness":300})");
  EXPECT_EQ(match.brightness, 25);
  // Commentary by voice is the admin setting too, and is saved.
  core.on_tool_result(R"({"ok":true,"tool":"set_commentary","level":"silent"})");
  got = parse(req("GET", "/api/v1/settings"));
  EXPECT_EQ(got.get("settings")->get("commentary")->text, "silent");
  JsonValue saved;
  std::string why;
  ASSERT_TRUE(beachref::json::parse_json(store.m["settings"], &saved, &why)) << why;
  EXPECT_EQ(saved.get("commentary")->text, "silent");
  EXPECT_EQ(saved.get("brightness_sunset")->text, "25");
}

// ---- Watch protocol (docs/watch_protocol.md) ---------------------------------------------------

TEST_F(AdminCoreTest, WatchSeqAbove32BitsIsNotClamped) {
  // `long` is 32-bit on the ESP32-S3 and MSVC: both seqs were read as
  // 2147483647, so the second point counted as a retry.
  auto watch = [this](const std::string& body) { return parse(req("POST", "/watch", body)); };
  EXPECT_FALSE(watch(R"({"v":1,"id":"w1","seq":3000000000,"do":"point","team":"A"})").get("dup")->boolean);
  EXPECT_FALSE(watch(R"({"v":1,"id":"w1","seq":3000000001,"do":"point","team":"A"})").get("dup")->boolean);
  EXPECT_TRUE(watch(R"({"v":1,"id":"w1","seq":3000000001,"do":"point","team":"A"})").get("dup")->boolean);
  EXPECT_EQ(match.a, 2);
}

TEST_F(AdminCoreTest, WatchPointsAreAppliedOncePerSeq) {
  auto watch = [this](const std::string& body) { return parse(req("POST", "/watch", body)); };
  JsonValue r = watch(R"({"v":1,"id":"w1","seq":1,"do":"point","team":"A"})");
  EXPECT_TRUE(r.get("ok")->boolean);
  EXPECT_FALSE(r.get("dup")->boolean);
  EXPECT_EQ(r.get("s")->get("a")->text, "1");
  EXPECT_EQ(match.a, 1);
  r = watch(R"({"v":1,"id":"w1","seq":1,"do":"point","team":"A"})");  // retry
  EXPECT_TRUE(r.get("dup")->boolean);
  EXPECT_EQ(match.a, 1);
  watch(R"({"v":1,"id":"w1","seq":2,"do":"point","team":"B"})");
  watch(R"({"v":1,"id":"w2","seq":1,"do":"point","team":"B"})");  // another watch, own counter
  EXPECT_EQ(match.b, 2);
  watch(R"({"v":1,"id":"w1","seq":3,"do":"undo"})");
  EXPECT_EQ(match.b, 1);
  EXPECT_EQ(match.calls.back(), "undo_last_point {}");
  watch(R"({"v":1,"id":"w1","seq":4,"do":"timeout","team":"B"})");
  EXPECT_EQ(match.calls.back(), R"(start_timeout {"team":"B"})");
  watch(R"({"v":1,"id":"w1","seq":5,"do":"end_timeout"})");
  EXPECT_EQ(match.calls.back(), "end_timeout {}");
  watch(R"({"v":1,"id":"w9","seq":1,"do":"timer","seconds":180})");
  EXPECT_EQ(match.calls.back(), R"(start_timer {"seconds":180})");
  watch(R"({"v":1,"id":"w9","seq":2,"do":"stop_timer"})");
  EXPECT_EQ(match.calls.back(), "stop_timer {}");
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"id":"w9","seq":3,"do":"timer"})").status, 400);  // no seconds
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"id":"w9","seq":3,"do":"timer","seconds":601})").status, 400);
  watch(R"({"v":1,"id":"w1","seq":6,"do":"new_match"})");
  EXPECT_EQ(match.calls.back(), "reset_match {}");
  watch(R"({"v":1,"id":"w1","seq":7,"do":"settings","win_points":15,"side_switch_interval":5,"team":"B"})");
  EXPECT_EQ(match.calls.back(), R"(change_settings {"win_points":15,"side_switch_interval":5,"first_server_team":"B"})");
  watch(R"({"v":1,"id":"w1","seq":8,"do":"settings","side_switch_at":6})");
  EXPECT_EQ(match.calls.back(), R"(change_settings {"side_switch_at":6})");
  watch(R"({"v":1,"id":"w1","seq":9,"do":"settings","side_switch_interval":-1})");
  EXPECT_EQ(match.calls.back(), R"(change_settings {"side_switch_interval":-1})");
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":8,"do":"settings"})").status, 400);  // nothing to change
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":8,"do":"settings","win_points":-1})").status, 400);
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":8,"do":"settings","side_switch_interval":-2})").status, 400);
  const std::size_t calls = match.calls.size();
  r = watch(R"({"v":1,"do":"sync"})");  // no seq, nothing applied
  EXPECT_TRUE(r.get("ok")->boolean);
  EXPECT_EQ(r.get("seq"), nullptr);
  EXPECT_EQ(match.calls.size(), calls);
}

TEST_F(AdminCoreTest, WatchFailedActionStillReturnsState) {
  match.a = 3;  // the fake match is over at 3
  const JsonValue r = parse(req("POST", "/watch", R"({"v":1,"seq":1,"do":"point","team":"A"})"));
  EXPECT_FALSE(r.get("ok")->boolean);
  EXPECT_EQ(r.get("error")->text, "match_over");
  ASSERT_NE(r.get("s"), nullptr);
  // Defaults when the backend's status has fewer fields.
  EXPECT_EQ(r.get("s")->get("na")->text, "Team 1");
  EXPECT_EQ(r.get("s")->get("tl")->type, JsonValue::Type::Null);
  EXPECT_EQ(r.get("s")->get("bt")->type, JsonValue::Type::Null);  // no break timer
  EXPECT_EQ(r.get("s")->get("el")->type, JsonValue::Type::Null);  // backend without a clock
}

TEST_F(AdminCoreTest, WatchRejectsBadRequests) {
  EXPECT_EQ(req("GET", "/watch").status, 405);
  EXPECT_EQ(req("POST", "/watch", R"({"seq":1,"do":"sync"})").status, 400);          // no version
  EXPECT_EQ(req("POST", "/watch", R"({"v":2,"do":"sync"})").status, 400);            // future version
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"do":"point","team":"A"})").status, 400);  // no seq
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":1,"do":"point"})").status, 400);    // no team
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":1,"do":"point","team":"C"})").status, 400);
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":1,"do":"dance"})").status, 400);
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"seq":0,"do":"undo"})").status, 400);
}

TEST_F(AdminCoreTest, WatchTokenProtectsWatch) {
  EXPECT_EQ(req("PUT", "/api/v1/watch", R"({"token":"s3cret"})").status, 200);  // no PIN yet: open
  set_pin("1234");
  EXPECT_EQ(req("GET", "/api/v1/watch", "", false).status, 401);  // config needs the PIN
  JsonValue cfg = parse(req("GET", "/api/v1/watch"));
  EXPECT_TRUE(cfg.get("token_set")->boolean);
  EXPECT_EQ(cfg.get("token"), nullptr);  // write-only
  EXPECT_EQ(secrets.m["watch_token"], "s3cret");

  const std::string body = R"({"v":1,"do":"sync"})";
  EXPECT_EQ(req("POST", "/watch", body).status, 401);
  HttpRequest r;
  r.method = "POST";
  r.target = "/watch";
  r.body = body;
  r.headers = {{"Content-Type", "application/json"}, {"X-BeachRef-Token", "s3cret"}};
  EXPECT_EQ(core.handle(r).status, 200);
  r.headers.back().second = "s3creT";
  EXPECT_EQ(core.handle(r).status, 401);
  EXPECT_EQ(req("POST", "/watch?token=s3cret", body).status, 200);  // or as ?token=

  AdminCore reloaded(ports);  // the token is kept as a secret
  r.headers.back().second = "s3cret";
  EXPECT_EQ(reloaded.handle(r).status, 200);
  EXPECT_EQ(req("PUT", "/api/v1/watch", R"({"token":"has space"})").status, 400);
  EXPECT_EQ(req("PUT", "/api/v1/watch", R"({"token":""})").status, 200);  // open again
  EXPECT_EQ(req("POST", "/watch", body).status, 200);
}

TEST_F(AdminCoreTest, GarminWebhookIsGone) {
  EXPECT_EQ(req("GET", "/garmin-score?team=A").status, 404);
  EXPECT_EQ(req("GET", "/api/v1/garmin").status, 404);
  EXPECT_EQ(match.a, 0);
}

TEST_F(AdminCoreTest, SetWatchTokenDirectly) {
  EXPECT_TRUE(core.set_watch_token("from-env"));
  EXPECT_EQ(secrets.m["watch_token"], "from-env");
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"do":"sync"})").status, 401);
  EXPECT_FALSE(core.set_watch_token("has space"));
  EXPECT_FALSE(core.set_watch_token(std::string(65, 'x')));
  EXPECT_EQ(secrets.m["watch_token"], "from-env");  // unchanged
  EXPECT_TRUE(core.set_watch_token(""));
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"do":"sync"})").status, 200);
}

// ---- Bluetooth LE watch link (docs/watch_ble.md) ------------------------------------------

namespace {
std::vector<uint8_t> hello(uint8_t op, uint8_t last_id_byte) { return {op, 0, 0, 1, 1, 2, 3, 4, 5, 6, 7, last_id_byte}; }
AdminCore::BleFrame write(AdminCore& core, int conn, const std::vector<uint8_t>& f) {
  return core.ble_write(conn, f.data(), f.size());
}
}  // namespace

TEST_F(AdminCoreTest, BleBoardCodeIsKeptAcrossRestarts) {
  const uint16_t code = core.board_code();
  EXPECT_LT(code, 10000);
  AdminCore again(ports);
  EXPECT_EQ(again.board_code(), code);
  core.set_board_code(4821);
  EXPECT_EQ(AdminCore(ports).board_code(), 4821);
}

TEST_F(AdminCoreTest, BlePairingThenScoring) {
  core.ble_connected(1);
  // An unknown watch cannot score, and cannot pair while pairing is closed.
  auto f = write(core, 1, hello(0x01, 8));
  EXPECT_EQ(f[16], 2);  // error
  EXPECT_EQ(f[17], 5);  // not paired
  f = write(core, 1, {0x11, 1, 0, 1});
  EXPECT_EQ(f[17], 5);
  EXPECT_EQ(match.a, 0);
  f = write(core, 1, hello(0x02, 8));
  EXPECT_EQ(f[17], 7);  // pairing closed

  core.open_pairing();
  EXPECT_EQ(core.pairing_seconds_left(), AdminCore::kPairingSeconds);
  EXPECT_EQ(core.ble_info(1)[3] & 1, 1);  // Info: pairing open
  f = write(core, 1, hello(0x02, 8));
  EXPECT_EQ(f[16], 0);
  EXPECT_EQ(core.ble_info(1)[3] & 2, 2);  // this connection's watch is paired
  ASSERT_EQ(core.paired_watches().size(), 1u);
  EXPECT_EQ(core.paired_watches()[0], "ble-0102030405060708");

  f = write(core, 1, {0x11, 1, 0, 1});  // point A, seq 1
  EXPECT_EQ(match.a, 1);
  EXPECT_EQ(f[1], 1);                    // score in the state frame
  EXPECT_EQ(f[14] | (f[15] << 8), 1);   // ack
  EXPECT_EQ(f[16], 0);
  const uint16_t counter = static_cast<uint16_t>(f[18] | (f[19] << 8));
  f = write(core, 1, {0x11, 1, 0, 1});  // retry of seq 1: not applied again
  EXPECT_EQ(match.a, 1);
  EXPECT_EQ(f[16], 1);                   // dup
  EXPECT_EQ(f[18] | (f[19] << 8), counter);  // nothing changed
  f = write(core, 1, {0x11, 2, 0, 2});  // point B, seq 2
  EXPECT_EQ(match.b, 1);
  EXPECT_EQ(f[18] | (f[19] << 8), counter + 1);
  f = write(core, 1, {0x12, 3, 0, 0});  // undo
  EXPECT_EQ(match.b, 0);
  f = write(core, 1, {0x12, 4, 0, 0});
  f = write(core, 1, {0x12, 5, 0, 0});  // nothing left
  EXPECT_EQ(f[16], 2);
  EXPECT_EQ(f[17], 2);  // nothing to undo
  f = write(core, 1, {0x7F, 6, 0, 0});
  EXPECT_EQ(f[17], 6);  // bad frame

  // A new connection from the same watch (HELLO) scores without pairing again,
  // and the board survives a restart with the pairing.
  core.ble_disconnected(1);
  AdminCore restarted(ports);
  restarted.ble_connected(2);
  f = write(restarted, 2, hello(0x01, 8));
  EXPECT_EQ(f[16], 0);
  f = write(restarted, 2, {0x11, 7, 0, 1});
  EXPECT_EQ(f[16], 0);
  EXPECT_EQ(match.a, 1);
}

TEST_F(AdminCoreTest, BleSeqWrapsAround) {
  core.open_pairing();
  core.ble_connected(1);
  write(core, 1, hello(0x02, 9));
  write(core, 1, {0x11, 0xFF, 0xFF, 1});  // seq 65535
  EXPECT_EQ(match.a, 1);
  const auto f = write(core, 1, {0x11, 1, 0, 1});  // wrapped to 1: newer, applied
  EXPECT_EQ(f[16], 0);
  EXPECT_EQ(match.a, 2);
}

TEST_F(AdminCoreTest, BleAndHttpWatchSeqsAreIsolated) {
  core.open_pairing();
  core.ble_connected(1);
  const std::vector<uint8_t> tagged_pair = {0x02, 0xFF, 0xFF, 1, 1, 2, 3, 4, 5, 6, 7, 8};
  auto f = write(core, 1, tagged_pair);
  EXPECT_EQ(f[16], 0);
  EXPECT_EQ(f[14] | (f[15] << 8), 0xFFFF);        // handshake tag echoed once
  const auto bcast = core.ble_state(1);
  EXPECT_EQ(bcast[14] | (bcast[15] << 8), 0);     // subsequent broadcasts clear ack

  // HTTP watch using the same id + huge seq must not block or evict the BLE watch.
  EXPECT_EQ(req("POST", "/watch", R"({"v":1,"id":"ble-0102030405060708","seq":99999,"do":"point","team":"A"})").status, 200);
  EXPECT_EQ(match.a, 1);
  f = write(core, 1, {0x11, 1, 0, 1});            // BLE seq 1 still applies
  EXPECT_EQ(f[16], 0);
  EXPECT_EQ(match.a, 2);

  for (int i = 0; i < 10; ++i) {
    EXPECT_EQ(req("POST", "/watch", R"({"v":1,"id":"http-)" + std::to_string(i) + R"(","seq":1,"do":"sync"})").status, 200);
  }
  f = write(core, 1, {0x11, 1, 0, 1});            // retry of BLE seq 1 is still deduped as dup
  EXPECT_EQ(f[16], 1);
  EXPECT_EQ(match.a, 2);
}

TEST_F(AdminCoreTest, BleWatchesApiPairForgetAndLimit) {
  JsonValue v = parse(req("GET", "/api/v1/watches"));
  EXPECT_FALSE(v.get("pairing")->get("open")->boolean);
  EXPECT_EQ(v.get("board")->text.substr(0, 3), "BR-");
  v = parse(req("POST", "/api/v1/watches/pair", R"({"seconds":60})"));
  EXPECT_TRUE(v.get("pairing")->get("open")->boolean);
  EXPECT_EQ(v.get("pairing")->get("seconds_left")->text, "60");
  EXPECT_EQ(req("POST", "/api/v1/watches/pair", R"({"seconds":5})").status, 400);
  for (uint8_t i = 0; i < AdminCore::kMaxPairedWatches; ++i) {
    core.ble_connected(i);
    EXPECT_EQ(write(core, i, hello(0x02, i))[16], 0);
  }
  core.ble_connected(99);
  EXPECT_EQ(write(core, 99, hello(0x02, 99))[17], 8);  // too many watches
  v = parse(req("GET", "/api/v1/watches"));
  ASSERT_EQ(v.get("watches")->items.size(), AdminCore::kMaxPairedWatches);
  EXPECT_TRUE(v.get("watches")->items[0].get("connected")->boolean);
  // Forget one: its open connection can no longer score.
  EXPECT_EQ(req("DELETE", "/api/v1/watches/ble-0102030405060700").status, 200);
  EXPECT_EQ(write(core, 0, {0x11, 1, 0, 1})[17], 5);
  EXPECT_EQ(req("DELETE", "/api/v1/watches/ble-nope").status, 404);
  EXPECT_FALSE(parse(req("DELETE", "/api/v1/watches/pair")).get("pairing")->get("open")->boolean);
  // Pairing closes by itself.
  core.open_pairing(10);
  clock.ms += 10001;
  EXPECT_EQ(core.pairing_seconds_left(), 0u);
  // The list needs the PIN once one is set.
  set_pin("1234");
  EXPECT_EQ(req("GET", "/api/v1/watches", "", false).status, 401);
}


// ---- Tournament (docs/tournament.md) -------------------------------------------------------------

namespace {
std::string engine_result(const char* phase, int a, int b) {
  return std::string(R"({"ok":true,"tool":"add_point","status":{"phase":")") + phase + R"(","score":{"A":)" +
         std::to_string(a) + R"(,"B":)" + std::to_string(b) + "}}}";
}
std::string undo_result(int a, int b) {
  return R"({"ok":true,"tool":"undo_last_point","status":{"phase":"in_progress","score":{"A":)" + std::to_string(a) +
         R"(,"B":)" + std::to_string(b) + "}}}";
}
const char* kFive = R"({"names":["Irik","Misha","Kirill","Zhenya","Volodya"]})";
}  // namespace

TEST_F(AdminCoreTest, TournamentStartNeedsPinAndValidNames) {
  set_pin("4321");
  cookie.clear();
  EXPECT_EQ(req("POST", "/api/v1/tournament", kFive).status, 401);
  EXPECT_EQ(req("GET", "/api/v1/tournament").status, 200);  // open, like the score
  EXPECT_EQ(req("POST", "/api/v1/auth/login", R"({"pin":"4321"})").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/tournament", R"({"names":["A","B"]})").status, 400);
  EXPECT_EQ(err(req("POST", "/api/v1/tournament", R"({"format":"swiss","names":[]})")),
            "\"format\" must be tunis or rounds");
  EXPECT_EQ(req("POST", "/api/v1/tournament", R"({"names":["A","B","C","D","E"],"switch_at":"x"})").status, 400);
  const JsonValue v = parse(req("POST", "/api/v1/tournament", kFive));
  const JsonValue* t = v.get("tournament");
  ASSERT_NE(t, nullptr);
  EXPECT_EQ(t->get("phase")->text, "waiting");
  EXPECT_EQ(t->get("games")->items.size(), 15u);
}

TEST_F(AdminCoreTest, TournamentNextGameRecordsTheResult) {
  EXPECT_EQ(req("POST", "/api/v1/tournament/next").status, 409);  // no tournament
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  match.calls.clear();
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  ASSERT_EQ(match.calls.size(), 1u);
  EXPECT_NE(match.calls[0].find(R"(start_match {"win_points":11)"), std::string::npos) << match.calls[0];
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Playing);
  EXPECT_EQ(req("POST", "/api/v1/tournament/next").status, 409);  // in progress

  core.on_tool_result(engine_result("in_progress", 5, 3));
  EXPECT_FALSE(core.tournament().games()[0].played);
  core.on_tool_result(engine_result("match_over", 11, 7));
  EXPECT_TRUE(core.tournament().games()[0].played);
  EXPECT_EQ(core.tournament().games()[0].score, (std::array<int, 2>{11, 7}));
  EXPECT_EQ(core.tournament().current_game(), 2);

  AdminCore reloaded(ports);  // persisted
  EXPECT_EQ(reloaded.tournament().current_game(), 2);
  EXPECT_TRUE(reloaded.tournament().games()[0].played);
}

TEST_F(AdminCoreTest, TournamentGameIsWaitingAgainAfterARestart) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  core.on_tool_result(engine_result("in_progress", 5, 3));
  {
    AdminCore board(ports);  // the board forgets the match: the game starts again
    EXPECT_EQ(board.tournament().phase(), beachref::tournament::Phase::Waiting);
    EXPECT_EQ(board.tournament().current_game(), 1);
    EXPECT_TRUE(board.tournament_on_board());
    // Without "next game" the points belong to an ordinary match.
    board.on_tool_result(engine_result("in_progress", 1, 0));
    EXPECT_FALSE(board.tournament_on_board());
    board.on_tool_result(engine_result("match_over", 21, 10));
    EXPECT_FALSE(board.tournament().games()[0].played);
    EXPECT_FALSE(AdminCore(ports).tournament_on_board());  // persisted
  }
  ASSERT_EQ(req("DELETE", "/api/v1/tournament").status, 200);
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  match.keeps = true;  // the simulator replays its match: the game goes on
  AdminCore sim(ports);
  EXPECT_EQ(sim.tournament().phase(), beachref::tournament::Phase::Playing);
}

TEST_F(AdminCoreTest, LatePointResultAfterTheWinningPointChangesNothing) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  core.on_tool_result(engine_result("match_over", 11, 7));
  match.status = R"({"phase":"match_over","score":{"A":11,"B":7}})";
  core.on_tool_result(engine_result("in_progress", 10, 7));  // two tasks scored at once
  EXPECT_TRUE(core.tournament().games()[0].played);
  EXPECT_TRUE(core.tournament_on_board());
  match.status.clear();
  core.on_tool_result(undo_result(10, 7));
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Playing);
}

TEST_F(AdminCoreTest, TournamentFailedStartMatchKeepsWaiting) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", R"({"names":["bad","Misha","Kirill","Zhenya","Volodya"]})").status, 200);
  EXPECT_EQ(err(req("POST", "/api/v1/tournament/next")), "the scoreboard did not start the game");
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Waiting);
}

TEST_F(AdminCoreTest, TournamentOrderCorrectionsAndEnd) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  EXPECT_EQ(req("POST", "/api/v1/tournament/order", R"({"game":99})").status, 409);
  EXPECT_EQ(req("POST", "/api/v1/tournament/order", R"({"game":"x"})").status, 400);
  ASSERT_EQ(req("POST", "/api/v1/tournament/order", R"({"game":6})").status, 200);
  EXPECT_EQ(core.tournament().current_game(), 6);

  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/1", R"({"score":[11,4]})").status, 200);
  EXPECT_EQ(core.tournament().games()[0].score, (std::array<int, 2>{11, 4}));
  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/1", R"({"score":[5,5]})").status, 409);
  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/1", R"({"score":11})").status, 400);
  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/x", R"({"score":[11,4]})").status, 404);
  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/42", R"({"score":[11,4]})").status, 404);
  EXPECT_EQ(req("PUT", "/api/v1/tournament/games/1", R"({"unplayed":true})").status, 200);
  EXPECT_FALSE(core.tournament().games()[0].played);

  const JsonValue v = parse(req("DELETE", "/api/v1/tournament"));
  EXPECT_EQ(v.get("tournament")->get("phase")->text, "finished");
}

TEST_F(AdminCoreTest, TournamentStepsAsideForAnOrdinaryMatch) {
  EXPECT_FALSE(core.tournament_on_board());
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  EXPECT_TRUE(core.tournament_on_board());
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  const uint32_t rev = core.tournament_revision();
  // Someone starts an ordinary match mid-game (voice "new match", the page).
  core.on_tool_result(R"({"ok":true,"tool":"start_match","status":{"phase":"in_progress","score":{"A":0,"B":0}}})");
  EXPECT_FALSE(core.tournament_on_board());
  EXPECT_GT(core.tournament_revision(), rev);
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Waiting);
  core.on_tool_result(engine_result("match_over", 11, 0));  // not a tournament game
  EXPECT_FALSE(core.tournament().games()[0].played);
  EXPECT_FALSE(AdminCore(ports).tournament_on_board());  // persisted

  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);  // back to the tournament
  EXPECT_TRUE(core.tournament_on_board());
  core.on_tool_result(R"({"ok":true,"tool":"reset_match","status":{"phase":"in_progress","score":{"A":0,"B":0}}})");
  EXPECT_TRUE(core.tournament_on_board());  // a reset during a game restarts that game
  core.on_tool_result(engine_result("match_over", 11, 9));
  EXPECT_TRUE(core.tournament().games()[0].played);
}

namespace {
/// The winning point of a game, as the engine reports it.
std::string won_result(int a, int b) {
  return std::string(R"({"ok":true,"tool":"add_point","events":{"match_won":true},"status":{"phase":"match_over",)") +
         R"("score":{"A":)" + std::to_string(a) + R"(,"B":)" + std::to_string(b) + "}}}";
}
}  // namespace

TEST_F(AdminCoreTest, FinishedTournamentIsOneHistoryEntry) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  const std::size_t games = core.tournament().games().size();
  for (std::size_t i = 0; i < games; ++i) {
    ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200) << i;
    core.on_tool_result(won_result(11, static_cast<int>(i % 10)));
    if (i + 1 < games) EXPECT_TRUE(parse(req("GET", "/api/v1/history")).get("history")->items.empty()) << i;
  }
  ASSERT_EQ(core.tournament().phase(), beachref::tournament::Phase::Finished);
  JsonValue h = parse(req("GET", "/api/v1/history"));
  ASSERT_EQ(h.get("history")->items.size(), 1u);
  const JsonValue& e = h.get("history")->items[0];
  EXPECT_EQ(e.get("type")->text, "tournament");
  EXPECT_EQ(e.get("format")->text, "tunis");
  EXPECT_EQ(e.get("played")->text, "15");
  EXPECT_EQ(e.get("standings")->items.size(), 5u);
  EXPECT_EQ(e.get("started_at")->text, "1700000000");
  EXPECT_EQ(e.get("finished_at")->text, "1700000000");
  EXPECT_EQ(e.get("games")->items[14].get("score")->items[0].text, "11");

  // Undo of the last winning point reopens the tournament: the entry goes.
  core.on_tool_result(undo_result(10, 4));
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Playing);
  EXPECT_TRUE(parse(req("GET", "/api/v1/history")).get("history")->items.empty());
  core.on_tool_result(won_result(11, 4));  // won again: one entry, not two
  ASSERT_EQ(parse(req("GET", "/api/v1/history")).get("history")->items.size(), 1u);

  // A correction updates the entry in place, after a newer ordinary match.
  core.on_tool_result(R"({"ok":true,"tool":"start_match","status":{"phase":"in_progress","score":{"A":0,"B":0}}})");
  core.on_tool_result(won_result(21, 15));
  ASSERT_EQ(req("PUT", "/api/v1/tournament/games/1", R"({"score":[2,11]})").status, 200);
  h = parse(req("GET", "/api/v1/history"));
  ASSERT_EQ(h.get("history")->items.size(), 2u);
  EXPECT_EQ(h.get("history")->items[0].get("type"), nullptr);  // the ordinary match, newest
  EXPECT_EQ(h.get("history")->items[1].get("games")->items[0].get("score")->items[0].text, "2");

  // Persisted; a new tournament gets an entry of its own.
  AdminCore reloaded(ports);
  HttpRequest get;
  get.method = "GET";
  get.target = "/api/v1/history";
  EXPECT_EQ(reloaded.handle(get).body, req("GET", "/api/v1/history").body);
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  EXPECT_EQ(parse(req("GET", "/api/v1/history")).get("history")->items.size(), 2u);
}

TEST_F(AdminCoreTest, UndoOfTheWinningPointTakesTheMatchOutOfHistory) {
  const std::string undone =
      R"({"ok":true,"tool":"undo_last_point","status":{"phase":"in_progress","score":{"A":20,"B":20}}})";
  const std::string reopened = beachref::admin::mark_match_reopened(undone);
  EXPECT_NE(reopened.find(R"(,"match_reopened":true})"), std::string::npos) << reopened;
  EXPECT_EQ(beachref::admin::mark_match_reopened("{}"), R"({"match_reopened":true})");
  auto history_size = [this] { return parse(req("GET", "/api/v1/history")).get("history")->items.size(); };

  core.on_tool_result(won_result(21, 15));  // an older match stays
  core.on_tool_result(R"({"ok":true,"tool":"start_match","status":{"phase":"in_progress","score":{"A":0,"B":0}}})");
  core.on_tool_result(reopened);  // nothing of this match in history
  EXPECT_EQ(history_size(), 1u);
  core.on_tool_result(won_result(21, 19));
  ASSERT_EQ(history_size(), 2u);
  core.on_tool_result(undone);  // an undo the owner did not mark changes nothing
  ASSERT_EQ(history_size(), 2u);
  core.on_tool_result(reopened);  // reopened: its entry goes
  EXPECT_EQ(history_size(), 1u);
  core.on_tool_result(reopened);  // the older match is not touched
  EXPECT_EQ(history_size(), 1u);
  core.on_tool_result(won_result(22, 20));  // won again: counted once
  EXPECT_EQ(history_size(), 2u);

  // After a restart (the simulator restores the match): still known.
  AdminCore reloaded(ports);
  reloaded.on_tool_result(reopened);
  HttpRequest get;
  get.method = "GET";
  get.target = "/api/v1/history";
  JsonValue v;
  std::string why;
  ASSERT_TRUE(beachref::json::parse_json(reloaded.handle(get).body, &v, &why));
  EXPECT_EQ(v.get("history")->items.size(), 1u);
}

TEST_F(AdminCoreTest, EndedTournamentIsKeptOnlyWithGamesPlayed) {
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_EQ(req("DELETE", "/api/v1/tournament").status, 200);  // nothing played: no entry
  EXPECT_TRUE(parse(req("GET", "/api/v1/history")).get("history")->items.empty());

  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  for (int i = 0; i < 2; ++i) {
    ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
    core.on_tool_result(won_result(11, 6));
  }
  ASSERT_EQ(req("DELETE", "/api/v1/tournament").status, 200);
  JsonValue h = parse(req("GET", "/api/v1/history"));
  ASSERT_EQ(h.get("history")->items.size(), 1u);
  EXPECT_EQ(h.get("history")->items[0].get("played")->text, "2");
  EXPECT_EQ(h.get("history")->items[0].get("total")->text, "15");

  // Replaced by a new one mid-way: the old one's games are kept too (a bad
  // new start changes nothing).
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_EQ(req("POST", "/api/v1/tournament/next").status, 200);
  core.on_tool_result(won_result(11, 3));
  EXPECT_EQ(req("POST", "/api/v1/tournament", R"({"names":["A","B"]})").status, 400);
  EXPECT_EQ(parse(req("GET", "/api/v1/history")).get("history")->items.size(), 1u);
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  h = parse(req("GET", "/api/v1/history"));
  ASSERT_EQ(h.get("history")->items.size(), 2u);
  EXPECT_EQ(h.get("history")->items[0].get("played")->text, "1");
  EXPECT_EQ(core.tournament().phase(), beachref::tournament::Phase::Waiting);
}

TEST_F(AdminCoreTest, TournamentToolsSpeakWithPlayerNumbers) {
  JsonValue v;
  std::string why;
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("next_game"), &v, &why));
  EXPECT_FALSE(v.get("ok")->boolean);  // no tournament
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("tournament_status"), &v, &why));
  EXPECT_EQ(v.get("announcement")->text,
            "Next: game 1 of 15. Player 1 with player 2 on the left, player 3 with player 4 on the right. "
            "Player 1 serves. Player 5 sits out.");
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("next_game"), &v, &why));
  ASSERT_TRUE(v.get("ok")->boolean) << why;
  EXPECT_EQ(v.get("announcement")->text,
            "Game 1. Player 1 with player 2 on the left, player 3 with player 4 on the right. Player 1 serves. "
            "Player 5 sits out.");
  EXPECT_EQ(v.get("tournament")->get("phase")->text, "playing");
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("next_game"), &v, &why));
  EXPECT_EQ(v.get("error")->text, "a game is in progress");
  core.on_tool_result(engine_result("match_over", 7, 11));
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("tournament_status"), &v, &why));
  EXPECT_EQ(v.get("announcement")->text,
            "Next: game 2 of 15. Player 5 with player 2 on the left, player 1 with player 3 on the right. "
            "Player 5 serves. Player 4 sits out. Players 3 and 4 lead with 1 win.");
  EXPECT_EQ(req("DELETE", "/api/v1/tournament").status, 200);
  ASSERT_TRUE(beachref::json::parse_json(core.tournament_tool("tournament_status"), &v, &why));
  EXPECT_EQ(v.get("announcement")->text.substr(0, 67),
            "Tournament over. Place 1: player 3, 1 win, +4. Place 1: player 4, 1");
}

TEST_F(AdminCoreTest, WatchNextGameAndTournamentFields) {
  auto watch = [this](const std::string& body) { return parse(req("POST", "/watch", body)); };
  JsonValue r = watch(R"({"v":1,"id":"w1","do":"sync"})");
  EXPECT_TRUE(r.get("s")->get("tg")->is(JsonValue::Type::Null));  // no tournament
  ASSERT_EQ(req("POST", "/api/v1/tournament", kFive).status, 200);
  r = watch(R"({"v":1,"id":"w1","do":"sync"})");
  EXPECT_EQ(r.get("s")->get("tg")->text, "1/15");
  EXPECT_TRUE(r.get("s")->get("tq")->boolean);
  EXPECT_EQ(r.get("s")->get("tp")->text, "12|34");
  r = watch(R"({"v":1,"id":"w1","seq":1,"do":"next_game"})");  // the watch's START
  EXPECT_TRUE(r.get("ok")->boolean);
  EXPECT_FALSE(r.get("s")->get("tq")->boolean);
  r = watch(R"({"v":1,"id":"w1","seq":2,"do":"next_game"})");
  EXPECT_FALSE(r.get("ok")->boolean);
  EXPECT_EQ(r.get("error")->text, "a game is in progress");
  core.on_tool_result(engine_result("match_over", 4, 11));  // game 1: 1+2 lost to 3+4
  r = watch(R"({"v":1,"id":"w1","do":"sync"})");
  EXPECT_EQ(r.get("s")->get("tg")->text, "2/15");  // waiting for game 2 ...
  EXPECT_TRUE(r.get("s")->get("tq")->boolean);
  EXPECT_EQ(r.get("s")->get("tp")->text, "12|34");  // ... while game 1's result is on the board
}

TEST_F(AdminCoreTest, LockedClientIsNotEvictedByUnlockedFailuresAndSessionsAreBounded) {
  auto req_from = [this](const std::string& method, const std::string& target, const std::string& body,
                         const std::string& cid) {
    HttpRequest r;
    r.method = method;
    r.target = target;
    r.body = body;
    r.client_id = cid;
    r.headers.push_back({"content-type", "application/json"});
    return core.handle(r);
  };

  set_pin("1234");
  cookie.clear();
  for (int i = 0; i < AdminCore::kMaxFailedLogins; ++i)
    EXPECT_EQ(req_from("POST", "/api/v1/auth/login", R"({"pin":"9999"})", "10.0.0.1").status, 401);
  EXPECT_EQ(req_from("POST", "/api/v1/auth/login", R"({"pin":"1234"})", "10.0.0.1").status, 429);

  // Fill remaining lockout slots with newer unlocked single failures: locked client stays locked.
  for (std::size_t i = 0; i < AdminCore::kMaxLockoutClients + 4; ++i) {
    clock.ms += 10;
    EXPECT_EQ(req_from("POST", "/api/v1/auth/login", R"({"pin":"9999"})",
                       "10.0.1." + std::to_string(i + 1)).status, 401);
  }
  EXPECT_EQ(req_from("POST", "/api/v1/auth/login", R"({"pin":"1234"})", "10.0.0.1").status, 429);

  // Sessions are capped at kMaxSessions (oldest dropped first).
  std::vector<std::string> issued;
  for (std::size_t i = 0; i < AdminCore::kMaxSessions + 2; ++i) {
    clock.ms += 1000;
    ++random.next;  // stride 33 (coprime to 256) avoids 8-call uint8_t wraparound
    HttpResponse res = req_from("POST", "/api/v1/auth/login", R"({"pin":"1234"})", "10.0.2.1");
    ASSERT_EQ(res.status, 200);
    std::string sc;
    for (const auto& h : res.headers)
      if (h.first == "Set-Cookie") sc = h.second.substr(0, h.second.find(';'));
    issued.push_back(sc);
  }
  HttpRequest old_req{"GET", "/api/v1/settings", {{"Cookie", issued.front()}}, "", "10.0.2.1"};
  EXPECT_EQ(core.handle(old_req).status, 401);
  HttpRequest new_req{"GET", "/api/v1/settings", {{"Cookie", issued.back()}}, "", "10.0.2.1"};
  EXPECT_EQ(core.handle(new_req).status, 200);

  // Case-insensitive Content-Type (RFC 9110) is accepted.
  HttpRequest upper_ct{
      "POST", "/api/v1/match/point", {{"Content-Type", "Application/JSON; charset=utf-8"}}, R"({"team":"A"})",
      "10.0.2.1"};
  EXPECT_EQ(core.handle(upper_ct).status, 200);
}

// ---- Board view and diagnostics ---------------------------------------------------------------

TEST_F(AdminCoreTest, FrameIsOpenAndBase64) {
  EXPECT_EQ(req("GET", "/api/v1/frame").status, 404) << "a board without a panel frame";
  match.has_frame = true;
  match.frame.width = 2;
  match.frame.height = 1;
  match.frame.seq = 7;
  match.frame.brightness = 0.5;
  match.frame.rgb = std::string("\xff\x00\x10\x00\x20\xff", 6);
  set_pin("1234");
  cookie.clear();  // open: no session needed
  const JsonValue v = parse(req("GET", "/api/v1/frame"));
  EXPECT_TRUE(v.get("ok")->boolean);
  EXPECT_EQ(v.get("seq")->text, "7");
  EXPECT_EQ(v.get("width")->text, "2");
  EXPECT_EQ(v.get("height")->text, "1");
  EXPECT_EQ(v.get("rgb")->text, "/wAQACD/");
  EXPECT_EQ(v.get("brightness")->text, "0.5");
}

TEST_F(AdminCoreTest, FrameSinceTheSameSeqIsUnchanged) {
  match.has_frame = true;
  match.frame.width = 64;
  match.frame.height = 32;
  match.frame.seq = 3;
  match.frame.rgb.assign(64 * 32 * 3, '\0');
  match.frame.brightness = 1.0;
  const JsonValue same = parse(req("GET", "/api/v1/frame?since=3"));
  EXPECT_TRUE(same.get("unchanged")->boolean);
  EXPECT_EQ(same.get("rgb"), nullptr);
  const JsonValue changed = parse(req("GET", "/api/v1/frame?since=2"));
  EXPECT_EQ(changed.get("unchanged"), nullptr);
  EXPECT_EQ(changed.get("rgb")->text.size(), 64u * 32u * 3u / 3u * 4u);
  EXPECT_TRUE(changed.get("brightness")->is(JsonValue::Type::Number));
  match.frame.brightness = -1;
  EXPECT_TRUE(parse(req("GET", "/api/v1/frame")).get("brightness")->is(JsonValue::Type::Null));
}

TEST_F(AdminCoreTest, DebugNeedsThePinAndClearsTheCrash) {
  set_pin("1234");
  const std::string session = cookie;
  cookie.clear();
  EXPECT_EQ(req("GET", "/api/v1/debug").status, 401);
  EXPECT_EQ(req("DELETE", "/api/v1/debug/crash").status, 401);
  cookie = session;
  const JsonValue v = parse(req("GET", "/api/v1/debug"));
  EXPECT_EQ(v.get("info")->get("reset_reason")->text, "panic");
  EXPECT_EQ(v.get("info")->get("crash")->get("task")->text, "display");
  EXPECT_EQ(v.get("log")->text, "I (10) beachref: \"hello\"\n");
  EXPECT_EQ(req("DELETE", "/api/v1/debug/crash").status, 200);
  EXPECT_EQ(req("DELETE", "/api/v1/debug/crash").status, 404);
  EXPECT_TRUE(parse(req("GET", "/api/v1/debug")).get("info")->get("crash")->is(JsonValue::Type::Null));
  EXPECT_EQ(req("GET", "/api/v1/debug/other").status, 404);
}

TEST_F(AdminCoreTest, DebugAudioCheck) {
  set_pin("1234");
  const std::string session = cookie;
  cookie.clear();
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", "{}").status, 401);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic").status, 401);
  cookie = session;
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", "{}").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", R"({"sound":"tone"})").status, 200);
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", R"({"sound":"airhorn"})").status, 400);
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", R"({"sound":1})").status, 400);
  EXPECT_EQ(diagnostics.played, (std::vector<std::string>{"whistle", "tone"}));
  const HttpResponse wav = req("GET", "/api/v1/debug/mic");
  EXPECT_EQ(wav.status, 200);
  EXPECT_EQ(wav.content_type, "audio/wav");
  EXPECT_EQ(wav.body, std::string("RIFF\0\x01", 6)) << "binary body kept as is";
  EXPECT_EQ(diagnostics.recorded_seconds, 3);
  EXPECT_EQ(diagnostics.recorded_sound, "");
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?sound=whistle&seconds=2").status, 200);
  EXPECT_EQ(diagnostics.recorded_sound, "whistle");
  EXPECT_EQ(diagnostics.recorded_seconds, 2);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?sound=boom").status, 400);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?seconds=5").status, 200);
  EXPECT_EQ(diagnostics.recorded_seconds, 5);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?seconds=6").status, 400);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?seconds=0").status, 400);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic?seconds=").status, 400);
  EXPECT_EQ(req("GET", "/api/v1/debug/sound").status, 405);
  diagnostics.audio = false;
  EXPECT_EQ(req("POST", "/api/v1/debug/sound", "{}").status, 404);
  EXPECT_EQ(req("GET", "/api/v1/debug/mic").status, 404);
}

TEST_F(AdminCoreTest, DebugWithoutDiagnosticsIs404) {
  AdminCore bare{Ports{&store, &secrets, &match, &network, &clock, &random, nullptr}};
  HttpRequest r;
  r.method = "GET";
  r.target = "/api/v1/debug";
  EXPECT_EQ(bare.handle(r).status, 404);
}

TEST_F(AdminCoreTest, FirmwareUploadNeedsAPinAndASession) {
  const std::string img = make_image(1000);
  EXPECT_FALSE(parse(req("GET", "/api/v1/firmware")).get("pin_set")->boolean) << "info is readable before a PIN";
  EXPECT_EQ(upload(img).status, 403) << "no PIN: anyone on the hotspot could install code";
  EXPECT_EQ(req("POST", "/api/v1/firmware/go-back", "{}").status, 403);
  set_pin("1234");
  EXPECT_EQ(upload(img, "application/json").status, 415);
  const std::string session = cookie;
  cookie.clear();
  EXPECT_EQ(upload(img).status, 401);
  EXPECT_EQ(req("GET", "/api/v1/firmware").status, 401);
  EXPECT_EQ(req("POST", "/api/v1/firmware/go-back", "{}").status, 401);
  EXPECT_FALSE(updater.began);
  EXPECT_FALSE(updater.restarts);

  cookie = session;
  const JsonValue info = parse(req("GET", "/api/v1/firmware"));
  EXPECT_TRUE(info.get("pin_set")->boolean);
  EXPECT_EQ(info.get("firmware")->get("running")->text, "ota_0");
}

TEST_F(AdminCoreTest, FirmwareUploadInstallsAndRestarts) {
  set_pin("1234");
  const std::string img = make_image(3000);
  const HttpResponse r = upload(img);
  ASSERT_EQ(r.status, 200) << r.body;
  const JsonValue v = parse(r);
  EXPECT_EQ(v.get("version")->text, "v1.2-3-gabc");
  EXPECT_EQ(v.get("built")->text, "Dec  8 2026 12:34:56");
  EXPECT_TRUE(v.get("restarting")->boolean);
  EXPECT_EQ(updater.written, img);
  EXPECT_TRUE(updater.finished);
  EXPECT_TRUE(updater.restarts);
}

TEST_F(AdminCoreTest, FirmwareUploadErrorsKeepTheBoardRunning) {
  set_pin("1234");
  EXPECT_EQ(err(upload(make_image(1000, "other_app"))), "image is \"other_app\", not BeachRef firmware");
  EXPECT_EQ(upload(std::string(3000, 'x')).status, 400);
  updater.max_size = 2000;
  EXPECT_EQ(upload(make_image(3000)).status, 413);
  updater.max_size = 4096;
  updater.fail_finish = true;
  EXPECT_EQ(upload(make_image(3000)).status, 400);
  EXPECT_FALSE(updater.restarts);
}

TEST_F(AdminCoreTest, FirmwareGoBack) {
  set_pin("1234");
  const JsonValue v = parse(req("POST", "/api/v1/firmware/go-back", "{}"));
  EXPECT_TRUE(v.get("restarting")->boolean);
  EXPECT_EQ(updater.went_back, 1);
  EXPECT_TRUE(updater.restarts);
  updater.can_go_back = false;
  EXPECT_EQ(err(req("POST", "/api/v1/firmware/go-back", "{}")), "no previous firmware");
  EXPECT_EQ(req("GET", "/api/v1/firmware/other").status, 404);
}

TEST_F(AdminCoreTest, FirmwareWithoutUpdaterIs404) {
  AdminCore bare{Ports{&store, &secrets, &match, &network, &clock, &random, nullptr}};
  HttpRequest r;
  r.method = "GET";
  r.target = "/api/v1/firmware";
  EXPECT_EQ(bare.handle(r).status, 404);
  r.method = "POST";
  r.body = make_image(1000);
  r.headers.push_back({"Content-Type", "application/octet-stream"});
  EXPECT_EQ(bare.handle(r).status, 404);
  HttpResponse refusal;
  EXPECT_FALSE(bare.firmware_upload_allowed(r, &refusal));
  EXPECT_EQ(refusal.status, 404);
}

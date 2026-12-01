// SPDX-License-Identifier: MIT
//
// AdminCore — the board's admin REST API (docs/rest_api.md) as pure C++17:
// one HTTP request in, one HTTP response out. The same code runs in the
// simulator (simulator/sim, tested end-to-end by simulator/tests) and on the
// ESP32 (esp_http_server adapter, Phase 4B-2), so there is exactly one
// implementation of the PIN, sessions, settings, secrets, players, history
// and Garmin rules.
//
// Not handled here (adapter concerns): serving web_ui files, the
// /api/v1/events Server-Sent Events stream, TLS.
//
// Everything platform-specific comes in through the ports below. No
// exceptions, no RTTI, no platform headers. Not thread-safe: the owner
// serializes calls (EngineHost / simulator session).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace beachref::admin {

// ---- HTTP -----------------------------------------------------------------------

struct HttpRequest {
  std::string method;                                       // "GET", "POST", ...
  std::string target;                                       // path with optional ?query
  std::vector<std::pair<std::string, std::string>> headers;  // as received
  std::string body;

  /// Case-insensitive header lookup ("" if absent).
  std::string header(const std::string& name) const;
};

struct HttpResponse {
  int status = 200;
  std::string content_type = "application/json";
  std::vector<std::pair<std::string, std::string>> headers;  // e.g. Set-Cookie
  std::string body;
};

// ---- Ports ------------------------------------------------------------------------

/// Persistent key-value storage for non-secret state (JSON values).
/// Simulator: a JSON file. Device: NVS / LittleFS.
class Store {
 public:
  virtual ~Store() = default;
  virtual bool get(const std::string& key, std::string* value) = 0;
  virtual void set(const std::string& key, const std::string& value) = 0;
};

/// Write-only secrets (LLM API key, Wi-Fi passwords). Simulator: memory only.
/// Device: NVS (encrypted NVS once enabled at bring-up; see docs/firmware.md).
class SecretStore {
 public:
  virtual ~SecretStore() = default;
  virtual bool get(const std::string& key, std::string* value) = 0;
  virtual void set(const std::string& key, const std::string& value) = 0;
  virtual void erase(const std::string& key) = 0;
};

/// The match side of the board: the tool dispatcher, engine JSON, the
/// player registry and what the LED panel currently shows.
class MatchBackend {
 public:
  virtual ~MatchBackend() = default;
  /// Runs an LLM-contract tool (prompts/tools.json); returns its JSON result.
  virtual std::string tool(const std::string& name, const std::string& args_json) = 0;
  virtual std::string status_json() = 0;   // engine query_status
  virtual std::string state_json() = 0;    // engine to_json
  virtual std::string summary_json() = 0;  // engine summary_json
  /// What the panel shows: "scoreboard" | "banner" | "match_over" | "boot";
  /// `banner` is the banner text, empty if none.
  virtual void display_state(std::string* screen, std::string* banner) = 0;
  virtual std::string players_json() = 0;  // PlayerRegistry::to_json
  /// player_add / player_rename / player_remove: "" on success, else the
  /// engine Status name ("invalid_argument", "not_found", ...).
  virtual std::string player_add(const std::string& name, uint32_t* id) = 0;
  virtual std::string player_rename(uint32_t id, const std::string& name) = 0;
  virtual std::string player_remove(uint32_t id) = 0;
  virtual bool players_load(const std::string& json) = 0;
  virtual void set_commentary(const std::string& level) = 0;
  /// Panel brightness chosen in the settings (day or sunset value), percent
  /// 1..100; the board applies its overheat dimming on top.
  virtual void set_brightness(int percent) { (void)percent; }
  /// Latest box climate as a JSON object
  /// {"temperature_c","humidity_pct","brightness_scale","overheated"}, or
  /// "null" when there is no sensor reading.
  virtual std::string climate_json() { return "null"; }
  /// Seconds left of the team timeout countdown on the panel, or -1 when none
  /// runs (watch protocol state).
  virtual int timeout_seconds_left() { return -1; }
  /// Seconds left of the break timer (start_timer) on the panel, or -1 when
  /// none runs (watch protocol state "bt").
  virtual int break_seconds_left() { return -1; }
  /// Match time in seconds, as the board's clock shows it (frozen once the
  /// match is over), or -1 if unknown (watch protocol state).
  virtual int match_elapsed_s() { return -1; }
};

struct SavedNetwork {
  std::string ssid;
  int priority = 0;
};

struct WifiStatus {
  std::string mode = "sta";  // "sta" | "ap"
  std::string connected_ssid;  // "" if none
  std::string ip;
  std::string hostname = "beachref.local";
};

struct ScanResult {
  std::string ssid;
  int rssi = 0;
  bool secure = true;
};

/// Wi-Fi side. Simulator: canned values. Device: the Wi-Fi manager.
class Network {
 public:
  virtual ~Network() = default;
  virtual WifiStatus status(const std::vector<SavedNetwork>& saved) = 0;
  virtual std::vector<ScanResult> scan() = 0;
  /// Saved networks changed (the device reconnects / reorders).
  virtual void networks_changed(const std::vector<SavedNetwork>& saved) { (void)saved; }
};

class Clock {
 public:
  virtual ~Clock() = default;
  virtual uint64_t monotonic_ms() = 0;
  /// Wall-clock Unix seconds, or 0 if unknown (device before SNTP).
  virtual int64_t unix_seconds() = 0;
};

class Random {
 public:
  virtual ~Random() = default;
  virtual void fill(uint8_t* buf, std::size_t len) = 0;
};

struct Ports {
  Store* store;
  SecretStore* secrets;
  MatchBackend* match;
  Network* network;
  Clock* clock;
  Random* random;
};

// ---- The API ------------------------------------------------------------------------

struct AdminOptions {
  std::vector<std::string> personas{"classic"};  // prompts/personas/*.json names
};

class AdminCore {
 public:
  static constexpr const char* kSessionCookie = "beachref_session";
  static constexpr uint64_t kSessionTtlMs = 12ull * 3600 * 1000;
  static constexpr int kMaxFailedLogins = 5;
  static constexpr uint64_t kLockoutMs = 60 * 1000;
  static constexpr std::size_t kMaxHistory = 50;
  static constexpr std::size_t kMaxNetworks = 5;
  /// Watch protocol (docs/watch_protocol.md): version and how many watches'
  /// last sequence numbers are remembered (oldest forgotten first).
  static constexpr int kWatchProtocolVersion = 1;
  static constexpr std::size_t kMaxWatches = 8;
  static constexpr std::size_t kMaxTokenLength = 64;
  /// PBKDF2-SHA256 rounds for new PINs (stored with the hash, so it can grow).
  /// The 5-try lockout is the main brute-force defence for a 4-8 digit PIN.
  static constexpr uint32_t kPinIterations = 10000;

  using Options = AdminOptions;

  /// Loads persisted state through `ports.store` and restores the player
  /// registry and commentary level into `ports.match`.
  explicit AdminCore(const Ports& ports, Options options = {});

  HttpResponse handle(const HttpRequest& request);

  /// Call with every tool result, whatever triggered it (LED page, voice,
  /// demo, this API): a won match is added to history and players are saved.
  void on_tool_result(const std::string& result_json);

  bool pin_set() const { return !pin_json_.empty(); }
  /// Saved Wi-Fi networks, highest priority first (passwords are secrets).
  const std::vector<SavedNetwork>& saved_networks() const { return networks_; }
  void set_options(Options options) { options_ = std::move(options); }
  /// Sets the watch / webhook token (as PUT /api/v1/watch does), e.g. from the
  /// cloud demo's environment at every start. "" removes it. False (and no
  /// change) if it is longer than 64 characters or not printable ASCII
  /// without spaces.
  bool set_watch_token(const std::string& token);

 private:
  // state persistence
  void load();
  void save(const char* key);
  std::string settings_json() const;
  int brightness_percent() const;
  std::string networks_json() const;

  // auth
  bool session_valid(const HttpRequest& req, std::string* token = nullptr);
  bool authorized(const HttpRequest& req);
  bool pin_matches(const std::string& pin) const;
  bool set_pin(const std::string& pin, std::string* error);
  HttpResponse login(const std::string& pin);

  HttpResponse route(const HttpRequest& req, const std::string& path, const std::string& query);
  HttpResponse garmin(const HttpRequest& req, const std::string& query);
  HttpResponse watch(const HttpRequest& req);
  /// Compact match state for watches ("s" in watch replies).
  std::string watch_state();
  /// True when no webhook token is set, or the request carries it
  /// (X-BeachRef-Token header or ?token= query).
  bool token_ok(const HttpRequest& req, const std::string& query) const;
  HttpResponse run_tool(const std::string& name, const std::string& args_json);
  void save_players();

  Ports p_;
  Options options_;

  // persisted (non-secret)
  std::string pin_json_;  // {"salt","hash","iter"} or ""
  struct Settings {
    std::string persona = "classic", language = "en", commentary = "helpful";
    double speech_rate = 1.0;
    int volume = 70, brightness_day = 100, brightness_sunset = 40;
    std::string brightness_mode = "day";
  } settings_;
  std::string llm_provider_ = "gemini";
  std::string llm_model_ = "gemini-3.5-flash-lite";
  std::vector<SavedNetwork> networks_;
  std::map<std::string, std::string> garmin_{
      {"team_field", "team"}, {"home_field", "home"}, {"away_field", "away"}, {"home_team", "A"}};
  std::vector<std::string> history_;  // summary JSON objects, newest first

  // memory only
  std::map<std::string, uint64_t> sessions_;  // token -> expiry (monotonic ms)
  std::string watch_token_;                   // secret "watch_token" ("" = open)
  struct WatchSeq {
    std::string id;
    uint64_t seq = 0;
    uint64_t used_ms = 0;
  };
  std::vector<WatchSeq> watch_seqs_;  // last applied seq per watch
  int failed_logins_ = 0;
  uint64_t locked_until_ms_ = 0;
};

}  // namespace beachref::admin

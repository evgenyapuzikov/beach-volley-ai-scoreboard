// SPDX-License-Identifier: MIT
//
// AdminCore — the board's admin REST API (docs/rest_api.md) as pure C++17:
// one HTTP request in, one HTTP response out. The same code runs in the
// simulator (simulator/sim, tested end-to-end by simulator/tests) and on the
// ESP32 (esp_http_server adapter, Phase 4B-2), so there is exactly one
// implementation of the PIN, sessions, settings, secrets, players, history
// and the watch protocol.
//
// Not handled here (adapter concerns): serving web_ui files, the
// /api/v1/events Server-Sent Events stream, TLS.
//
// Everything platform-specific comes in through the ports below. No
// exceptions, no RTTI, no platform headers. Not thread-safe: the owner
// serializes calls (EngineHost / simulator session).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "admin_core/firmware.hpp"
#include "tournament/tournament.hpp"

namespace beachref::json {
class JsonValue;
}

namespace beachref::admin {

// ---- HTTP -----------------------------------------------------------------------

struct HttpRequest {
  std::string method;                                       // "GET", "POST", ...
  std::string target;                                       // path with optional ?query
  std::vector<std::pair<std::string, std::string>> headers;  // as received
  std::string body;
  std::string client_id;  // optional peer address for per-client PIN lockout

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

/// A copy of the picture on the LED panel (GET /frame: the admin page's live
/// board view).
struct PanelFrame {
  int width = 0;
  int height = 0;
  /// Grows whenever the picture changes (0 = nothing drawn yet).
  uint32_t seq = 0;
  /// Panel brightness 0..1 (setting x overheat dimming), -1 if unknown. The
  /// pixels are as drawn, before brightness.
  double brightness = -1;
  std::string rgb;  // row-major RGB bytes, width * height * 3
};

/// The match side of the board: the tool dispatcher, engine JSON, the
/// player registry and what the LED panel currently shows.
class MatchBackend {
 public:
  virtual ~MatchBackend() = default;
  /// Runs an LLM-contract tool (prompts/tools.json); returns its JSON result.
  virtual std::string tool(const std::string& name, const std::string& args_json) = 0;
  virtual std::string status_json() = 0;   // engine query_status
  /// Changes after anything that may change status_json / the watch state
  /// (every tool run, the tournament); pushes compare it (RefreshGate) and
  /// otherwise refresh once a second. 0 = not tracked.
  virtual uint32_t revision() { return 0; }
  /// True if the match on the board survives a restart (the simulator replays
  /// it). Otherwise a tournament game in progress goes back to waiting.
  virtual bool keeps_match() { return false; }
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
  /// Speaker volume from the settings, percent 0..100 (0 = mute).
  virtual void set_volume(int percent) { (void)percent; }
  /// Score digit font ("varsity" / "classic") and style ("bevel_3d",
  /// "bevel", "gradient", "shadow", "flat"): display::parse_digit_font/style.
  virtual void set_digit_look(const std::string& font, const std::string& style) {
    (void)font;
    (void)style;
  }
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
  /// The panel's current picture; false if this board has none to give.
  virtual bool panel_frame(PanelFrame* out) {
    (void)out;
    return false;
  }
};

/// Board diagnostics for the admin page (GET /debug, PIN). Optional: without
/// it /debug answers 404.
class Diagnostics {
 public:
  virtual ~Diagnostics() = default;
  /// JSON object, e.g. {"version","uptime_s","reset_reason","heap":{...},
  /// "crash":{...} or null}; the device decides the fields (docs/rest_api.md).
  virtual std::string info_json() = 0;
  /// Recent log lines, oldest first.
  virtual std::string log_text() = 0;
  /// Erases the saved crash report; false if there was none.
  virtual bool clear_crash() = 0;

  // Audio check (POST /debug/sound, GET /debug/mic). Boards without audio
  // keep the defaults: both routes answer 404.
  virtual bool has_audio() { return false; }
  /// Plays a test sound ("whistle", "tone") to the end; false if the name is
  /// unknown or playing failed.
  virtual bool play_test_sound(const std::string& name) {
    (void)name;
    return false;
  }
  /// Records `seconds` (1..5) from the microphones into a WAV file, playing
  /// test sound `sound` meanwhile unless it is ""; false if recording failed.
  virtual bool record_wav(int seconds, const std::string& sound, std::string* wav) {
    (void)seconds;
    (void)sound;
    (void)wav;
    return false;
  }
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
  /// The networks found so far; may start a scan in the background.
  virtual std::vector<ScanResult> scan() = 0;
  /// A background scan is still running (the client asks again for more).
  virtual bool scanning() { return false; }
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
  Diagnostics* diagnostics = nullptr;  // optional
  Updater* updater = nullptr;          // optional: firmware updates (firmware.hpp)
};

// ---- The API ------------------------------------------------------------------------

struct AdminOptions {
  std::vector<std::string> personas{"classic"};  // prompts/personas/*.json names
};

/// `result_json` with `"match_reopened": true` added (see on_tool_result).
std::string mark_match_reopened(const std::string& result_json);

class AdminCore {
 public:
  static constexpr const char* kSessionCookie = "beachref_session";
  static constexpr uint64_t kSessionTtlMs = 12ull * 3600 * 1000;
  static constexpr int kMaxFailedLogins = 5;
  static constexpr uint64_t kLockoutMs = 60 * 1000;
  static constexpr uint64_t kFailDecayMs = 15ull * 60 * 1000;
  static constexpr std::size_t kMaxLockoutClients = 16;
  static constexpr std::size_t kMaxSessions = 16;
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
  /// An owner that took a won match back from the player registry because an
  /// undo reopened it adds `"match_reopened": true` to that undo result: the
  /// match's history entry is removed until it is won again.
  void on_tool_result(const std::string& result_json);

  bool pin_set() const { return !pin_json_.empty(); }
  /// Saved Wi-Fi networks, highest priority first (passwords are secrets).
  const std::vector<SavedNetwork>& saved_networks() const { return networks_; }
  void set_options(Options options) { options_ = std::move(options); }
  /// Sets the watch token (as PUT /api/v1/watch does), e.g. from the
  /// cloud demo's environment at every start. "" removes it. False (and no
  /// change) if it is longer than 64 characters or not printable ASCII
  /// without spaces.
  bool set_watch_token(const std::string& token);

  /// The tournament (docs/tournament.md), for the owner's panel and voice.
  const tournament::Tournament& tournament() const { return tour_; }
  /// The tournament's screens cover the scoreboard (pairing, result, final).
  /// False without a tournament, or once an ordinary match was started (or
  /// reset) on the board outside it; "next game", a new tournament, a
  /// reorder or ending it bring them back.
  bool tournament_on_board() const { return tour_.phase() != tournament::Phase::None && !tour_released_; }
  /// Grows on every change of the tournament or of tournament_on_board()
  /// (the device's display task copies the tournament when it changes).
  uint32_t tournament_revision() const { return tour_revision_; }
  /// "Next game" (voice, watch, page): starts the waiting game in the engine
  /// through start_match. False with a reason if there is none waiting.
  bool next_game(std::string* error);
  /// The tournament's own tools (prompts/tools.json, "handled_by":
  /// "tournament"): next_game and tournament_status. The owner routes them
  /// here instead of to the ToolDispatcher. Returns the tool result JSON:
  /// {"ok":true,"tool":...,"announcement":"...","tournament":{...}} or
  /// {"ok":false,"tool":...,"error":"..."}. Announcements use player numbers.
  std::string tournament_tool(const std::string& name);
  static bool is_tournament_tool(const std::string& name) {
    return name == "next_game" || name == "tournament_status";
  }

  /// POST /api/v1/firmware for an adapter that streams the body (an image
  /// is megabytes): checks the request (Content-Type, admin PIN set and
  /// logged in). True: feed the body to a FirmwareUpload on
  /// Ports::updater, then answer with firmware_result(). False: send
  /// `*refusal` instead. handle() does the same with a body in memory.
  bool firmware_upload_allowed(const HttpRequest& head, HttpResponse* refusal);
  /// The answer to an upload that ended with `r`; on success the board
  /// restarts into the new firmware (Updater::restart_soon).
  HttpResponse firmware_result(const FirmwareUpload& upload, FirmwareUpload::Result r);

  /// The AI referee settings for the owner's voice service (never sent to the
  /// page: the key is write-only there). `model` "" = the provider's default.
  void llm_config(std::string* provider, std::string* model, std::string* api_key);
  /// Everything the board's voice service reads before a cloud turn.
  struct VoiceConfig {
    std::string provider, model, api_key;  // llm_config()
    std::string persona, language;         // settings ("classic", "en")
  };
  VoiceConfig voice_config();

  // ---- Bluetooth LE watch link (docs/watch_ble.md) ---------------------------------
  // The NimBLE peripheral (component ble_watch) calls these with the bytes of
  // the GATT characteristics; the rules are the same as POST /watch.

  static constexpr std::size_t kMaxPairedWatches = 8;
  static constexpr uint32_t kPairingSeconds = 120;
  using BleFrame = std::array<uint8_t, 20>;

  /// Four-digit board code ("BR-4821"). Random on the first start (kept in
  /// the store); the device sets it from its Bluetooth address.
  uint16_t board_code() const { return board_code_; }
  void set_board_code(uint16_t code);
  void ble_connected(int conn);
  void ble_disconnected(int conn);
  /// A write to the Intent characteristic. Returns the State frame for that
  /// connection, with the ack for this intent (also notify the others).
  BleFrame ble_write(int conn, const uint8_t* data, std::size_t len);
  /// The State frame for a connection (read, or notification after a change).
  BleFrame ble_state(int conn);
  BleFrame ble_info(int conn);
  /// Pairing window: new watches can PAIR while it is open.
  void open_pairing(uint32_t seconds = kPairingSeconds);
  void close_pairing();
  uint32_t pairing_seconds_left();
  /// Paired watch ids ("ble-" + 16 hex digits), oldest first.
  std::vector<std::string> paired_watches() const;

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
  uint64_t lockout_remaining_ms(const std::string& client, uint64_t now) const;
  void record_pin_failure(const std::string& client, uint64_t now);
  void clear_pin_failures(const std::string& client);
  HttpResponse issue_session(uint64_t now);
  HttpResponse login(const std::string& client, const std::string& pin);

  HttpResponse route(const HttpRequest& req, const std::string& path, const std::string& query);
  HttpResponse watch(const HttpRequest& req);
  struct WatchSeq {
    std::string id;
    uint64_t seq = 0;
    uint64_t used_ms = 0;
  };
  /// The watch protocol request body (after the token check), shared by
  /// POST /watch and the BLE link (each with its own dedup list).
  HttpResponse watch_body(const std::string& body, std::vector<WatchSeq>* seqs);
  HttpResponse tournament_api(const HttpRequest& req, const std::vector<std::string>& parts,
                              const json::JsonValue& data);
  void sync_tournament(const json::JsonValue& result);
  /// Keeps the tournament's one history entry in step with it: added when it
  /// is finished (or ended with games played), updated on corrections,
  /// removed when an undo or a correction reopens it.
  void sync_tournament_history();
  int tournament_history_index() const;  // -1 = not in history
  HttpResponse watches_api(const HttpRequest& req, const std::vector<std::string>& parts,
                           const std::string& body_seconds);
  std::string watches_json();
  void save_paired();
  void forget_watch_seq(const std::string& id);
  /// Compact match state for watches ("s" in watch replies).
  std::string watch_state();
  /// True when no watch token is set, or the request carries it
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
    std::string digit_font = "varsity", digit_style = "bevel_3d";
  } settings_;
  std::string llm_provider_ = "gemini";
  std::string llm_model_;  // "" = the provider's default model
  std::vector<SavedNetwork> networks_;
  std::vector<std::string> history_;  // summary JSON objects, newest first
  bool match_in_history_ = false;     // the newest match entry is the match on the board ("history_open")
  tournament::Tournament tour_;       // persisted ("tournament")
  bool tour_released_ = false;        // persisted ("tournament_board")
  bool starting_game_ = false;        // next_game's own start_match is running
  uint32_t tour_revision_ = 0;

  // memory only
  std::map<std::string, uint64_t> sessions_;  // token -> expiry (monotonic ms)
  std::string watch_token_;                   // secret "watch_token" ("" = open)
  std::vector<WatchSeq> watch_seqs_;      // last applied seq per HTTP watch
  std::vector<WatchSeq> ble_watch_seqs_;  // last applied seq per BLE watch

  // Bluetooth watch link
  struct PairedWatch {
    std::string id;
    int64_t last_seen = 0;  // unix seconds, 0 unknown
  };
  std::vector<PairedWatch> paired_;  // persisted ("watches")
  uint16_t board_code_ = 0;         // persisted ("board_code")
  uint64_t pairing_until_ms_ = 0;
  struct BleConn {
    std::string id;  // after HELLO / PAIR
    bool paired = false;
    uint16_t ack = 0;
    uint8_t result = 0, error = 0;
  };
  std::map<int, BleConn> ble_conns_;
  struct BleSeq {
    uint16_t last16 = 0;
    uint32_t wide = 0;  // the 16-bit seq widened (it wraps after 65535)
  };
  std::map<std::string, BleSeq> ble_seqs_;
  std::string ble_last_state_;
  uint16_t ble_counter_ = 0;
  struct LoginAttempts {
    int failed = 0;
    uint64_t last_fail_ms = 0;
    uint64_t locked_until_ms = 0;
  };
  std::map<std::string, LoginAttempts> login_attempts_;
};

}  // namespace beachref::admin

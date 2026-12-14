// SPDX-License-Identifier: MIT
//
// esp_http_server adapter for admin_core:
//   /, /index.html, /app.js, /style.css   the admin page (gzipped, embedded in the app)
//   /api/v1/events                        Server-Sent Events (async requests, own task)
//   POST /api/v1/firmware                 firmware upload, streamed to flash (ota.cpp)
//   /api/v1/..., /watch                   AdminCore::handle
//   anything else                         redirect to the page (captive portal)
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <strings.h>
#include <memory>
#include <new>
#include <mutex>
#include <string>
#include <vector>

#include "admin_core/refresh_gate.hpp"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.hpp"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "psram_alloc/psram_alloc.hpp"
#include "sdkconfig.h"

// Embedded by CMakeLists.txt (target_add_binary_data ... RENAME_TO).
extern const uint8_t index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const uint8_t index_html_gz_end[] asm("_binary_index_html_gz_end");
extern const uint8_t app_js_gz_start[] asm("_binary_app_js_gz_start");
extern const uint8_t app_js_gz_end[] asm("_binary_app_js_gz_end");
extern const uint8_t style_css_gz_start[] asm("_binary_style_css_gz_start");
extern const uint8_t style_css_gz_end[] asm("_binary_style_css_gz_end");

namespace beachref::web {

namespace {

constexpr size_t kMaxBody = 16 * 1024;

struct Server {
  AdminService* admin = nullptr;
  admin::MatchBackend* match = nullptr;
  Link* link = nullptr;
  admin::Updater* updater = nullptr;
};
Server g;

struct StaticFile {
  const char* path;
  const uint8_t* start;
  const uint8_t* end;
  const char* type;
};

const StaticFile* find_static(const std::string& path) {
  static const StaticFile kFiles[] = {
      {"/", index_html_gz_start, index_html_gz_end, "text/html; charset=utf-8"},
      {"/index.html", index_html_gz_start, index_html_gz_end, "text/html; charset=utf-8"},
      {"/app.js", app_js_gz_start, app_js_gz_end, "text/javascript; charset=utf-8"},
      {"/style.css", style_css_gz_start, style_css_gz_end, "text/css; charset=utf-8"},
  };
  for (const StaticFile& f : kFiles)
    if (path == f.path) return &f;
  return nullptr;
}

const char* status_line(int code) {
  switch (code) {
    case 200: return "200 OK";
    case 301: return "301 Moved Permanently";
    case 302: return "302 Found";
    case 400: return "400 Bad Request";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 408: return "408 Request Timeout";
    case 409: return "409 Conflict";
    case 413: return "413 Content Too Large";
    case 415: return "415 Unsupported Media Type";
    case 429: return "429 Too Many Requests";
    case 503: return "503 Service Unavailable";
    default: return "500 Internal Server Error";
  }
}

const char* method_name(int m) {
  switch (m) {
    case HTTP_GET: return "GET";
    case HTTP_POST: return "POST";
    case HTTP_PUT: return "PUT";
    case HTTP_DELETE: return "DELETE";
    default: return "OTHER";
  }
}

std::string header(httpd_req_t* req, const char* name) {
  const size_t len = httpd_req_get_hdr_value_len(req, name);
  if (len == 0) return {};
  std::string v(len + 1, '\0');
  if (httpd_req_get_hdr_value_str(req, name, v.data(), v.size()) != ESP_OK) return {};
  v.resize(len);
  return v;
}

esp_err_t send_json_error(httpd_req_t* req, int code, const char* msg) {
  httpd_resp_set_status(req, status_line(code));
  httpd_resp_set_type(req, "application/json");
  std::string body = std::string(R"({"ok":false,"error":")") + msg + "\"}";
  return httpd_resp_send(req, body.data(), static_cast<ssize_t>(body.size()));
}

esp_err_t serve_static(httpd_req_t* req, const StaticFile& f) {
  httpd_resp_set_type(req, f.type);
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, reinterpret_cast<const char*>(f.start), f.end - f.start);
}

/// Captive portal: phones probe fixed URLs on other hosts; anything that is
/// not ours goes to the admin page. iOS needs a body to show the portal.
/// An address as text, IPv4-mapped IPv6 ("::ffff:4.3.2.2") shown as plain
/// IPv4 (the server's sockets are IPv6, lwIP with IPv6 on). "" if unknown.
std::string addr_text(const sockaddr_storage& addr) {
  char buf[INET6_ADDRSTRLEN] = {};
  const char* text = nullptr;
  if (addr.ss_family == AF_INET)
    text = inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(&addr)->sin_addr, buf, sizeof buf);
  else if (addr.ss_family == AF_INET6)
    text = inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6*>(&addr)->sin6_addr, buf, sizeof buf);
  if (!text) return {};
  constexpr const char kMapped[] = "::ffff:";
  constexpr std::size_t kMappedLen = sizeof kMapped - 1;
  if (strncasecmp(buf, kMapped, kMappedLen) == 0 && std::strchr(buf + kMappedLen, '.')) return buf + kMappedLen;
  return buf;
}

/// The board's own address on this connection (the one the client dialled).
std::string local_text(int fd) {
  sockaddr_storage addr{};
  socklen_t len = sizeof addr;
  if (fd < 0 || getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return {};
  return addr_text(addr);
}

esp_err_t redirect_to_page(httpd_req_t* req) {
  const std::string host = header(req, "Host");
  const std::string host_only = host.substr(0, host.rfind(':') == std::string::npos ? host.size() : host.rfind(':'));
  // Ours: our name, or the address this connection came in on (typed by
  // hand: the STA IP or 4.3.2.1), not just any IP-looking host.
  const bool ours = host.empty() || host_only == kSetupIpText || host.rfind(CONFIG_BEACHREF_HOSTNAME, 0) == 0 ||
                    host_only == local_text(httpd_req_to_sockfd(req));
  // Which connectivity probes phones send (Android generate_204, Apple
  // hotspot-detect, Windows connecttest, ...): each host once per boot.
  if (!ours) {
    static std::mutex seen_mu;
    static std::vector<std::string> seen;
    std::lock_guard<std::mutex> lock(seen_mu);
    if (seen.size() < 24 && std::find(seen.begin(), seen.end(), host) == seen.end()) {
      seen.push_back(host);
      ESP_LOGI(kTag, "captive probe: %s%s (%s) -> sign-in page", host.c_str(), req->uri,
               g.link->ap_active() ? "setup hotspot on" : "setup hotspot off");
    }
  }
  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", ours || !g.link->ap_active() ? "/" : kSetupUrl);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_sendstr(req, "<a href=\"/\">BeachRef setup</a>");
}

/// The peer's address as text ("" if unknown). The server's sockets are IPv6
/// (lwIP with IPv6 on), so IPv4 peers arrive as "::ffff:4.3.2.2": shown and
/// compared as plain IPv4.
std::string peer_text(int fd) {
  sockaddr_storage addr{};
  socklen_t len = sizeof addr;
  if (fd < 0 || getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return {};
  return addr_text(addr);
}

/// Setup hotspot clients (4.3.2.x): connections and requests, the first
/// 40 per boot, to see what a phone's captive-portal check does.
constexpr int kHotspotLogs = 40;
std::atomic<int> g_hotspot_logs{0};
bool on_hotspot(int fd) {
  return peer_text(fd).compare(0, std::strlen(kSetupNetText), kSetupNetText) == 0;
}

esp_err_t on_open(httpd_handle_t /*hd*/, int fd) {
  if (g_hotspot_logs.load() < kHotspotLogs && on_hotspot(fd) && g_hotspot_logs++ < kHotspotLogs)
    ESP_LOGI(kTag, "setup hotspot: connection %d", fd);
  return ESP_OK;
}

void log_hotspot_request(httpd_req_t* req) {
  if (g_hotspot_logs.load() >= kHotspotLogs) return;  // no address lookups once the log is full
  const int fd = httpd_req_to_sockfd(req);
  if (!on_hotspot(fd)) return;
  if (g_hotspot_logs++ < kHotspotLogs)
    ESP_LOGI(kTag, "setup hotspot: %s %s%s on %d", http_method_str(static_cast<http_method>(req->method)),
             header(req, "Host").c_str(), req->uri, fd);
}

std::string peer_ip(httpd_req_t* req) { return peer_text(httpd_req_to_sockfd(req)); }

// ---- Server-Sent Events ----------------------------------------------------------

struct EventClient {
  httpd_req_t* req;
  bool started = false;
  std::string last;
  uint64_t last_send_ms = 0;
};
std::mutex g_events_mu;
std::vector<EventClient> g_events;
size_t g_events_active = 0;

bool send_chunk(httpd_req_t* req, const std::string& s) {
  return httpd_resp_send_chunk(req, s.data(), static_cast<ssize_t>(s.size())) == ESP_OK;
}

void events_task(void*) {
  mem::prefer_psram_for_this_task();  // status JSON: keep it out of internal RAM
  admin::RefreshGate gate;             // a change at once, else once a second (the clock)
  std::string status;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(250));
    std::vector<EventClient> clients;
    {
      std::lock_guard<std::mutex> lock(g_events_mu);
      if (g_events.empty()) continue;
      clients.swap(g_events);
    }
    const uint64_t t = now_ms();
    bool fresh = gate.due(g.match->revision(), t);
    for (const EventClient& c : clients) fresh = fresh || !c.started;  // a new page gets the status now
    if (fresh) status = g.match->status_json();
    std::vector<EventClient> alive;
    size_t closed = 0;
    for (EventClient& c : clients) {
      bool ok = true;
      if (!c.started) {
        httpd_resp_set_type(c.req, "text/event-stream");
        httpd_resp_set_hdr(c.req, "Cache-Control", "no-store");
        c.started = true;
      }
      if (status != c.last) {
        ok = send_chunk(c.req, "data: {\"status\":" + status + "}\n\n");
        c.last = status;
        c.last_send_ms = t;
      } else if (t - c.last_send_ms >= 5000) {
        ok = send_chunk(c.req, ": keep-alive\n\n");  // detects closed connections too
        c.last_send_ms = t;
      }
      if (ok) {
        alive.push_back(std::move(c));
      } else {
        // A failed or partial chunk leaves the stream out of step: end the
        // connection, not only this request. shutdown() now, while this
        // request still owns the socket; the server then closes the session
        // itself. (httpd_sess_trigger_close() goes by socket number later,
        // when the number may already belong to the next connection.)
        const int fd = httpd_req_to_sockfd(c.req);
        if (fd >= 0) shutdown(fd, SHUT_RDWR);
        httpd_req_async_handler_complete(c.req);
        ++closed;
      }
    }
    std::lock_guard<std::mutex> lock(g_events_mu);
    g_events_active -= closed;
    for (EventClient& c : alive) g_events.push_back(std::move(c));
  }
}

esp_err_t start_events(httpd_req_t* req) {
  {
    std::lock_guard<std::mutex> lock(g_events_mu);
    if (g_events_active >= static_cast<size_t>(CONFIG_BEACHREF_EVENT_CLIENTS))
      return send_json_error(req, 503, "too many live views, close one");
    ++g_events_active;
  }
  httpd_req_t* copy = nullptr;
  if (httpd_req_async_handler_begin(req, &copy) != ESP_OK) {
    std::lock_guard<std::mutex> lock(g_events_mu);
    --g_events_active;
    return send_json_error(req, 500, "async failed");
  }
  // One task serves every live view: a client that stopped reading (phone
  // gone, half-open socket) may hold it 1 s per send, not the server's 5 s.
  if (const int fd = httpd_req_to_sockfd(copy); fd >= 0) {
    timeval tv{};
    tv.tv_sec = 1;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  }
  std::lock_guard<std::mutex> lock(g_events_mu);
  g_events.push_back(EventClient{copy, false, std::string(), 0});
  return ESP_OK;
}

esp_err_t send_response(httpd_req_t* req, const admin::HttpResponse& r) {
  httpd_resp_set_status(req, status_line(r.status));
  httpd_resp_set_type(req, r.content_type.c_str());
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  for (const auto& h : r.headers) httpd_resp_set_hdr(req, h.first.c_str(), h.second.c_str());  // r outlives send
  return httpd_resp_send(req, r.body.data(), static_cast<ssize_t>(r.body.size()));
}

/// Answers and drops the connection without reading the request body: the
/// server would otherwise read and discard all of it (megabytes for a
/// firmware image) on its only task. A client still sending may see the
/// connection reset instead of the answer.
esp_err_t refuse_and_close(httpd_req_t* req, const admin::HttpResponse& r) {
  httpd_resp_set_hdr(req, "Connection", "close");
  send_response(req, r);
  return ESP_FAIL;  // httpd closes the socket
}

// ---- firmware upload ---------------------------------------------------------------------

/// The image (megabytes) goes to flash in 4 KB pieces as it arrives; the
/// checks and the answer are admin_core's. Refused before any data is read
/// (no PIN, too big for the slot, an update running): answered and closed.
/// Refused while streaming (not an app image, ...): answered normally, so the
/// page shows why; the server reads and drops the rest (at most the slot
/// size, checked first).
esp_err_t upload_firmware(httpd_req_t* req, const std::string& target) {
  admin::HttpRequest head;
  head.method = "POST";
  head.target = target;
  head.client_id = peer_ip(req);
  for (const char* h : {"Content-Type", "Cookie"}) {
    std::string v = header(req, h);
    if (!v.empty()) head.headers.push_back({h, std::move(v)});
  }
  admin::HttpResponse refusal;
  if (!g.admin->firmware_upload_allowed(head, &refusal)) return refuse_and_close(req, refusal);

  constexpr size_t kChunk = 4096;
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kChunk]);
  if (!buf) {
    httpd_resp_set_hdr(req, "Connection", "close");
    send_json_error(req, 503, "out of memory");
    return ESP_FAIL;
  }
  admin::FirmwareUpload upload(g.updater);
  using Result = admin::FirmwareUpload::Result;
  Result r = upload.begin(req->content_len);
  if (r != Result::Ok) {
    ESP_LOGW(kTag, "firmware upload refused: %s", upload.error().c_str());
    return refuse_and_close(req, g.admin->firmware_result(upload, r));
  }
  size_t left = req->content_len;
  int timeouts = 0;
  while (r == Result::Ok && left > 0) {
    const int n = httpd_req_recv(req, reinterpret_cast<char*>(buf.get()), left < kChunk ? left : kChunk);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      if (++timeouts <= 3) continue;  // a slow phone; the upload aborts after ~20 s of silence
      send_json_error(req, 408, "upload stalled");
      return ESP_FAIL;
    }
    if (n <= 0) return ESP_FAIL;  // connection closed: ~FirmwareUpload drops the image
    timeouts = 0;
    left -= static_cast<size_t>(n);
    r = upload.feed(buf.get(), static_cast<size_t>(n));
  }
  if (r == Result::Ok) r = upload.finish();
  if (r != Result::Ok) ESP_LOGW(kTag, "firmware upload refused: %s", upload.error().c_str());
  return send_response(req, g.admin->firmware_result(upload, r));
}

// ---- the one handler ---------------------------------------------------------------------

esp_err_t handle(httpd_req_t* req) {
  // Request bodies, JSON trees and the admin core's data (match history)
  // go to PSRAM. Flash access from here is fine: the httpd stack is internal.
  mem::prefer_psram_for_this_task();
  const std::string target = req->uri;
  const std::string path = target.substr(0, target.find('?'));
  log_hotspot_request(req);

  if (req->method == HTTP_GET) {
    if (const StaticFile* f = find_static(path)) return serve_static(req, *f);
    if (path == "/api/v1/events") return start_events(req);
  }
  const bool api = path.rfind("/api/v1/", 0) == 0 || path == "/watch";
  if (!api) {
    if (req->method == HTTP_GET) return redirect_to_page(req);
    return send_json_error(req, 404, "not found");
  }

  if (path == "/api/v1/firmware" && req->method == HTTP_POST) return upload_firmware(req, target);
  if (req->content_len > kMaxBody) {
    httpd_resp_set_hdr(req, "Connection", "close");
    send_json_error(req, 413, "body too large");
    return ESP_FAIL;  // closed, not drained
  }
  admin::HttpRequest ar;
  ar.method = method_name(req->method);
  ar.target = target;
  ar.client_id = peer_ip(req);
  ar.body.resize(req->content_len);
  size_t got = 0;
  while (got < req->content_len) {
    const int n = httpd_req_recv(req, ar.body.data() + got, req->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      send_json_error(req, 408, "request timeout");
      return ESP_FAIL;
    }
    if (n <= 0) return ESP_FAIL;  // connection closed
    got += static_cast<size_t>(n);
  }
  for (const char* h : {"Content-Type", "Cookie", "X-BeachRef-Token"}) {
    std::string v = header(req, h);
    if (!v.empty()) ar.headers.push_back({h, std::move(v)});
  }

  return send_response(req, g.admin->handle(ar));
}

}  // namespace

bool start_http_server(AdminService* admin, admin::MatchBackend* match, Link* link, admin::Updater* updater) {
  g.admin = admin;
  g.match = match;
  g.link = link;
  g.updater = updater;

  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.stack_size = 8192;  // JSON + PBKDF2 for the PIN
  config.uri_match_fn = httpd_uri_match_wildcard;
  config.max_open_sockets = 10;
  config.lru_purge_enable = true;  // phones open many connections
  config.open_fn = on_open;
  config.core_id = 0;              // keep the display task (core 1) undisturbed
  httpd_handle_t server = nullptr;
  if (httpd_start(&server, &config) != ESP_OK) {
    ESP_LOGE(kTag, "HTTP server failed to start");
    return false;
  }
  for (httpd_method_t m : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
    httpd_uri_t uri{};
    uri.uri = "/*";
    uri.method = m;
    uri.handler = handle;
    httpd_register_uri_handler(server, &uri);
  }
  // Probes for captive-portal detection flood the log otherwise.
  esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
  esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
  esp_log_level_set("httpd_parse", ESP_LOG_WARN);  // malformed requests (setup hotspot checks)
  // Stack in PSRAM: it reads the status under the admin lock and writes
  // sockets, never flash.
  if (xTaskCreatePinnedToCoreWithCaps(events_task, "sse", 4096, nullptr, 3, nullptr, tskNO_AFFINITY,
                                      MALLOC_CAP_SPIRAM) != pdPASS) {
    ESP_LOGE(kTag, "cannot start the event stream task");
    httpd_stop(server);
    return false;
  }
  ESP_LOGI(kTag, "HTTP server on port %d", config.server_port);
  return true;
}

}  // namespace beachref::web

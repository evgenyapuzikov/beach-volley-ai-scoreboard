// SPDX-License-Identifier: MIT
//
// Device Wi-Fi: one task feeds radio events and a 1 s tick into the pure
// admin::WifiPolicy (host-tested) and executes the actions it returns.
#include "sdkconfig.h"

#if !CONFIG_BEACHREF_TARGET_QEMU

#include <algorithm>
#include <cstring>
#include <map>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.hpp"
#include "psram_alloc/psram_alloc.hpp"
#include "sdkconfig.h"

namespace beachref::web {

namespace {

constexpr const char* kApIpText = kSetupIpText;

/// Setup hotspot: which address a phone got (captive-portal checks).
void on_ap_ip_assigned(void* /*arg*/, esp_event_base_t /*base*/, int32_t /*id*/, void* data) {
  const auto* a = static_cast<const ip_event_assigned_ip_to_client_t*>(data);
  char ip[16];
  esp_ip4addr_ntoa(&a->ip, ip, sizeof ip);
  ESP_LOGI(kTag, "setup hotspot: a phone got %s (DNS: this board)", ip);
}

void on_wifi_event(void* arg, esp_event_base_t base, int32_t id, void* data) {
  auto* self = static_cast<WifiManager*>(arg);
  WifiManager::Event e{};
  if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    e.type = WifiManager::Ev::ScanDone;  // the records are read on the manager task
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    e.type = WifiManager::Ev::Disconnected;
    e.reason = static_cast<const wifi_event_sta_disconnected_t*>(data)->reason;
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    e.type = WifiManager::Ev::GotIp;
    const auto* got = static_cast<const ip_event_got_ip_t*>(data);
    esp_ip4addr_ntoa(&got->ip_info.ip, e.text, sizeof e.text);
  } else {
    return;
  }
  self->post(e);
}

std::string hostname_local() { return std::string(CONFIG_BEACHREF_HOSTNAME) + ".local"; }

}  // namespace

bool WifiManager::start(const std::vector<admin::SavedNetwork>& saved) {
  admin::WifiPolicy::Timing timing;
  timing.connect_window_ms = static_cast<uint64_t>(CONFIG_BEACHREF_WIFI_CONNECT_WINDOW_S) * 1000u;
  policy_ = admin::WifiPolicy(timing);
  {
    std::lock_guard<std::mutex> lock(mu_);
    pending_ = saved;
    status_.hostname = hostname_local();
  }

  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;  // already created
  }
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "netif/event loop: %s", esp_err_to_name(err));
    return false;
  }
  sta_netif_ = esp_netif_create_default_wifi_sta();
  ap_netif_ = esp_netif_create_default_wifi_ap();
  esp_netif_set_hostname(sta_netif_, CONFIG_BEACHREF_HOSTNAME);
  // Setup hotspot at 4.3.2.1/24 (see kSetupIp); DHCP hands out 4.3.2.2.. and
  // this board as router and DNS.
  {
    esp_netif_ip_info_t ip{};
    esp_netif_set_ip4_addr(&ip.ip, kSetupIp[0], kSetupIp[1], kSetupIp[2], kSetupIp[3]);
    esp_netif_set_ip4_addr(&ip.gw, kSetupIp[0], kSetupIp[1], kSetupIp[2], kSetupIp[3]);
    esp_netif_set_ip4_addr(&ip.netmask, 255, 255, 255, 0);
    esp_netif_dhcps_stop(ap_netif_);
    if (esp_netif_set_ip_info(ap_netif_, &ip) != ESP_OK) ESP_LOGW(kTag, "setup hotspot: cannot set %s", kSetupIpText);
    esp_netif_dhcps_start(ap_netif_);
  }

  // No DHCP option 114 (RFC 8910): it names a captive portal *API* (RFC 8908,
  // HTTPS, JSON), which phones that honour it query instead of their usual
  // probe; our plain http:// page kept the sign-in page from popping up. The
  // catch-all DNS and the redirect in http_server.cpp answer the probes.

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  err = esp_wifi_init(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "esp_wifi_init: %s", esp_err_to_name(err));
    return false;
  }
  // Saved networks live in admin_core's store; don't let the driver keep its own copy.
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_wifi_event, this, nullptr);
  esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, on_wifi_event, this, nullptr);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, this, nullptr);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT, on_ap_ip_assigned, nullptr, nullptr);
  esp_wifi_set_mode(WIFI_MODE_STA);
  err = esp_wifi_start();
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "esp_wifi_start: %s", esp_err_to_name(err));
    return false;
  }

  queue_ = xQueueCreate(16, sizeof(Event));
  if (!queue_ || xTaskCreate(task_entry, "wifi_mgr", 4096, this, 4, nullptr) != pdPASS) {
    ESP_LOGE(kTag, "cannot start the Wi-Fi manager task");
    return false;
  }
  Event e{};
  e.type = Ev::Start;
  post(e);
  return true;
}

void WifiManager::post(const Event& e) {
  if (queue_ && xQueueSend(queue_, &e, 0) != pdTRUE) ESP_LOGW(kTag, "Wi-Fi event queue full");
}

void WifiManager::task_entry(void* self) { static_cast<WifiManager*>(self)->task(); }

void WifiManager::task() {
  mem::prefer_psram_for_this_task();
  int clients = 0;  // phones on the setup hotspot (kept while the radio is busy)
  for (;;) {
    Event e;
    if (xQueueReceive(queue_, &e, pdMS_TO_TICKS(1000)) == pdTRUE) handle(e);
    if (ap_active()) {
      std::unique_lock<std::mutex> radio(radio_mu_, std::try_to_lock);
      wifi_sta_list_t list{};
      if (radio.owns_lock() && esp_wifi_ap_get_sta_list(&list) == ESP_OK) clients = list.num;
    } else {
      clients = 0;
    }
    execute(policy_.tick(now_ms(), clients));
  }
}

void WifiManager::handle(const Event& e) {
  const uint64_t t = now_ms();
  switch (e.type) {
    case Ev::Start:
    case Ev::NetworksChanged: {
      std::vector<admin::SavedNetwork> nets;
      {
        std::lock_guard<std::mutex> lock(mu_);
        nets = pending_;
      }
      execute(e.type == Ev::Start ? policy_.start(nets, t) : policy_.networks_changed(nets, t));
      break;
    }
    case Ev::GotIp: {
      own_disconnect_ = false;  // a new link: an old disconnect of ours is over
      const std::string ssid = policy_.ssid();
      execute(policy_.connected(ssid, t));
      bool first_sntp = false;
      {
        std::lock_guard<std::mutex> lock(mu_);
        connected_ = true;
        status_.connected_ssid = ssid;
        status_.ip = e.text;
        first_sntp = !sntp_started_;
        sntp_started_ = true;
      }
      ESP_LOGI(kTag, "connected to \"%s\", IP %s", ssid.c_str(), e.text);
      if (deps_.link_state) deps_.link_state(LinkState::Connected);
      if (deps_.show_text) deps_.show_text(hostname_local() + "  " + e.text, 15);
      if (first_sntp) {
        // History timestamps; the RTC chip takes over at bring-up (offline too).
        esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        esp_netif_sntp_init(&sntp);
      }
      break;
    }
    case Ev::ScanDone:
      collect_scan();
      break;
    case Ev::Disconnected: {
      // Our own esp_wifi_disconnect() (e.g. the network in use was deleted)
      // also ends up here: the link is down, but it is not a failure. The
      // network leaving us (a phone hotspot switched off, any reason code)
      // is one: retry, then the setup hotspot.
      // The reason first: another disconnect queued before ours must not
      // use up the flag.
      const bool own = e.reason == WIFI_REASON_ASSOC_LEAVE && own_disconnect_.exchange(false);
      if (!own) ESP_LOGI(kTag, "Wi-Fi \"%s\" not available (reason %u)", policy_.ssid().c_str(), e.reason);
      {
        std::lock_guard<std::mutex> lock(mu_);
        connected_ = false;
        status_.connected_ssid.clear();
        status_.ip.clear();
      }
      if (!own) execute(policy_.connect_failed(t));
      if (deps_.link_state) deps_.link_state(ap_active() ? LinkState::Setup : LinkState::Connecting);
      break;
    }
  }
}

void WifiManager::execute(const std::vector<admin::WifiAction>& actions) {
  using Kind = admin::WifiAction::Kind;
  for (const admin::WifiAction& a : actions) {
    switch (a.kind) {
      case Kind::Connect:
        connect(a.ssid);
        break;
      case Kind::Disconnect: {
        std::lock_guard<std::mutex> radio(radio_mu_);
        own_disconnect_ = true;
        if (esp_wifi_disconnect() != ESP_OK) own_disconnect_ = false;
        break;
      }
      case Kind::StartAp:
        set_ap(true);
        break;
      case Kind::StopAp:
        set_ap(false);
        break;
    }
  }
}

void WifiManager::connect(const std::string& ssid) {
  std::string password;
  secrets_->get("wifi_pw:" + ssid, &password);
  wifi_config_t cfg{};
  // SSID up to 32 bytes (no terminator needed at full length); password up to
  // 63 (admin_core validates both), so the zeroed config stays terminated.
  std::memcpy(cfg.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof cfg.sta.ssid));
  std::memcpy(cfg.sta.password, password.data(), std::min(password.size(), sizeof cfg.sta.password - 1));
  cfg.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
  cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
  cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
  cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;  // WPA3 phone hotspots
  ESP_LOGI(kTag, "connecting to \"%s\"", ssid.c_str());
  {
    std::lock_guard<std::mutex> radio(radio_mu_);
    // On a rejected config the radio still has the previous network: do not
    // join that one instead (the policy tries again or moves on).
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) {
      ESP_LOGW(kTag, "esp_wifi_set_config(\"%s\"): %s", ssid.c_str(), esp_err_to_name(err));
      return;
    }
    err = esp_wifi_connect();
    if (err != ESP_OK) ESP_LOGW(kTag, "esp_wifi_connect: %s", esp_err_to_name(err));
  }
  if (deps_.link_state && !ap_active()) deps_.link_state(LinkState::Connecting);  // not under the radio lock
}

void WifiManager::set_ap(bool on) {
  {
    std::lock_guard<std::mutex> radio(radio_mu_);
    if (on) {
      esp_wifi_set_mode(WIFI_MODE_APSTA);
      wifi_config_t ap{};
      const size_t n = std::min(std::strlen(CONFIG_BEACHREF_SETUP_AP_SSID), sizeof ap.ap.ssid);
      std::memcpy(ap.ap.ssid, CONFIG_BEACHREF_SETUP_AP_SSID, n);
      ap.ap.ssid_len = static_cast<uint8_t>(n);
      ap.ap.authmode = WIFI_AUTH_OPEN;  // decided: open setup hotspot, no password
      ap.ap.max_connection = 4;
      ap.ap.channel = 1;  // with a station link the AP follows the station's channel
      esp_wifi_set_config(WIFI_IF_AP, &ap);
    } else {
      esp_wifi_set_mode(WIFI_MODE_STA);
    }
  }
  bool connected = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    ap_ = on;
    connected = connected_;
  }
  ESP_LOGI(kTag, "setup hotspot \"%s\" %s", CONFIG_BEACHREF_SETUP_AP_SSID, on ? "on" : "off");
  if (on && !connected) {
    if (deps_.link_state) deps_.link_state(LinkState::Setup);
    if (deps_.show_text)
      deps_.show_text(std::string("WI-FI SETUP: JOIN ") + CONFIG_BEACHREF_SETUP_AP_SSID + ", OPEN " + kApIpText, 30);
  }
}

bool WifiManager::ap_active() {
  std::lock_guard<std::mutex> lock(mu_);
  return ap_;
}

void WifiManager::ap_address(uint8_t out[4]) {
  esp_netif_ip_info_t info{};
  esp_netif_get_ip_info(ap_netif_, &info);
  std::memcpy(out, &info.ip.addr, 4);  // stored in network byte order
}

admin::WifiStatus WifiManager::status(const std::vector<admin::SavedNetwork>&) {
  std::lock_guard<std::mutex> lock(mu_);
  admin::WifiStatus s = status_;
  s.mode = ap_ && !connected_ ? "ap" : "sta";
  if (!connected_ && ap_) s.ip = kApIpText;
  return s;
}

/// Scans run in the background (~2-3 s): the web server answers at once with
/// the last results and "scanning"; the page asks again until it is done.
std::vector<admin::ScanResult> WifiManager::scan() {
  constexpr uint64_t kFreshMs = 5000;   // newer results are returned as they are
  constexpr uint64_t kGiveUpMs = 15000;  // a scan without SCAN_DONE
  const uint64_t t = now_ms();
  bool start = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (scan_running_ && t - scan_started_ms_ > kGiveUpMs) scan_running_ = false;
    start = !scan_running_ && (scan_done_ms_ == 0 || t - scan_done_ms_ > kFreshMs);
    if (start) {
      scan_running_ = true;
      scan_started_ms_ = t;
    }
  }
  if (start) {
    esp_err_t err;
    {
      std::lock_guard<std::mutex> radio(radio_mu_);
      wifi_scan_config_t cfg{};
      err = esp_wifi_scan_start(&cfg, /*block=*/false);
    }
    if (err != ESP_OK) {
      ESP_LOGW(kTag, "scan: %s", esp_err_to_name(err));  // e.g. while connecting
      std::lock_guard<std::mutex> lock(mu_);
      scan_running_ = false;
    }
  }
  std::lock_guard<std::mutex> lock(mu_);
  return scan_results_;
}

bool WifiManager::scanning() {
  std::lock_guard<std::mutex> lock(mu_);
  return scan_running_;
}

/// SCAN_DONE (manager task): the records, one entry per SSID (strongest),
/// hidden networks left out, strongest first.
void WifiManager::collect_scan() {
  std::vector<wifi_ap_record_t> records(20);
  uint16_t n = static_cast<uint16_t>(records.size());
  esp_err_t err;
  {
    std::lock_guard<std::mutex> radio(radio_mu_);
    err = esp_wifi_scan_get_ap_records(&n, records.data());
    esp_wifi_clear_ap_list();  // more than 20 found: free the rest too
  }
  records.resize(err == ESP_OK ? n : 0);
  std::map<std::string, admin::ScanResult> best;
  for (const wifi_ap_record_t& r : records) {
    const std::string ssid(reinterpret_cast<const char*>(r.ssid),
                           strnlen(reinterpret_cast<const char*>(r.ssid), sizeof r.ssid));
    if (ssid.empty()) continue;
    auto it = best.find(ssid);
    if (it == best.end() || r.rssi > it->second.rssi) best[ssid] = {ssid, r.rssi, r.authmode != WIFI_AUTH_OPEN};
  }
  std::vector<admin::ScanResult> out;
  for (auto& kv : best) out.push_back(kv.second);
  std::sort(out.begin(), out.end(),
            [](const admin::ScanResult& a, const admin::ScanResult& b) { return a.rssi > b.rssi; });
  std::lock_guard<std::mutex> lock(mu_);
  if (err == ESP_OK) scan_results_ = std::move(out);
  scan_running_ = false;
  scan_done_ms_ = now_ms();
}

void WifiManager::networks_changed(const std::vector<admin::SavedNetwork>& saved) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    pending_ = saved;
  }
  Event e{};
  e.type = Ev::NetworksChanged;
  post(e);
}

}  // namespace beachref::web

#endif  // !CONFIG_BEACHREF_TARGET_QEMU

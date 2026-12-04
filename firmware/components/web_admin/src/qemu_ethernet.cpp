// SPDX-License-Identifier: MIT
//
// QEMU build only: the network link is QEMU's emulated OpenCores Ethernet MAC
// with DHCP from QEMU's user-mode network (usually 10.0.2.15). There is no
// radio, so no saved-network handling, scan or setup hotspot; everything on
// top (HTTP server, admin page, REST API, NVS, LittleFS, SNTP, mDNS) is the
// board's own code. Port 80 is reached from the host through QEMU's hostfwd
// (firmware/tools/qemu.py).
#include "sdkconfig.h"

#if CONFIG_BEACHREF_TARGET_QEMU

#include "esp_eth_driver.h"
#include "esp_eth_mac_openeth.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "internal.hpp"

namespace beachref::web {

namespace {

void on_ip_event(void* arg, esp_event_base_t, int32_t, void* data) {
  const auto* got = static_cast<const ip_event_got_ip_t*>(data);
  char ip[20];
  esp_ip4addr_ntoa(&got->ip_info.ip, ip, sizeof ip);
  static_cast<QemuEthernet*>(arg)->on_got_ip(ip);
}

}  // namespace

bool QemuEthernet::start(const std::vector<admin::SavedNetwork>&) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    status_.hostname = std::string(CONFIG_BEACHREF_HOSTNAME) + ".local";
  }
  esp_err_t err = esp_netif_init();
  if (err == ESP_OK) {
    err = esp_event_loop_create_default();
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;
  }
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "netif/event loop: %s", esp_err_to_name(err));
    return false;
  }
  esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
  esp_netif_t* netif = esp_netif_new(&netif_cfg);
  esp_netif_set_hostname(netif, CONFIG_BEACHREF_HOSTNAME);

  eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
  phy_cfg.reset_gpio_num = -1;  // emulated PHY; the default GPIO 5 is a HUB75 pin on the board
  phy_cfg.autonego_timeout_ms = 100;
  esp_eth_mac_t* mac = esp_eth_mac_new_openeth(&mac_cfg);
  esp_eth_phy_t* phy = esp_eth_phy_new_generic(&phy_cfg);
  esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
  esp_eth_handle_t eth = nullptr;
  if (!mac || !phy || esp_eth_driver_install(&eth_cfg, &eth) != ESP_OK) {
    ESP_LOGE(kTag, "QEMU Ethernet driver failed to start");
    return false;
  }
  esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip_event, this, nullptr);
  if (deps_.link_state) deps_.link_state(LinkState::Connecting);
  err = esp_eth_start(eth);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "esp_eth_start: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(kTag, "QEMU build: Ethernet instead of Wi-Fi (no setup hotspot)");
  return true;
}

void QemuEthernet::on_got_ip(const char* ip) {
  bool first = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    status_.connected_ssid = "QEMU Ethernet";
    status_.ip = ip;
    first = !sntp_started_;
    sntp_started_ = true;
  }
  ESP_LOGI(kTag, "QEMU Ethernet up, IP %s", ip);
  if (deps_.link_state) deps_.link_state(LinkState::Connected);
  if (deps_.show_text) deps_.show_text(std::string(CONFIG_BEACHREF_HOSTNAME) + ".local  " + ip, 15);
  if (first) {
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&sntp);
  }
}

admin::WifiStatus QemuEthernet::status(const std::vector<admin::SavedNetwork>&) {
  std::lock_guard<std::mutex> lock(mu_);
  return status_;
}

}  // namespace beachref::web

#endif  // CONFIG_BEACHREF_TARGET_QEMU

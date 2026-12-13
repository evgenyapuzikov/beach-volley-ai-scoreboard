// SPDX-License-Identifier: MIT
//
// Captive-portal DNS on UDP port 53: while the setup hotspot is on, every
// name resolves to the board (packet logic: admin_core/dns_reply, host-tested).
#include "sdkconfig.h"

#if !CONFIG_BEACHREF_TARGET_QEMU

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "admin_core/dns_reply.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.hpp"
#include "lwip/sockets.h"
#include "psram_alloc/psram_alloc.hpp"

namespace beachref::web {

namespace {

/// "connectivitycheck.gstatic.com" from a query (labels after the 12-byte
/// header); empty when malformed.
std::string query_name(const uint8_t* q, int len) {
  std::string name;
  for (int pos = 12; pos < len;) {
    const int l = q[pos];
    if (l == 0) return name;
    if (l > 63 || pos + 1 + l > len) return {};
    if (!name.empty()) name += '.';
    name.append(reinterpret_cast<const char*>(q + pos + 1), static_cast<std::size_t>(l));
    pos += 1 + l;
  }
  return {};
}

void dns_task(void* arg) {
  mem::prefer_psram_for_this_task();  // the reply buffer
  auto* wifi = static_cast<WifiManager*>(arg);
  const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(53);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (sock < 0 || bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    ESP_LOGE(kTag, "captive DNS: cannot bind UDP 53");
    if (sock >= 0) close(sock);
    for (;;) vTaskSuspend(nullptr);  // made with caps: not vTaskDelete
  }
  uint8_t buf[512];
  std::vector<uint8_t> reply;
  std::vector<std::string> seen;
  for (;;) {
    sockaddr_in from{};
    socklen_t from_len = sizeof from;
    const int n = recvfrom(sock, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
    if (n <= 0 || !wifi->ap_active()) continue;  // only the hotspot gets answers
    std::array<uint8_t, 4> ip{};
    wifi->ap_address(ip.data());
    if (admin::captive_dns_reply(buf, static_cast<size_t>(n), ip, &reply)) {
      sendto(sock, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr*>(&from), from_len);
      // Which names phones look up (each once per boot): captive-portal checks.
      const std::string name = query_name(buf, n);
      if (!name.empty() && seen.size() < 32 && std::find(seen.begin(), seen.end(), name) == seen.end()) {
        seen.push_back(name);
        ESP_LOGI(kTag, "captive DNS: %s -> this board", name.c_str());
      }
    }
  }
}

}  // namespace

bool start_dns_server(WifiManager* wifi) {
  // Stack in PSRAM: sockets only, never flash.
  if (xTaskCreatePinnedToCoreWithCaps(dns_task, "captive_dns", 3072, wifi, 3, nullptr, tskNO_AFFINITY,
                                      MALLOC_CAP_SPIRAM) != pdPASS) {
    ESP_LOGE(kTag, "cannot start the captive DNS task");
    return false;
  }
  return true;
}

}  // namespace beachref::web

#endif  // !CONFIG_BEACHREF_TARGET_QEMU

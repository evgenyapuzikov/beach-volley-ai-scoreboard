// SPDX-License-Identifier: MIT
//
// Captive-portal DNS on UDP port 53: while the setup hotspot is on, every
// name resolves to the board (packet logic: admin_core/dns_reply, host-tested).
#include "sdkconfig.h"

#if !CONFIG_BEACHREF_TARGET_QEMU

#include <array>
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
  for (;;) {
    sockaddr_in from{};
    socklen_t from_len = sizeof from;
    const int n = recvfrom(sock, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
    if (n <= 0 || !wifi->ap_active()) continue;  // only the hotspot gets answers
    std::array<uint8_t, 4> ip{};
    wifi->ap_address(ip.data());
    if (admin::captive_dns_reply(buf, static_cast<size_t>(n), ip, &reply))
      sendto(sock, reply.data(), reply.size(), 0, reinterpret_cast<sockaddr*>(&from), from_len);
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

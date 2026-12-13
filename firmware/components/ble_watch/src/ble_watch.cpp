// SPDX-License-Identifier: MIT
#include "ble_watch/ble_watch.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "psram_alloc/psram_alloc.hpp"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

namespace beachref::ble {

namespace {

constexpr const char* kTag = "ble";
constexpr uint16_t kCompanyId = 0xFFFF;  // until we have our own (docs/watch_ble.md)

Port g_port;
uint8_t g_own_addr_type = 0;
char g_name[12] = "BR-0000";
uint16_t g_state_handle = 0;
std::atomic<bool> g_adv_pairing{false};  // the pairing flag in the advertising now (host and notify tasks)

struct Conn {
  uint16_t handle;
  bool subscribed;
  bool sent;  // `last` was notified
  Frame last;
};
std::mutex g_mu;  // g_conns: the NimBLE host task and the notify task
std::vector<Conn> g_conns;

// c4365b7X-24b5-488d-a8cb-335703b9f34a, least significant byte first.
ble_uuid128_t make_uuid(uint8_t x) {
  static const uint8_t base[16] = {0x4a, 0xf3, 0xb9, 0x03, 0x57, 0x33, 0xcb, 0xa8,
                                   0x8d, 0x48, 0xb5, 0x24, 0x00, 0x5b, 0x36, 0xc4};
  ble_uuid128_t u{};
  u.u.type = BLE_UUID_TYPE_128;
  std::memcpy(u.value, base, sizeof base);
  u.value[12] = x;
  return u;
}
ble_uuid128_t g_svc_uuid = make_uuid(0x71);
ble_uuid128_t g_intent_uuid = make_uuid(0x72);
ble_uuid128_t g_state_uuid = make_uuid(0x73);
ble_uuid128_t g_info_uuid = make_uuid(0x74);

enum Chr : intptr_t { kIntent = 0, kState = 1, kInfo = 2 };

ble_gatt_chr_def g_chrs[4] = {};
ble_gatt_svc_def g_svcs[2] = {};

int gap_event(ble_gap_event* event, void* arg);

void notify(uint16_t conn, const Frame& f) {
  os_mbuf* om = ble_hs_mbuf_from_flat(f.data(), static_cast<uint16_t>(f.size()));
  if (!om) return;
  if (ble_gatts_notify_custom(conn, g_state_handle, om) != 0) return;  // the stack frees om
  std::lock_guard<std::mutex> lock(g_mu);
  for (Conn& c : g_conns)
    if (c.handle == conn) {
      c.last = f;
      c.sent = true;
    }
}

int access(uint16_t conn, uint16_t /*attr*/, ble_gatt_access_ctxt* ctxt, void* arg) {
  const auto which = static_cast<Chr>(reinterpret_cast<intptr_t>(arg));
  if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
    const Frame f = which == kState ? g_port.state(conn) : g_port.info(conn);
    return os_mbuf_append(ctxt->om, f.data(), f.size()) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
  }
  if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && which == kIntent) {
    uint8_t buf[sizeof(Frame)];
    uint16_t len = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) > sizeof buf) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof buf, &len) != 0) return BLE_ATT_ERR_UNLIKELY;
    const Frame state = g_port.write(conn, buf, len);
    bool subscribed = false;
    {
      std::lock_guard<std::mutex> lock(g_mu);
      for (const Conn& c : g_conns) subscribed = subscribed || (c.handle == conn && c.subscribed);
    }
    if (subscribed) notify(conn, state);  // the ack for this intent
    return 0;
  }
  return BLE_ATT_ERR_UNLIKELY;
}

void advertise() {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_conns.size() >= static_cast<std::size_t>(kMaxConnections)) return;
  }
  ble_hs_adv_fields adv{};
  adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  adv.uuids128 = &g_svc_uuid;
  adv.num_uuids128 = 1;
  adv.uuids128_is_complete = 1;
  adv.name = reinterpret_cast<const uint8_t*>(g_name);
  adv.name_len = static_cast<uint8_t>(std::strlen(g_name));
  adv.name_is_complete = 1;
  int rc = ble_gap_adv_set_fields(&adv);
  if (rc != 0) {
    ESP_LOGE(kTag, "advertising data: %d", rc);
    return;
  }
  g_adv_pairing.store(g_port.pairing_open && g_port.pairing_open());
  const uint8_t mfg[3] = {static_cast<uint8_t>(kCompanyId & 0xFF), static_cast<uint8_t>(kCompanyId >> 8),
                          static_cast<uint8_t>(g_adv_pairing.load() ? 1 : 0)};
  ble_hs_adv_fields rsp{};
  rsp.mfg_data = mfg;
  rsp.mfg_data_len = sizeof mfg;
  rc = ble_gap_adv_rsp_set_fields(&rsp);
  if (rc != 0) {
    ESP_LOGE(kTag, "scan response: %d", rc);
    return;
  }
  ble_gap_adv_params params{};
  params.conn_mode = BLE_GAP_CONN_MODE_UND;
  params.disc_mode = BLE_GAP_DISC_MODE_GEN;
  rc = ble_gap_adv_start(g_own_addr_type, nullptr, BLE_HS_FOREVER, &params, gap_event, nullptr);
  if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGE(kTag, "advertising: %d", rc);
}

int gap_event(ble_gap_event* event, void* /*arg*/) {
  switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
      if (event->connect.status == 0) {
        const uint16_t h = event->connect.conn_handle;
        {
          std::lock_guard<std::mutex> lock(g_mu);
          g_conns.push_back(Conn{h, false, false, Frame{}});
        }
        g_port.connected(h);
        ESP_LOGI(kTag, "watch connected (%d)", h);
      }
      advertise();  // for the next watch (or again after a failed attempt)
      return 0;
    case BLE_GAP_EVENT_DISCONNECT: {
      const uint16_t h = event->disconnect.conn.conn_handle;
      {
        std::lock_guard<std::mutex> lock(g_mu);
        for (auto it = g_conns.begin(); it != g_conns.end(); ++it)
          if (it->handle == h) {
            g_conns.erase(it);
            break;
          }
      }
      g_port.disconnected(h);
      ESP_LOGI(kTag, "watch disconnected (%d, reason 0x%x)", h, event->disconnect.reason);
      advertise();
      return 0;
    }
    case BLE_GAP_EVENT_SUBSCRIBE:
      if (event->subscribe.attr_handle == g_state_handle) {
        const uint16_t h = event->subscribe.conn_handle;
        bool on = event->subscribe.cur_notify != 0;
        {
          std::lock_guard<std::mutex> lock(g_mu);
          for (Conn& c : g_conns)
            if (c.handle == h) {
              c.subscribed = on;
              c.sent = false;  // the notify task sends the current state
            }
        }
      }
      return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
      advertise();
      return 0;
    case BLE_GAP_EVENT_MTU:
      ESP_LOGI(kTag, "MTU %d on %d", event->mtu.value, event->mtu.conn_handle);
      return 0;
    default:
      return 0;
  }
}

void on_sync() {
  if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &g_own_addr_type) != 0) {
    ESP_LOGE(kTag, "no Bluetooth address");
    return;
  }
  uint8_t addr[6] = {};
  ble_hs_id_copy_addr(g_own_addr_type, addr, nullptr);
  // Board code: low 16 bits of the address, modulo 10000 (docs/watch_ble.md).
  const uint16_t code = static_cast<uint16_t>((addr[0] | (addr[1] << 8)) % 10000);
  std::snprintf(g_name, sizeof g_name, "BR-%04u", static_cast<unsigned>(code));
  if (g_port.set_board_code) g_port.set_board_code(code);
  ble_svc_gap_device_name_set(g_name);
  ESP_LOGI(kTag, "advertising as %s", g_name);
  advertise();
}

void on_reset(int reason) { ESP_LOGW(kTag, "host reset (%d)", reason); }

void host_task(void*) {
  mem::prefer_psram_for_this_task();  // intents run tools (JSON) from here
  nimble_port_run();  // returns only after nimble_port_stop()
  nimble_port_freertos_deinit();
}

/// Sends the State frame to every subscribed watch when it changed (a point
/// from voice, the admin page or another watch), and refreshes the
/// advertised pairing flag.
void notify_task(void*) {
  mem::prefer_psram_for_this_task();
  int ticks = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(150));
    std::vector<Conn> conns;
    {
      std::lock_guard<std::mutex> lock(g_mu);
      conns = g_conns;
    }
    for (const Conn& c : conns) {
      if (!c.subscribed) continue;
      const Frame f = g_port.state(c.handle);
      if (!c.sent || f != c.last) notify(c.handle, f);
    }
    if (++ticks % 7 == 0 && g_port.pairing_open && g_port.pairing_open() != g_adv_pairing.load()) {
      ble_gap_adv_stop();
      advertise();
    }
  }
}

}  // namespace

bool start(Port port) {
  g_port = std::move(port);
  esp_err_t err = nimble_port_init();
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "NimBLE: %s", esp_err_to_name(err));
    return false;
  }
  ble_hs_cfg.sync_cb = on_sync;
  ble_hs_cfg.reset_cb = on_reset;

  g_chrs[0].uuid = &g_intent_uuid.u;
  g_chrs[0].access_cb = access;
  g_chrs[0].arg = reinterpret_cast<void*>(static_cast<intptr_t>(kIntent));
  g_chrs[0].flags = BLE_GATT_CHR_F_WRITE;
  g_chrs[1].uuid = &g_state_uuid.u;
  g_chrs[1].access_cb = access;
  g_chrs[1].arg = reinterpret_cast<void*>(static_cast<intptr_t>(kState));
  g_chrs[1].flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY;
  g_chrs[1].val_handle = &g_state_handle;
  g_chrs[2].uuid = &g_info_uuid.u;
  g_chrs[2].access_cb = access;
  g_chrs[2].arg = reinterpret_cast<void*>(static_cast<intptr_t>(kInfo));
  g_chrs[2].flags = BLE_GATT_CHR_F_READ;
  g_svcs[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
  g_svcs[0].uuid = &g_svc_uuid.u;
  g_svcs[0].characteristics = g_chrs;

  ble_svc_gap_init();
  ble_svc_gatt_init();
  int rc = ble_gatts_count_cfg(g_svcs);
  if (rc == 0) rc = ble_gatts_add_svcs(g_svcs);
  if (rc != 0) {
    ESP_LOGE(kTag, "GATT service: %d", rc);
    nimble_port_deinit();  // give the controller's memory back
    return false;
  }
  nimble_port_freertos_init(host_task);
  // Stack in PSRAM: the task only reads frames (no flash access).
  if (xTaskCreatePinnedToCoreWithCaps(notify_task, "ble_notify", 4096, nullptr, 2, nullptr, 0, MALLOC_CAP_SPIRAM) !=
      pdPASS) {
    ESP_LOGE(kTag, "cannot start the notify task");
    return false;
  }
  return true;
}

}  // namespace beachref::ble

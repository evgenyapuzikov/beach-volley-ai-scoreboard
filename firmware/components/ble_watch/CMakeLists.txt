# ble_watch — the Bluetooth LE peripheral for the watch app (ESP-IDF +
# NimBLE). The protocol logic is admin_core's (host-tested); see
# docs/watch_ble.md. Not built for QEMU (no Bluetooth there).
if(CONFIG_BEACHREF_TARGET_QEMU)
  idf_component_register()
  return()
endif()
idf_component_register(
  SRCS "src/ble_watch.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES bt freertos log heap psram_alloc admin_core esp_timer
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

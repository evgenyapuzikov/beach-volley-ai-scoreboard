idf_component_register(
  SRCS "main.cpp" "engine_host.cpp" "hub75_panel.cpp" "qemu_panel.cpp" "sensors.cpp"
  INCLUDE_DIRS "."
  # esphome/esp-hub75 comes from idf_component.yml (added automatically).
  REQUIRES match_engine display_ui tournament voice_core voice_agent ble_watch admin_core web_admin esp_driver_i2c esp_timer nvs_flash freertos log heap psram_alloc lwip
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

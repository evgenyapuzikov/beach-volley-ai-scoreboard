# voice_agent — the board's audio and voice (ESP-IDF only, not built on the
# host). Pure logic it uses (tool dispatch, local commands, commentary, PCM
# helpers) lives in voice_core and is host-tested.
#
#   audio_io   I2S + ES8311 speaker codec + ES7210 mic ADC (esp_codec_dev)
#
# Wake word (ESP-SR), the clip player and the cloud transport follow in the
# later Phase 4C steps (README.md).
idf_component_register(
  SRCS "src/audio_io.cpp"
  INCLUDE_DIRS "include"
  REQUIRES voice_core esp_driver_i2c
  PRIV_REQUIRES esp_driver_i2s esp_driver_gpio freertos log
  # espressif/esp_codec_dev comes from idf_component.yml.
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

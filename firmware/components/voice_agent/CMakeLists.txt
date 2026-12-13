# voice_agent — the board's audio and voice (ESP-IDF only, not built on the
# host). Pure logic it uses (tool dispatch, local commands, commentary, PCM
# helpers) lives in voice_core and is host-tested.
#
#   audio_io     I2S + ES8311 speaker codec + ES7210 mic ADC (esp_codec_dev)
#   clip_player  pre-recorded clips (prompts/clips/, packed at build time)
#   listener     ESP-SR: echo cancellation, wake word, on-board commands
#                (espressif/esp-sr; models in the "model" partition)
#   micro_wake   microWakeWord models (TensorFlow Lite Micro, models/)
#   cloud_voice  the AI referee: voice::Referee turns over HTTPS (Gemini),
#                speech by Gemini TTS

# The QEMU build has no audio and 3 MB app slots: no clips, no ESP-SR there.
set(srcs "src/audio_io.cpp")
if(NOT CONFIG_BEACHREF_TARGET_QEMU)
  list(APPEND srcs "src/clip_player.cpp" "src/listener.cpp" "src/cloud_voice.cpp" "src/micro_wake.cpp")
endif()
idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS "include"
  REQUIRES voice_core esp_driver_i2c
  PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_timer esp_http_client mbedtls freertos log psram_alloc
  # espressif/esp_codec_dev comes from idf_component.yml.
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

# The clips (prompts/clips/*.wav, made by simulator/voice/make_clips.py) are
# packed into one blob and embedded in the app, so they always match the
# firmware (an update over Wi-Fi brings new clips along). pack_clips.py fails
# the build if a clip in prompts/clips.json has no WAV.
if(CONFIG_BEACHREF_TARGET_QEMU)
  return()
endif()
set(repo_root "${COMPONENT_DIR}/../../..")
idf_build_get_property(python PYTHON)
file(GLOB clip_wavs CONFIGURE_DEPENDS "${repo_root}/prompts/clips/*.wav")
set(clip_pack "${CMAKE_CURRENT_BINARY_DIR}/clips.bin")
add_custom_command(
  OUTPUT "${clip_pack}"
  COMMAND ${python} "${COMPONENT_DIR}/tools/pack_clips.py" "${repo_root}/prompts/clips.json"
          "${repo_root}/prompts/clips" "${clip_pack}"
  DEPENDS "${COMPONENT_DIR}/tools/pack_clips.py" "${repo_root}/prompts/clips.json" ${clip_wavs}
  COMMENT "pack prompts/clips"
  VERBATIM)
add_custom_target(voice_agent_clips DEPENDS "${clip_pack}")
add_dependencies(${COMPONENT_LIB} voice_agent_clips)
target_add_binary_data(${COMPONENT_LIB} "${clip_pack}" BINARY RENAME_TO clips_bin DEPENDS voice_agent_clips)

# The speech frontend puts its buffers in PSRAM only with USE_ESP32 (an
# ESPHome define); without it ~11 KB of internal RAM go to them.
idf_component_get_property(mww_frontend esphome__esp-micro-speech-features COMPONENT_LIB)
target_compile_definitions(${mww_frontend} PRIVATE USE_ESP32)

# microWakeWord model "Hey Beach Ref" (models/README.md).
target_add_binary_data(${COMPONENT_LIB} "${COMPONENT_DIR}/models/hey_beach_ref.tflite" BINARY)

# The on-board command phrases (single source: prompts/commands.json).
target_add_binary_data(${COMPONENT_LIB} "${repo_root}/prompts/commands.json" TEXT RENAME_TO commands_json)

# The AI referee's prompts: system prompt, tool contract, and the personas
# (prompts/personas/*.json joined into one object {"<name>": {...}}).
target_add_binary_data(${COMPONENT_LIB} "${repo_root}/prompts/system_prompt.md" TEXT RENAME_TO system_prompt_md)
target_add_binary_data(${COMPONENT_LIB} "${repo_root}/prompts/tools.json" TEXT RENAME_TO tools_json)
file(GLOB persona_files "${repo_root}/prompts/personas/*.json")
set(personas "{")
foreach(f IN LISTS persona_files)
  get_filename_component(name "${f}" NAME_WE)
  file(READ "${f}" body)
  if(NOT personas STREQUAL "{")
    string(APPEND personas ",")
  endif()
  string(APPEND personas "\"${name}\":${body}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${f}")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/personas.json" "${personas}}")
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/personas.json" TEXT RENAME_TO personas_json)

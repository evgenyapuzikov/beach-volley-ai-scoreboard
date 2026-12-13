# voice_agent — the board's audio and voice (ESP-IDF only, not built on the
# host). Pure logic it uses (tool dispatch, local commands, commentary, PCM
# helpers) lives in voice_core and is host-tested.
#
#   audio_io     I2S + ES8311 speaker codec + ES7210 mic ADC (esp_codec_dev)
#   clip_player  pre-recorded clips (prompts/clips/, packed at build time)
#   listener     ESP-SR: echo cancellation, wake word, on-board commands
#                (espressif/esp-sr; models in the "model" partition)
#
# The cloud transport follows in Phase 4C step 4 (README.md).

# The QEMU build has no audio and 3 MB app slots: no clips, no ESP-SR there.
set(srcs "src/audio_io.cpp")
if(NOT CONFIG_BEACHREF_TARGET_QEMU)
  list(APPEND srcs "src/clip_player.cpp" "src/listener.cpp")
endif()
idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS "include"
  REQUIRES voice_core esp_driver_i2c
  PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_timer freertos log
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

# The on-board command phrases (single source: prompts/commands.json).
target_add_binary_data(${COMPONENT_LIB} "${repo_root}/prompts/commands.json" TEXT RENAME_TO commands_json)

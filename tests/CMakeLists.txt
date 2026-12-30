include(FetchContent)

# Prefer a system GoogleTest if present, otherwise fetch a pinned release.
find_package(GTest 1.14 CONFIG QUIET)
if(NOT GTest_FOUND)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)  # MSVC: match CRT of test exe
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    URL_HASH SHA256=7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(googletest)
endif()

add_executable(match_engine_tests
  match_engine/test_basic_scoring.cpp
  match_engine/test_rotation.cpp
  match_engine/test_sets_and_match.cpp
  match_engine/test_milestones.cpp
  match_engine/test_undo.cpp
  match_engine/test_config.cpp
  match_engine/test_json.cpp
  match_engine/test_sides.cpp
  match_engine/test_point_cap.cpp
  match_engine/test_player_registry.cpp
  match_engine/test_json_reader.cpp
  match_engine/test_settings_timeouts.cpp
)
target_link_libraries(match_engine_tests PRIVATE beachref::match_engine GTest::gtest_main)
target_include_directories(match_engine_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(display_ui_tests
  display_ui/test_canvas_and_fonts.cpp
  display_ui/test_frame_tap.cpp
  display_ui/test_scoreboard.cpp
  display_ui/test_banners.cpp
  display_ui/test_screens.cpp
  display_ui/test_power_budget.cpp
  display_ui/test_thermal.cpp
  display_ui/test_qr.cpp
  display_ui/test_tournament_screen.cpp
)
target_link_libraries(display_ui_tests PRIVATE beachref::display_ui GTest::gtest_main)
target_include_directories(display_ui_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(display_ui_tests PRIVATE
  BEACHREF_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/display_ui/golden")

include(GoogleTest)
gtest_discover_tests(match_engine_tests DISCOVERY_TIMEOUT 60)
gtest_discover_tests(display_ui_tests DISCOVERY_TIMEOUT 60)

add_executable(voice_core_tests
  voice_core/test_tool_dispatcher.cpp
  voice_core/test_commentary.cpp
  voice_core/test_local_commands.cpp
  voice_core/test_pcm.cpp
  voice_core/test_announcer.cpp
  voice_core/test_clip_pack.cpp
  voice_core/test_loudness.cpp
  voice_core/test_referee.cpp
  voice_core/test_wake_detector.cpp
)
target_link_libraries(voice_core_tests PRIVATE beachref::voice_core GTest::gtest_main)
target_include_directories(voice_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(voice_core_tests PRIVATE
  BEACHREF_PROMPTS_DIR="${PROJECT_SOURCE_DIR}/prompts")
# The clip pack the firmware embeds, built the same way (pack_clips.py fails
# the build if a clip is missing); ClipPack.RealPackHasEveryClip reads it.
find_package(Python3 3.8 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  file(GLOB clip_wavs CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/prompts/clips/*.wav")
  set(clip_pack "${CMAKE_CURRENT_BINARY_DIR}/clips.bin")
  set(pack_script "${PROJECT_SOURCE_DIR}/firmware/components/voice_agent/tools/pack_clips.py")
  add_custom_command(
    OUTPUT "${clip_pack}"
    COMMAND ${Python3_EXECUTABLE} "${pack_script}" "${PROJECT_SOURCE_DIR}/prompts/clips.json"
            "${PROJECT_SOURCE_DIR}/prompts/clips" "${clip_pack}"
    DEPENDS "${pack_script}" "${PROJECT_SOURCE_DIR}/prompts/clips.json" ${clip_wavs}
    COMMENT "pack prompts/clips"
    VERBATIM)
  add_custom_target(voice_core_clip_pack DEPENDS "${clip_pack}")
  add_dependencies(voice_core_tests voice_core_clip_pack)
  target_compile_definitions(voice_core_tests PRIVATE BEACHREF_CLIP_PACK="${clip_pack}")
endif()
gtest_discover_tests(voice_core_tests DISCOVERY_TIMEOUT 60)

add_executable(tournament_tests
  tournament/test_tournament.cpp
)
target_link_libraries(tournament_tests PRIVATE beachref::tournament GTest::gtest_main)
gtest_discover_tests(tournament_tests DISCOVERY_TIMEOUT 60)

add_executable(admin_core_tests
  admin_core/test_crypto.cpp
  admin_core/test_log_ring.cpp
  admin_core/test_firmware.cpp
  admin_core/test_admin_core.cpp
  admin_core/test_wifi_policy.cpp
  admin_core/test_dns_reply.cpp
  admin_core/test_watch_ble.cpp
  admin_core/test_board_chips.cpp
  admin_core/test_refresh_gate.cpp
)
target_link_libraries(admin_core_tests PRIVATE beachref::admin_core GTest::gtest_main)
target_include_directories(admin_core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
gtest_discover_tests(admin_core_tests DISCOVERY_TIMEOUT 60)

if(BEACHREF_BUILD_SIMULATOR)
  add_executable(simulator_tests simulator/test_session.cpp)
  target_link_libraries(simulator_tests PRIVATE beachref_sim_core GTest::gtest_main)
  target_include_directories(simulator_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  gtest_discover_tests(simulator_tests DISCOVERY_TIMEOUT 60)

  # End-to-end: the real beachref_sim binary and the Python HTTP server.
  find_package(Python3 3.8 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME simulator_python
             COMMAND ${Python3_EXECUTABLE} -m unittest -v test_simulator test_admin_api
             WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/simulator/tests)
    set_tests_properties(simulator_python PROPERTIES
      ENVIRONMENT "BEACHREF_SIM=$<TARGET_FILE:beachref_sim>"
      TIMEOUT 120)
    # docs/local_commands.md must match prompts/commands.json.
    add_test(NAME local_commands_doc
             COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/simulator/voice/commands_doc.py --check)
    # Desktop voice harness with the scripted fake LLM (no network, no SDK).
    add_test(NAME voice_harness_python
             COMMAND ${Python3_EXECUTABLE} -m unittest -v test_referee test_local test_web_voice test_providers
             WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/simulator/voice/tests)
    set_tests_properties(voice_harness_python PROPERTIES
      ENVIRONMENT "BEACHREF_SIM=$<TARGET_FILE:beachref_sim>"
      TIMEOUT 120)
  else()
    message(STATUS "Python 3 not found: skipping simulator end-to-end tests")
  endif()
endif()

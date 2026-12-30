# voice_core — pure C++17 voice referee logic (no platform headers):
# LLM tool dispatch onto MatchEngine, the commentary/banter policy, and PCM
# helpers (WAV files, synthesized test sounds, levels).
# The device audio pipeline (wake word, I2S, LLM transport) lives in
# voice_agent/ (Phase 4) and uses this component.

set(VOICE_CORE_SOURCES
    src/tool_dispatcher.cpp
    src/commentary.cpp
    src/local_commands.cpp
    src/pcm.cpp
    src/loudness.cpp
    src/announcer.cpp
    src/clip_pack.cpp
    src/referee.cpp
    src/wake_detector.cpp
)

if(ESP_PLATFORM)
  idf_component_register(SRCS ${VOICE_CORE_SOURCES} INCLUDE_DIRS include REQUIRES match_engine)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
  return()
endif()

add_library(voice_core STATIC ${VOICE_CORE_SOURCES})
add_library(beachref::voice_core ALIAS voice_core)
target_include_directories(voice_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(voice_core PUBLIC beachref::match_engine)
target_compile_features(voice_core PUBLIC cxx_std_17)
set_target_properties(voice_core PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
  target_compile_options(voice_core PRIVATE /W4 /permissive-)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(voice_core PRIVATE /WX)
  endif()
else()
  target_compile_options(voice_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wsign-conversion)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(voice_core PRIVATE -Werror)
  endif()
endif()

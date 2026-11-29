# match_engine — pure C++17, no platform headers.
#
# Dual-mode build file:
#   * Inside an ESP-IDF project (ESP_PLATFORM defined) it registers as an IDF
#     component.
#   * Everywhere else it is a plain static library used by host tests,
#     simulator and harnesses.

set(MATCH_ENGINE_SOURCES
    src/match_engine.cpp
    src/json.cpp
    src/json_reader.cpp
    src/player_registry.cpp
)

if(ESP_PLATFORM)
  idf_component_register(SRCS ${MATCH_ENGINE_SOURCES} INCLUDE_DIRS include)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
  return()
endif()

add_library(match_engine STATIC ${MATCH_ENGINE_SOURCES})
add_library(beachref::match_engine ALIAS match_engine)
target_include_directories(match_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(match_engine PUBLIC cxx_std_17)
set_target_properties(match_engine PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
  target_compile_options(match_engine PRIVATE /W4 /permissive-)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(match_engine PRIVATE /WX)
  endif()
else()
  target_compile_options(match_engine PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                              -Wsign-conversion)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(match_engine PRIVATE -Werror)
  endif()
endif()

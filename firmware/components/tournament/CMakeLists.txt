# tournament — pure C++17 tournament core (docs/tournament.md): "Tunis" for 5
# players and rounds for 4; schedule, first server and sides, results,
# corrections, order changes, standings. Dual-mode like match_engine: IDF
# component on device, static lib on host.

set(TOURNAMENT_SOURCES
    src/tournament.cpp
)

if(ESP_PLATFORM)
  idf_component_register(SRCS ${TOURNAMENT_SOURCES} INCLUDE_DIRS include REQUIRES match_engine)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
  return()
endif()

add_library(tournament STATIC ${TOURNAMENT_SOURCES})
add_library(beachref::tournament ALIAS tournament)
target_include_directories(tournament PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(tournament PUBLIC beachref::match_engine)
target_compile_features(tournament PUBLIC cxx_std_17)
set_target_properties(tournament PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
  target_compile_options(tournament PRIVATE /W4 /permissive-)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(tournament PRIVATE /WX)
  endif()
else()
  target_compile_options(tournament PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wsign-conversion)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(tournament PRIVATE -Werror)
  endif()
endif()

# Host-only simulator: beachref_sim speaks a JSON line protocol (sim/session.hpp)
# and is driven by server.py + web/ in a browser.

add_library(beachref_sim_core STATIC sim/session.cpp)
target_include_directories(beachref_sim_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/sim
  # Internal engine JSON reader/writer (in-repo tooling only, like the tests).
  PRIVATE ${PROJECT_SOURCE_DIR}/firmware/components/match_engine/src)
target_link_libraries(beachref_sim_core PUBLIC beachref::display_ui)

add_executable(beachref_sim sim/main.cpp)
target_link_libraries(beachref_sim PRIVATE beachref_sim_core)

foreach(t beachref_sim_core beachref_sim)
  if(MSVC)
    target_compile_options(${t} PRIVATE /W4 /permissive-)
    if(BEACHREF_WARNINGS_AS_ERRORS)
      target_compile_options(${t} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${t} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                        -Wsign-conversion)
    if(BEACHREF_WARNINGS_AS_ERRORS)
      target_compile_options(${t} PRIVATE -Werror)
    endif()
  endif()
endforeach()

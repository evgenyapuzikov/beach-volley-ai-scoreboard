# display_ui — pure C++17 64x32 rendering through ICanvas (no platform headers).
# Dual-mode like match_engine: IDF component on device, static lib on host.

set(DISPLAY_UI_SOURCES
    src/canvas.cpp
    src/frame_tap.cpp
    src/fonts.cpp
    src/display_model.cpp
    src/banner_director.cpp
    src/renderer.cpp
    src/thermal.cpp
    src/qr.cpp
    src/tournament_screen.cpp
)

if(ESP_PLATFORM)
  idf_component_register(SRCS ${DISPLAY_UI_SOURCES} INCLUDE_DIRS include REQUIRES match_engine tournament)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
  return()
endif()

add_library(display_ui STATIC ${DISPLAY_UI_SOURCES})
add_library(beachref::display_ui ALIAS display_ui)
target_include_directories(display_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(display_ui PUBLIC beachref::match_engine beachref::tournament)
target_compile_features(display_ui PUBLIC cxx_std_17)
set_target_properties(display_ui PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
  target_compile_options(display_ui PRIVATE /W4 /permissive-)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(display_ui PRIVATE /WX)
  endif()
else()
  target_compile_options(display_ui PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wsign-conversion)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(display_ui PRIVATE -Werror)
  endif()
endif()

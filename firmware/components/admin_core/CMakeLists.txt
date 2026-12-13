# admin_core — pure C++17 admin REST API logic (docs/rest_api.md): PIN and
# sessions, settings, LLM config, Wi-Fi list, players, history, watch protocol
# (HTTPS and the Bluetooth LE frame codec / pairing, docs/watch_ble.md), and
# the byte formats of the board's sensor chips (SHTC3, PCF85063 clock).
# Platform access goes through the ports in admin_core.hpp; the simulator and
# the firmware (esp_http_server, Phase 4B-2) provide the adapters.

set(ADMIN_CORE_SOURCES
    src/admin_core.cpp
    src/crypto.cpp
    src/log_ring.cpp
    src/firmware.cpp
    src/dns_reply.cpp
    src/wifi_policy.cpp
    src/watch_ble.cpp
    src/board_chips.cpp
)

if(ESP_PLATFORM)
  idf_component_register(SRCS ${ADMIN_CORE_SOURCES} INCLUDE_DIRS include REQUIRES match_engine tournament)
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
  return()
endif()

add_library(admin_core STATIC ${ADMIN_CORE_SOURCES})
add_library(beachref::admin_core ALIAS admin_core)
target_include_directories(admin_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(admin_core PUBLIC beachref::match_engine beachref::tournament)
target_compile_features(admin_core PUBLIC cxx_std_17)
set_target_properties(admin_core PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
  target_compile_options(admin_core PRIVATE /W4 /permissive-)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(admin_core PRIVATE /WX)
  endif()
else()
  target_compile_options(admin_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wsign-conversion)
  if(BEACHREF_WARNINGS_AS_ERRORS)
    target_compile_options(admin_core PRIVATE -Werror)
  endif()
endif()

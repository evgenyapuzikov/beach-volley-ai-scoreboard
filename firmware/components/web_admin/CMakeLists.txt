# web_admin — the board's network side (ESP-IDF only, not built on the host):
# Wi-Fi manager + setup hotspot, captive DNS, mDNS, SNTP, HTTP server for the
# embedded admin page and admin_core. Pure logic it relies on (WifiPolicy,
# DNS replies, the REST API) lives in admin_core and is host-tested.

idf_component_register(
  SRCS
    "src/web_admin.cpp"
    "src/wifi_manager.cpp"
    "src/qemu_ethernet.cpp"
    "src/http_server.cpp"
    "src/dns_server.cpp"
    "src/device_store.cpp"
    "src/platform_ports.cpp"
    "src/diagnostics.cpp"
    "src/ota.cpp"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "src"
  REQUIRES admin_core
  PRIV_REQUIRES esp_wifi esp_eth esp_netif esp_event esp_http_server nvs_flash lwip esp_timer log freertos
                espcoredump esp_app_format esp_system app_update psram_alloc
  # espressif/mdns and joltwallet/littlefs come from idf_component.yml.
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)

set(repo_root "${COMPONENT_DIR}/../../..")
idf_build_get_property(python PYTHON)

# The admin page (web_ui/) is embedded gzipped in the app, so the setup page
# can never be missing or out of step with the API (docs/firmware.md).
set(web_ui_files index.html app.js style.css)
set(gz_files)
foreach(f ${web_ui_files})
  set(src "${repo_root}/web_ui/${f}")
  set(gz "${CMAKE_CURRENT_BINARY_DIR}/web_ui/${f}.gz")
  add_custom_command(
    OUTPUT "${gz}"
    COMMAND ${python} "${COMPONENT_DIR}/tools/gzip_file.py" "${src}" "${gz}"
    DEPENDS "${src}" "${COMPONENT_DIR}/tools/gzip_file.py"
    COMMENT "gzip web_ui/${f}"
    VERBATIM)
  list(APPEND gz_files "${gz}")
endforeach()
add_custom_target(web_admin_web_ui DEPENDS ${gz_files})
add_dependencies(${COMPONENT_LIB} web_admin_web_ui)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/web_ui/index.html.gz" BINARY
                       RENAME_TO index_html_gz DEPENDS web_admin_web_ui)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/web_ui/app.js.gz" BINARY
                       RENAME_TO app_js_gz DEPENDS web_admin_web_ui)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_BINARY_DIR}/web_ui/style.css.gz" BINARY
                       RENAME_TO style_css_gz DEPENDS web_admin_web_ui)

# Persona names offered by /api/v1/options: prompts/personas/*.json.
file(GLOB persona_files "${repo_root}/prompts/personas/*.json")
set(persona_list "")
foreach(p ${persona_files})
  get_filename_component(name "${p}" NAME_WE)
  if(persona_list)
    string(APPEND persona_list ", ")
  endif()
  string(APPEND persona_list "\"${name}\"")
endforeach()
if(NOT persona_list)
  set(persona_list "\"classic\"")
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/web_admin_personas.h.tmp"
     "// Generated from prompts/personas/ by web_admin/CMakeLists.txt.\n#pragma once\n#define BEACHREF_PERSONAS ${persona_list}\n")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/generated/web_admin_personas.h.tmp"
               "${CMAKE_CURRENT_BINARY_DIR}/generated/web_admin_personas.h" COPYONLY)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

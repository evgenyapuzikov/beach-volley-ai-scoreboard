# Host-native build (Linux / Windows / macOS) for the hardware-independent
# components and their unit tests. The ESP-IDF firmware project lives in
# firmware/ and has its own CMakeLists.txt (Phase 4).
cmake_minimum_required(VERSION 3.16)
project(beachref LANGUAGES CXX)

option(BEACHREF_BUILD_TESTS "Build native unit tests" ON)
option(BEACHREF_BUILD_SIMULATOR "Build the host LED simulator (simulator/)" ON)
option(BEACHREF_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(BEACHREF_SANITIZERS "Build with AddressSanitizer + UBSan (GCC/Clang)" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
  add_compile_options(/utf-8)  # sources and test literals are UTF-8
endif()

if(BEACHREF_SANITIZERS AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

add_subdirectory(firmware/components/match_engine)
add_subdirectory(firmware/components/display_ui)
add_subdirectory(firmware/components/voice_core)
add_subdirectory(firmware/components/tournament)
add_subdirectory(firmware/components/admin_core)

if(BEACHREF_BUILD_SIMULATOR)
  add_subdirectory(simulator)
endif()

if(BEACHREF_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

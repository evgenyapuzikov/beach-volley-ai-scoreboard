# BeachRef firmware: ESP-IDF project for the Waveshare ESP32-S3-RGB-Matrix.
#
#   cd firmware && idf.py set-target esp32s3 && idf.py build
#
# Components in components/ with a CMakeLists.txt are picked up automatically
# (match_engine, display_ui, voice_core: the same pure C++17 code the host
# tests and the simulator use). This file is separate from the repository's
# host CMakeLists.txt, which builds those components and their tests natively.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(beachref)

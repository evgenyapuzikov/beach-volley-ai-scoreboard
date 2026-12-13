// SPDX-License-Identifier: MIT
//
// Waveshare ESP32-S3-RGB-Matrix pin map. CLAUDE.md: never guess GPIOs. Every
// value below is copied from a published source:
//   [WS-TUT] https://docs.waveshare.com/ESP32-Peripheral-Tutorials/Display/LED-Matrix
//            (section 4.2 "Confirm the Pins": "fixed ESP32-S3 GPIOs")
//   [XZ]     https://github.com/78/xiaozhi-esp32/blob/main/main/boards/waveshare/esp32-s3-rgb-matrix/config.h
//   [WS-ARD] https://docs.waveshare.com/ESP32-S3-RGB-Matrix/Arduino (example 08)
// The HUB75 map agrees between WS-TUT and XZ. Audio pins agree between XZ and
// Waveshare's own BSP (bsp/config.h) and work on the board (2026-12-12). The BOOT
// button is from the same BSP config.h (BSP_BUTTON_MAIN_IO).
// Details and sources per pin: docs/pinout.md.
#pragma once

namespace beachref::board {

// ---- HUB75 (WS-TUT + XZ) ------------------------------------------------------
inline constexpr int kHub75R1 = 4;
inline constexpr int kHub75G1 = 5;
inline constexpr int kHub75B1 = 6;
inline constexpr int kHub75R2 = 7;
inline constexpr int kHub75G2 = 15;
inline constexpr int kHub75B2 = 16;
inline constexpr int kHub75A = 18;
inline constexpr int kHub75B = 8;
inline constexpr int kHub75C = 3;
inline constexpr int kHub75D = 42;
inline constexpr int kHub75E = 9;  // wired on the board; a 32-row 1/8-scan panel doesn't use it
inline constexpr int kHub75Lat = 40;
inline constexpr int kHub75Oe = 2;
inline constexpr int kHub75Clk = 41;

// ---- Audio: ES8311 codec + ES7210 mic ADC over I2S (XZ, WS-BSP) ------------------
inline constexpr int kI2sMclk = 12;
inline constexpr int kI2sBclk = 43;
inline constexpr int kI2sWs = 38;
inline constexpr int kI2sDin = 39;   // mics -> ESP32
inline constexpr int kI2sDout = 21;  // ESP32 -> speaker codec
inline constexpr int kAudioPaEnable = 11;
inline constexpr int kAudioSampleRateHz = 16000;  // XZ: input and output

// ---- I2C (codec control) (XZ + WS-ARD) ---------------------------------------------
inline constexpr int kI2cSda = 47;
inline constexpr int kI2cScl = 48;

// ---- Buttons (WS-BSP) --------------------------------------------------------------
inline constexpr int kBootButton = 0;  // BOOT: push-to-talk at run time (active low)

}  // namespace beachref::board

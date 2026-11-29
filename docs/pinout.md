# Waveshare ESP32-S3-RGB-Matrix — pin map

CLAUDE.md: **never guess GPIOs.** Every pin here is copied from a published
source; the firmware uses exactly these values
([`firmware/main/board_pins.hpp`](../firmware/main/board_pins.hpp)).

| Key | Source |
|---|---|
| WS-TUT | Waveshare, [ESP32 LED Matrix Tutorial](https://docs.waveshare.com/ESP32-Peripheral-Tutorials/Display/LED-Matrix), §4.2 "Confirm the Pins" ("fixed ESP32-S3 GPIOs" of this board) |
| XZ | [xiaozhi-esp32 `boards/waveshare/esp32-s3-rgb-matrix/config.h`](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/waveshare/esp32-s3-rgb-matrix/config.h) (third-party project with official board support) |
| WS-ARD | Waveshare, [ESP32-S3-RGB-Matrix Working with Arduino](https://docs.waveshare.com/ESP32-S3-RGB-Matrix/Arduino), example 08 |
| WS-PROD | Waveshare [product page](https://www.waveshare.com/esp32-s3-rgb-matrix.htm) |

## HUB75 (WS-TUT and XZ agree on every signal)

| Signal | GPIO | | Signal | GPIO |
|---|---|---|---|---|
| R1 | 4 | | A | 18 |
| G1 | 5 | | B | 8 |
| B1 | 6 | | C | 3 |
| R2 | 7 | | D | 42 |
| G2 | 15 | | E | 9 |
| B2 | 16 | | LAT | 40 |
| | | | OE | 2 |
| | | | CLK | 41 |

The LYSONLED P5 module is 64×32 at 1/8 scan, so only A–D address rows are
used; the driver is configured with `e = -1` (E stays wired on the board).

## Audio (XZ only, re-check against the schematic in Phase 4C)

| Signal | GPIO |
|---|---|
| I2S MCLK | 12 |
| I2S BCLK | 43 |
| I2S WS (LRCK) | 38 |
| I2S DIN (mics → ESP32, via ES7210) | 39 |
| I2S DOUT (ESP32 → ES8311 → speaker) | 21 |
| Speaker amplifier enable (PA) | 11 |
| Sample rate (in and out) | 16 kHz; XZ enables the AEC reference input |

ES8311 and ES7210 use their drivers' default I2C addresses (XZ); the numeric
values are not stated in the sources.

## I2C (XZ, confirmed by WS-ARD)

| Signal | GPIO |
|---|---|
| SDA | 47 |
| SCL | 48 |

## Not published in these sources (deliberately not used)

- **BOOT / RST buttons:** present (WS-PROD), GPIO not stated. Firmware does not
  read buttons until the schematic confirms the pin.
- **TF card** (MMC mode only per Waveshare), **QMI8658** IMU, **SHTC3**,
  **PCF85063** RTC: pins not stated.
- **USB-C:** WS-PROD mentions a dual power supply design and a USB-C port for
  power, flashing and debugging; whether a second port is power-only is unverified.

## Module

WS-PROD: ESP32-S3-N32R16, 32 MB flash, 16 MB PSRAM, 512 KB SRAM. CLAUDE.md
specifies octal PSRAM; the flash mode (quad/octal) is to be confirmed at
bring-up (docs/firmware.md).

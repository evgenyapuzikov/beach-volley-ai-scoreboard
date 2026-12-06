# Waveshare ESP32-S3-RGB-Matrix — pin map

CLAUDE.md: **never guess GPIOs.** Every pin here is copied from a published
source; the firmware uses exactly these values
([`firmware/main/board_pins.hpp`](../firmware/main/board_pins.hpp)).

| Key | Source |
|---|---|
| WS-BSP | Waveshare's own ESP-IDF board support, [`example/idf_v5.5.2/components/bsp/esp32_s3_matrix/include/bsp/config.h`](https://github.com/waveshareteam/ESP32-S3-RGB-Matrix/blob/main/example/idf_v5.5.2/components/bsp/esp32_s3_matrix/include/bsp/config.h) and the example's [`sdkconfig.defaults`](https://github.com/waveshareteam/ESP32-S3-RGB-Matrix/blob/main/example/idf_v5.5.2/sdkconfig.defaults) (HUB75). **Primary source.** |
| WS-SCH | Waveshare [schematic](https://github.com/waveshareteam/ESP32-S3-RGB-Matrix/blob/main/hardware/schematics/ESP32-S3-RGB-Matrix-Schematics.pdf) (one page; for cross-checks) |
| WS-TUT | Waveshare, [ESP32 LED Matrix Tutorial](https://docs.waveshare.com/ESP32-Peripheral-Tutorials/Display/LED-Matrix), §4.2 "Confirm the Pins" ("fixed ESP32-S3 GPIOs" of this board) |
| XZ | [xiaozhi-esp32 `boards/waveshare/esp32-s3-rgb-matrix/config.h`](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/waveshare/esp32-s3-rgb-matrix/config.h) (third-party project with official board support) |
| WS-ARD | Waveshare, [ESP32-S3-RGB-Matrix Working with Arduino](https://docs.waveshare.com/ESP32-S3-RGB-Matrix/Arduino), example 08 |
| WS-PROD | Waveshare [product page](https://www.waveshare.com/esp32-s3-rgb-matrix.htm) |

## HUB75 (WS-BSP, WS-TUT and XZ agree on every signal)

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

The LYSONLED P5 module is 64×32 at 1/8 scan: 8 row addresses (0–7), so only
A–C change. D stays configured and is always driven **low**, which is safe on
panels that tie HUB75 pin 12 (D) to GND, as many 1/8-scan panels do. Leaving D
unset instead would let the board's buffer input float and possibly drive pin
12 high into GND. E is not used (`e = -1`; it stays wired on the board). Only
the `STANDARD` (1/16 scan) menuconfig fallback toggles D: check pin 12 against
pin 16 (GND) with a multimeter before trying it on this panel.

## Audio (WS-BSP and XZ agree; re-check against WS-SCH in Phase 4C)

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

## I2C (WS-BSP, XZ, WS-ARD)

| Signal | GPIO |
|---|---|
| SDA | 47 |
| SCL | 48 |

Devices on this bus (WS-SCH, WS-BSP examples): **SHTC3** temperature/humidity,
**PCF85063** RTC, **QMI8658** IMU, and the ES7210 / ES8311 audio codecs.
Addresses are not written out in Waveshare's code (they come from the driver
headers); the datasheet values SHTC3 0x70, PCF85063A 0x51, QMI8658 0x6B are
to be confirmed with an I2C scan at bring-up. Waveshare's SHTC3 example uses
40 kHz and a 10 ms clock-stretch wait.

## Buttons and TF card (WS-BSP; not used by the firmware yet)

| Signal | GPIO |
|---|---|
| BOOT button (usable as a user button) | 0 |
| TF card CLK (SDMMC, 1-bit) | 1 |
| TF card CMD | 44 |
| TF card D0 | 17 |

## Not published in these sources (deliberately not used)

- **RST** button: reset line, not a GPIO.
- **SHTC3 / RTC / IMU interrupt lines** (`RTC_INT`, `IMU_INT` on WS-SCH):
  GPIOs not confirmed; the firmware polls instead.
- **USB-C:** WS-PROD mentions a dual power supply design and a USB-C port for
  power, flashing and debugging; whether a second port is power-only is unverified.

## Module

WS-PROD: ESP32-S3-N32R16, 32 MB flash, 16 MB PSRAM, 512 KB SRAM. CLAUDE.md
specifies octal PSRAM; the flash mode (quad/octal) is to be confirmed at
bring-up (docs/firmware.md).

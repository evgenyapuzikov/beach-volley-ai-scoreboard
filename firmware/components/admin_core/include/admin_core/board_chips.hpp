// SPDX-License-Identifier: MIT
//
// Byte formats of the board's I2C sensor chips (docs/pinout.md, "I2C"),
// kept free of ESP-IDF so they are unit-tested on the host. The firmware
// (firmware/main/sensors.cpp) moves the bytes.
//
// SHTC3 (0x70): temperature / humidity. A measurement is 6 bytes:
//   T msb, T lsb, CRC, RH msb, RH lsb, CRC (CRC-8, polynomial 0x31, init 0xFF).
// PCF85063A (0x51): real-time clock, registers 0x04..0x0A:
//   seconds (bit 7: oscillator stopped, time not trustworthy), minutes,
//   hours (24 h), day, weekday, month, year (00..99 = 2000..2099), all BCD.
#pragma once

#include <cstddef>
#include <cstdint>

namespace beachref::admin::chips {

constexpr uint8_t kShtc3Address = 0x70;
constexpr uint8_t kRtcAddress = 0x51;

// SHTC3 commands (big-endian on the wire).
constexpr uint16_t kShtc3Wakeup = 0x3517;
constexpr uint16_t kShtc3Sleep = 0xB098;
constexpr uint16_t kShtc3MeasureTFirst = 0x7866;  // normal mode, no clock stretching
constexpr int kShtc3MeasureMs = 13;                // max 12.1 ms in normal mode

/// CRC-8 of the SHTC3 (poly 0x31, init 0xFF): crc({0xBE, 0xEF}) == 0x92.
uint8_t shtc3_crc(const uint8_t* data, std::size_t len);

/// Temperature (°C) and relative humidity (%) from a 6-byte measurement;
/// false when a CRC does not match (nothing written then).
bool shtc3_decode(const uint8_t raw[6], double* temperature_c, double* humidity_pct);

// PCF85063A registers.
constexpr uint8_t kRtcControl1 = 0x00;  // bit 5 STOP, bit 1 12/24 h (0 = 24 h)
constexpr uint8_t kRtcSeconds = 0x04;   // first of the 7 time registers
constexpr std::size_t kRtcTimeBytes = 7;

/// Unix time (UTC) from the 7 time registers; false when the oscillator
/// stopped since the time was set (flat or missing coin cell) or a field is
/// out of range.
bool rtc_decode(const uint8_t regs[kRtcTimeBytes], int64_t* unix_seconds);

/// The 7 time registers for a Unix time (UTC) in 2000..2099; writing them
/// clears the oscillator-stopped flag. False outside that range.
bool rtc_encode(int64_t unix_seconds, uint8_t regs[kRtcTimeBytes]);

}  // namespace beachref::admin::chips

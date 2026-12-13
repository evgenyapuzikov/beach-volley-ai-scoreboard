// SPDX-License-Identifier: MIT
//
// The board's I2C sensor chips (docs/pinout.md, "I2C"): the SHTC3 box
// temperature / humidity feeds EngineHost::set_climate (show_climate, the
// overheat dimming), and the PCF85063 clock keeps the time without internet
// (history timestamps). Byte formats: admin_core/board_chips.hpp.
#pragma once

#include "driver/i2c_master.h"

namespace beachref::fw {

class EngineHost;

/// Sets the system clock from the PCF85063 when it kept time (coin cell);
/// call before anything reads the wall clock. Logs what it found.
bool rtc_restore(i2c_master_bus_handle_t bus);

/// Reads the SHTC3 every 10 s into host.set_climate(), and writes the system
/// time to the PCF85063 after every SNTP sync. Needs a bus with both chips.
void start_sensors(i2c_master_bus_handle_t bus, EngineHost& host);

/// For the admin page's Debug section (hardware: climate_sensor, clock_chip).
const char* rtc_state();  // "kept", "lost", "set from the internet", "missing"
bool climate_sensor_ok();

}  // namespace beachref::fw

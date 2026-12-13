// SPDX-License-Identifier: MIT
#include "admin_core/board_chips.hpp"

#include <initializer_list>

namespace beachref::admin::chips {

namespace {

int from_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
uint8_t to_bcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }
bool is_bcd(uint8_t v) { return (v & 0x0F) <= 9 && (v >> 4) <= 9; }

// Days since 1970-01-01 for a civil date, and back (H. Hinnant's algorithms;
// proleptic Gregorian, no time zones: the chip keeps UTC).
int64_t days_from_civil(int64_t y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void civil_from_days(int64_t z, int64_t* y, int* m, int* d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  *d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  *m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  *y = yoe + era * 400 + (*m <= 2);
}

int days_in_month(int64_t y, int m) {
  static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  return m == 2 && leap ? 29 : kDays[m - 1];
}

}  // namespace

uint8_t shtc3_crc(const uint8_t* data, std::size_t len) {
  uint8_t crc = 0xFF;
  for (std::size_t i = 0; i < len; ++i) {
    crc = static_cast<uint8_t>(crc ^ data[i]);
    for (int bit = 0; bit < 8; ++bit)
      crc = static_cast<uint8_t>((crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1);
  }
  return crc;
}

bool shtc3_decode(const uint8_t raw[6], double* temperature_c, double* humidity_pct) {
  if (shtc3_crc(raw, 2) != raw[2] || shtc3_crc(raw + 3, 2) != raw[5]) return false;
  const unsigned t = (static_cast<unsigned>(raw[0]) << 8) | raw[1];
  const unsigned rh = (static_cast<unsigned>(raw[3]) << 8) | raw[4];
  *temperature_c = -45.0 + 175.0 * t / 65536.0;
  *humidity_pct = 100.0 * rh / 65536.0;
  return true;
}

bool rtc_decode(const uint8_t regs[kRtcTimeBytes], int64_t* unix_seconds) {
  if (regs[0] & 0x80) return false;  // oscillator stopped: time lost
  auto bits = [](uint8_t v, unsigned mask) { return static_cast<uint8_t>(v & mask); };
  const uint8_t sec = bits(regs[0], 0x7F), min = bits(regs[1], 0x7F), hour = bits(regs[2], 0x3F),
                day = bits(regs[3], 0x3F), mon = bits(regs[5], 0x1F), year = regs[6];
  for (uint8_t v : {sec, min, hour, day, mon, year})
    if (!is_bcd(v)) return false;
  const int s = from_bcd(sec), mi = from_bcd(min), h = from_bcd(hour), d = from_bcd(day), mo = from_bcd(mon);
  const int64_t y = 2000 + from_bcd(year);
  if (s > 59 || mi > 59 || h > 23 || mo < 1 || mo > 12 || d < 1 || d > days_in_month(y, mo)) return false;
  *unix_seconds = days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
  return true;
}

bool rtc_encode(int64_t unix_seconds, uint8_t regs[kRtcTimeBytes]) {
  if (unix_seconds < 946684800 || unix_seconds >= 4102444800) return false;  // 2000..2099
  const int64_t days = unix_seconds / 86400;
  const int64_t rest = unix_seconds % 86400;
  int64_t y = 0;
  int m = 0, d = 0;
  civil_from_days(days, &y, &m, &d);
  regs[0] = to_bcd(static_cast<int>(rest % 60));  // bit 7 (oscillator stopped) cleared
  regs[1] = to_bcd(static_cast<int>(rest / 60 % 60));
  regs[2] = to_bcd(static_cast<int>(rest / 3600));
  regs[3] = to_bcd(d);
  regs[4] = static_cast<uint8_t>((days + 4) % 7);  // weekday, 0 = Sunday (1970-01-01 was a Thursday)
  regs[5] = to_bcd(m);
  regs[6] = to_bcd(static_cast<int>(y - 2000));
  return true;
}

}  // namespace beachref::admin::chips

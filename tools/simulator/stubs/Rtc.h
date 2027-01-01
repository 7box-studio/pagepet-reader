#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace freeink {

class Rtc {
 public:
  struct DateTime {
    uint16_t year = 2000;
    uint8_t month = 1, day = 1, hour = 0, minute = 0, second = 0, weekday = 0;
  };

  bool begin() { return true; }

  bool now(DateTime& out) {
    const char* clock = std::getenv("PAGEPET_SIM_CLOCK");
    if (!clock) {
      const std::time_t now = std::time(nullptr);
      std::tm date{};
      if (!localtime_r(&now, &date)) return false;
      out = {static_cast<uint16_t>(date.tm_year + 1900), static_cast<uint8_t>(date.tm_mon + 1),
             static_cast<uint8_t>(date.tm_mday), static_cast<uint8_t>(date.tm_hour),
             static_cast<uint8_t>(date.tm_min), static_cast<uint8_t>(date.tm_sec),
             static_cast<uint8_t>(date.tm_wday)};
      return true;
    }
    unsigned year, month, day, hour, minute;
    if (sscanf(clock, "%u-%u-%uT%u:%u", &year, &month, &day, &hour, &minute) != 5) return false;
    out = {static_cast<uint16_t>(year), static_cast<uint8_t>(month), static_cast<uint8_t>(day),
           static_cast<uint8_t>(hour), static_cast<uint8_t>(minute), 0, 0};
    return true;
  }

  bool set(const DateTime& date) {
    if (ignoreWrites) return true;  // Simulate a successful bus transfer with stale readback.
    char clock[32];
    snprintf(clock, sizeof(clock), "%04u-%02u-%02uT%02u:%02u",
             date.year, date.month, date.day, date.hour, date.minute);
    return setenv("PAGEPET_SIM_CLOCK", clock, 1) == 0;
  }
  bool ignoreWrites = false;
};

}  // namespace freeink

#pragma once

#include <Rtc.h>

namespace petCalendar {

using Date = freeink::Rtc::DateTime;
constexpr uint16_t firstYear = 2000;
constexpr uint16_t lastYear = 2099;

inline unsigned monthDays(unsigned year, unsigned month) {
  constexpr unsigned days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return days[month - 1] + (month == 2 && year % 4 == 0);
}

inline int32_t civilDay(const Date& date) {
  if (date.year < firstYear || date.year > lastYear || date.month < 1 || date.month > 12 ||
      date.day < 1 || date.day > monthDays(date.year, date.month) ||
      date.hour > 23 || date.minute > 59 || date.second > 59) return -1;
  const int years = date.year - firstYear;
  int32_t day = 10957 + years * 365 + (years + 3) / 4 + date.day - 1;
  for (unsigned month = 1; month < date.month; ++month) day += monthDays(date.year, month);
  return day;
}

inline unsigned weekday(int32_t day) { return (day + 3) % 7; }  // Monday = 0.

inline int monthIndex(const Date& date) {
  return (date.year - firstYear) * 12 + date.month - 1;
}

inline Date monthStart(int month) {
  return {static_cast<uint16_t>(firstYear + month / 12), static_cast<uint8_t>(1 + month % 12), 1, 0, 0, 0, 0};
}

inline int32_t oldestCompletedDay(uint64_t history, int32_t latest) {
  if (!history || latest < 0) return -1;
  for (; history > 1; history >>= 1) --latest;
  return latest;
}

inline uint64_t recordDay(uint64_t history, int32_t previous, int32_t day) {
  if (previous < 0 || day - previous >= 64) return 1;
  return (history << (day - previous)) | 1;
}

inline bool completed(uint64_t history, int32_t latest, int32_t day) {
  const int64_t age = static_cast<int64_t>(latest) - day;
  return age >= 0 && age < 64 && ((history >> age) & 1);
}

inline unsigned longestStreak(uint64_t history) {
  unsigned days = 0;
  // Each intersection removes one day from every consecutive run.
  for (; history; history &= history << 1) ++days;
  return days;
}

}  // namespace petCalendar

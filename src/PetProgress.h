#pragma once

#include <companion_engine.h>
#include <cstdint>

namespace petProgress {

// A full bookmark bridges one missed day. Only real goals advance the streak.
constexpr unsigned bookmarkCost = 7;
struct Bookmark {
  uint64_t history = 0;  // Same origin as the 64 goal marks.
  unsigned charge = 0;

  bool ready() const { return charge == bookmarkCost; }

  void recordGoal(int32_t previousDay, int32_t day, uint16_t streak) {
    if (previousDay < 0 || day - previousDay >= 64) history = 0;
    else history <<= day - previousDay;
    if (streak > 1 && previousDay >= 0 && day - previousDay == 2) {
      history |= 2;  // Yesterday, never today.
      charge = 0;
    } else if (!ready()) {
      ++charge;
    }
  }
};

enum class Reaction : uint8_t { Idle, Reading, Happy, Welcome };

inline Reaction reaction(const companion::CompanionState& state, int32_t day) {
  if (day >= 0 && state.last_qualified_day == day) return Reaction::Happy;
  if (day >= 0 ? state.last_read_day == day && state.day_pages : state.session_pages)
    return Reaction::Reading;
  if (state.last_read_day >= 0 && day > state.last_read_day && day - state.last_read_day >= 2)
    return Reaction::Welcome;
  return Reaction::Idle;
}

}  // namespace petProgress

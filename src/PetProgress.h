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

  bool bridges(const companion::CompanionState& state, int32_t day) const {
    return ready() && state.streak_days && state.last_qualified_day >= 0 &&
           day - state.last_qualified_day == 2;
  }

  unsigned active(const companion::CompanionState& state, int32_t day) const {
    if (state.last_qualified_day < 0 || day < state.last_qualified_day) return 0;
    return day - state.last_qualified_day <= 1 || bridges(state, day) ? state.streak_days : 0;
  }

  // The pinned engine handles timing and normal goals. Adjust only the two
  // cases it cannot see: a protected gap and an expired bonus before a goal.
  bool credit(companion::CompanionEngine& engine, const companion::PageTurnEvent& event, uint16_t goal) {
    const auto before = engine.state();
    if (!engine.onPageTurn(event, goal)) return false;
    const auto& current = engine.state();
    const bool completed = current.last_qualified_day > before.last_qualified_day;
    const bool protectedGoal = completed && bridges(before, event.local_day);
    if (completed) {
      const auto gap = current.last_qualified_day - before.last_qualified_day;
      history = before.last_qualified_day < 0 || gap >= 64 ? 0 : history << gap;
      if (protectedGoal) {
        history |= 2;  // Yesterday, never today.
        charge = 0;
      } else if (!ready()) {
        ++charge;
      }
    }
    const bool expired = event.clock_trusted && !completed && before.streak_days &&
                         event.local_day >= before.last_read_day && !active(before, event.local_day);
    if (!protectedGoal && !expired) return completed;
    auto adjusted = current;
    adjusted.streak_days = expired ? 0 : before.streak_days == UINT16_MAX ? UINT16_MAX : before.streak_days + 1;
    const unsigned bonus = adjusted.streak_days > 10 ? 5 : (adjusted.streak_days + 1) / 2;
    const unsigned earned = 10 + bonus;
    adjusted.total_xp = before.total_xp > UINT32_MAX - earned ? UINT32_MAX : before.total_xp + earned;
    // setState clears the timing anchor and dirty flag. Restore the anchor
    // without credit and ask the caller to persist this transition once.
    engine.setState(adjusted);
    engine.onPageTurn(event, goal);
    return true;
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

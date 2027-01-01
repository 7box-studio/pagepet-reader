#pragma once

#include "ReadingState.h"

// Continue and one book awaiting archival. A lookup never commits a switch:
// only a page that reached the display can replace the current position.
class ReadingPositions {
 public:
  enum class Load : uint8_t { Matched, Unmatched, IoError };
  enum class Lookup : uint8_t { Ready, ReadError, WriteError };
  struct Location {
    uint32_t character = 0;
    uint32_t spine = 0;
  };

  const ReadingState& current() const { return current_; }
  bool pending() const { return pending_; }
  Load load(SDCardManager& card);
  Lookup lookup(SDCardManager& card, const char* path, Location& location);
  void remember(const char* path, uint32_t character, uint32_t spine);
  void save(SDCardManager& card, bool force);

 private:
  bool flushArchive(SDCardManager& card);
  ReadingState current_{};
  ReadingState archive_{};
  uint32_t lastWriteMs_ = 0;
  uint32_t checkpoint_ = 0;
  bool hasCheckpoint_ = false;
  bool rewriteOnResume_ = false;
  bool pending_ = false;
};

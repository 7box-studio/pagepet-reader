#include "ReadingPositions.h"

#include <Arduino.h>
#include <cstdio>

namespace {
constexpr char statePath[] = "/.pagepet/state.dat";
constexpr char positionsDir[] = "/.pagepet/positions";

void positionPath(const char* bookPath, char (&path)[48]) {
  snprintf(path, sizeof(path), "%s/%08lx.dat", positionsDir, static_cast<unsigned long>(bookIdFor(bookPath)));
}

RecordStatus readState(SDCardManager& card, const char* path, ReadingState& state, bool* legacy = nullptr) {
  return readRecord<sizeof(ReadingState)>(card, path, [&](const uint8_t* bytes, size_t size) {
    if (!decodeReadingState(bytes, size, &state)) return false;
    if (legacy) *legacy = size != sizeof(state);
    return true;
  });
}

RecordStatus checkState(SDCardManager& card, const char* path) {
  ReadingState state{};
  return readState(card, path, state);
}

RecordStatus readWithBackup(SDCardManager& card, const char* path, ReadingState& state, bool* rewrite = nullptr) {
  const auto primary = readState(card, path, state, rewrite);
  // A failed read may hide a newer position than the backup.
  if (primary == RecordStatus::Valid || primary == RecordStatus::IoError) return primary;
  char backup[64];
  const int n = snprintf(backup, sizeof(backup), "%s.bak", path);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(backup)) return RecordStatus::IoError;
  const auto fallback = readState(card, backup, state);
  if (rewrite) *rewrite = fallback == RecordStatus::Valid;
  return fallback == RecordStatus::Missing ? primary : fallback;
}

bool writeState(SDCardManager& card, const char* path, ReadingState& state) {
  state.checksum = recordChecksum(&state, offsetof(ReadingState, checksum));
  return writeAtomic(card, path, &state, sizeof(state), checkState);
}
}  // namespace

ReadingPositions::Load ReadingPositions::load(SDCardManager& card) {
  ReadingState onCard{};
  bool rewrite = false;
  const auto status = readWithBackup(card, statePath, onCard, &rewrite);
  if (status == RecordStatus::IoError) return Load::IoError;
  const bool found = status == RecordStatus::Valid;
  const bool matches = found && hasCheckpoint_ && checkpoint_ == onCard.checksum;
  if (pending_) {
    // A file or its folder may still be missing on the first Retry.
    if (matches) return Load::Matched;
    // Before the first successful save, only the book paths are available.
    if (!hasCheckpoint_ && status == RecordStatus::Missing && card.exists(current_.path) &&
        (!archive_.path[0] || card.exists(archive_.path))) return Load::Unmatched;
  }
  current_ = onCard;
  archive_ = {};
  hasCheckpoint_ = found;
  checkpoint_ = onCard.checksum;
  pending_ = false;
  rewriteOnResume_ = rewrite;
  return matches ? Load::Matched : Load::Unmatched;
}

ReadingPositions::Lookup ReadingPositions::lookup(SDCardManager& card, const char* path, Location& location) {
  if (strcmp(current_.path, path) == 0) {
    location = {current_.characterOffset, current_.spine};
  } else if (strcmp(archive_.path, path) == 0) {
    location = {archive_.characterOffset, archive_.spine};
  } else {
    // Make room for a third book before loading it.
    if (!flushArchive(card)) return Lookup::WriteError;
    char file[48];
    positionPath(path, file);
    ReadingState position{};
    const auto status = readWithBackup(card, file, position);
    if (status == RecordStatus::IoError) return Lookup::ReadError;
    location = {};
    if (status == RecordStatus::Valid && strcmp(position.path, path) == 0) {
      location = {position.characterOffset, position.spine};
    }
  }
  return Lookup::Ready;
}

void ReadingPositions::remember(const char* path, uint32_t character, uint32_t spine) {
  if (strcmp(current_.path, path) != 0) {
    archive_ = current_;
    current_ = {};
    current_.magic = READING_STATE_MAGIC;
    current_.version = READING_STATE_VERSION;
    snprintf(current_.path, sizeof(current_.path), "%s", path);
  } else if (!rewriteOnResume_ && current_.characterOffset == character && current_.spine == spine) {
    return;
  }
  current_.characterOffset = character;
  current_.spine = spine;
  rewriteOnResume_ = false;
  pending_ = true;
}

bool ReadingPositions::flushArchive(SDCardManager& card) {
  if (!archive_.path[0]) return true;
  char path[48];
  positionPath(archive_.path, path);
  if ((!card.exists(positionsDir) && !card.mkdir(positionsDir, true)) ||
      !writeState(card, path, archive_)) {
    Serial.printf("[reader] could not save the previous book's position\n");
    return false;
  }
  archive_ = {};
  return true;
}

void ReadingPositions::save(SDCardManager& card, bool force) {
  if (!pending_ || (!force && millis() - lastWriteMs_ < 15000)) return;
  // Continue may still be the only durable copy of the previous position.
  if (!flushArchive(card) || !writeState(card, statePath, current_)) return;
  checkpoint_ = current_.checksum;
  hasCheckpoint_ = true;
  pending_ = false;
  lastWriteMs_ = millis();
}

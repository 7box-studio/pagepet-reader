#pragma once

#include <Arduino.h>
#include <SDCardManager.h>
#include <cstdio>
#include "ReadingState.h"

// Only opened from PagePet. Fixed-size records allow direct paging and a
// single record on the stack, regardless of the number of finished books.
namespace finishedShelf {
constexpr char path[] = "/.pagepet/shelf.dat";
constexpr unsigned rows = 6;
struct Entry {
  uint32_t fingerprint;
  char name[128];
  uint32_t checksum;
};
static_assert(sizeof(Entry) == 136);

// A failed size query can return zero. Never use that as the append offset.
inline bool readCount(FsFile& file, uint32_t& count) {
  if (!file || file.isDirectory()) return false;
  const uint64_t bytes = file.size();
  if (file.getError() || bytes > UINT32_MAX) return false;
  count = bytes / sizeof(Entry);
  return true;
}

inline bool readNext(FsFile& file, Entry& entry) {
  return file.read(&entry, sizeof(entry)) == sizeof(entry) && !file.getError() &&
         entry.checksum == readingStateChecksum(&entry, offsetof(Entry, checksum)) &&
         entry.name[0] && memchr(entry.name, 0, sizeof(entry.name));
}

enum class Result { Ready, Added, Exists, Error };

inline Result add(SDCardManager& card, uint32_t fingerprint, const char* bookPath) {
  FsFile file = card.open(path, O_RDWR | O_CREAT);
  uint32_t count;
  if (!readCount(file, count) || count >= UINT32_MAX / sizeof(Entry)) return Result::Error;
  Entry entry{};
  // A manual addition is the only operation that checks the whole shelf.
  uint32_t lastYield = millis();
  for (uint32_t i = 0; i < count; ++i) {
    if (!readNext(file, entry)) return Result::Error;
    if (entry.fingerprint == fingerprint) return Result::Exists;
    if (millis() - lastYield >= 20) { delay(1); lastYield = millis(); }
  }
  entry = {};
  entry.fingerprint = fingerprint;
  const char* slash = strrchr(bookPath, '/');
  snprintf(entry.name, sizeof(entry.name), "%s", slash ? slash + 1 : bookPath);
  entry.checksum = readingStateChecksum(&entry, offsetof(Entry, checksum));
  // An interrupted partial tail is invisible and gets overwritten on retry.
  if (!file.seekSet(count * sizeof(Entry)) ||
      file.write(reinterpret_cast<const uint8_t*>(&entry), sizeof(entry)) != sizeof(entry) ||
      !file.sync()) return Result::Error;
  return Result::Added;
}
}  // namespace finishedShelf

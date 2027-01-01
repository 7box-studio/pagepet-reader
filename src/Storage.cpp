#include "Storage.h"
#include <Arduino.h>

#include <cstdio>
#include <cstring>
#include <limits>

uint32_t bookIdFor(const char* path) {
  uint32_t hash = 2166136261u;
  for (const auto* p = reinterpret_cast<const uint8_t*>(path); *p; ++p) hash = (hash ^ *p) * 16777619u;
  return hash;
}

bool SdBookSource::open(SDCardManager& card, const char* path) {
  close();
  file_ = card.open(path, O_RDONLY);
  if (!file_ || file_.isDirectory()) { close(); return false; }
  length_ = file_.size();
  if (file_.getError()) { close(); return false; }
  return true;
}

void SdBookSource::close() {
  if (file_) file_.close();
  length_ = 0;
}

int32_t SdBookSource::readAt(uint64_t offset, void* dst, uint32_t len) {
  // Source reads happen during validation/import/layout/image decode, never on ordinary
  // cached text turns. Feed the scheduler even for huge OPF/TOC documents.
  if (millis() - lastYieldMs_ >= 20) {
    delay(1);
    lastYieldMs_ = millis();
  }
  if (!file_ || offset > std::numeric_limits<uint32_t>::max() || len > INT32_MAX || !file_.seekSet(offset)) return -1;
  return file_.read(dst, len);
}

bool SdCache::open(SDCardManager& card, uint32_t bookId) {
  close();
  card_ = &card;
  if (!card.mkdir("/.pagepet", true) && !card.exists("/.pagepet")) return false;
  if (!card.mkdir("/.pagepet/cache", true) && !card.exists("/.pagepet/cache")) return false;
  snprintf(dir_, sizeof(dir_), "/.pagepet/cache/%08lx", static_cast<unsigned long>(bookId));
  return card.mkdir(dir_, true) || card.exists(dir_);
}

void SdCache::abortWrite() {
  if (output_) output_.close();
  if (card_ && temp_[0] && card_->exists(temp_)) card_->remove(temp_);
  temp_[0] = final_[0] = '\0';
}

void SdCache::close() {
  abortWrite();
  if (input_) input_.close();
  inputPath_[0] = '\0';
  readIssue_ = ReadIssue::None;
  card_ = nullptr;
}

bool SdCache::pathFor(const char* name, char* out, size_t cap) const {
  if (!card_ || !name || strchr(name, '/') || strchr(name, '\\') || strlen(name) > 32) return false;
  const int n = snprintf(out, cap, "%s/%s", dir_, name);
  return n > 0 && static_cast<size_t>(n) < cap;
}

bool SdCache::exists(const char* name) {
  char path[96];
  return pathFor(name, path, sizeof(path)) && card_->exists(path);
}

bool SdCache::remove(const char* name) {
  char path[96];
  if (!pathFor(name, path, sizeof(path))) return false;
  if (strcmp(path, final_) == 0) abortWrite();
  if (strcmp(path, inputPath_) == 0) {
    input_.close();
    inputPath_[0] = '\0';
  }
  return !card_->exists(path) || card_->remove(path);
}

// Catalog and page readers check the size immediately before reading the file.
bool SdCache::openInput(const char* name) {
  char path[96];
  if (!pathFor(name, path, sizeof(path))) return false;
  if (input_ && strcmp(path, inputPath_) == 0) return true;
  if (input_) input_.close();
  input_ = card_->open(path, O_RDONLY);
  if (!input_) return false;
  memcpy(inputPath_, path, strlen(path) + 1);
  return true;
}

int64_t SdCache::fileSize(const char* name) {
  // The SDK treats both a negative size and a short file as a cache
  // miss. Remember an SD failure so a warm open won't overwrite the file.
  readIssue_ = ReadIssue::None;
  if (!openInput(name)) {
    if (exists(name)) readIssue_ = ReadIssue::SizeError;
    return -1;
  }
  const auto bytes = input_.size();
  if (input_.isDirectory() || input_.getError()) {
    readIssue_ = ReadIssue::SizeError;
    return -1;
  }
  return static_cast<int64_t>(bytes);
}

int32_t SdCache::readAt(const char* name, uint32_t offset, void* dst, uint32_t len) {
  if (len > INT32_MAX || !openInput(name)) return -1;
  const int32_t got = input_.seekSet(offset) ? input_.read(dst, len) : -1;
  // The SDK also reports IoError for a catalog table beyond EOF. Check
  // the file length only on failure, keeping ordinary page turns cheap.
  if (got <= 0 && len && offset >= input_.size() && !input_.getError()) {
    readIssue_ = ReadIssue::InvalidOffset;
  }
  return got;
}

bool SdCache::beginWrite(const char* name) {
  abortWrite();
  if (!pathFor(name, final_, sizeof(final_))) return false;
  if (strcmp(final_, inputPath_) == 0) {
    input_.close();
    inputPath_[0] = '\0';
  }
  const int n = snprintf(temp_, sizeof(temp_), "%s.part", final_);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(temp_)) return false;
  if (card_->exists(temp_)) card_->remove(temp_);
  output_ = card_->open(temp_, O_RDWR | O_CREAT | O_TRUNC);
  return static_cast<bool>(output_);
}

bool SdCache::write(const void* data, uint32_t len) {
  return output_ && output_.write(static_cast<const uint8_t*>(data), len) == len;
}

int32_t SdCache::readBackAt(uint32_t offset, void* dst, uint32_t len) {
  if (!output_ || len > INT32_MAX) return -1;
  const uint32_t cursor = output_.curPosition();
  if (!output_.seekSet(offset)) return -1;
  const int32_t got = output_.read(dst, len);
  if (!output_.seekSet(cursor)) return -1;
  return got;
}

bool SdCache::endWrite() {
  if (!output_) return false;
  const bool synced = output_.sync();
  output_.close();
  if (!synced) return false;
  if (card_->exists(final_) && !card_->remove(final_)) return false;
  const bool renamed = card_->rename(temp_, final_);
  if (renamed) temp_[0] = final_[0] = '\0';
  return renamed;
}

uint32_t recordChecksum(const void* data, size_t size) {
  uint32_t hash = 2166136261u;
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 16777619u;
  return hash;
}

bool writeAtomic(SDCardManager& card, const char* path, const void* data, size_t size, CheckRecord check) {
  char temp[96];
  char backup[96];
  const int n = snprintf(temp, sizeof(temp), "%s.part", path);
  const int b = snprintf(backup, sizeof(backup), "%s.bak", path);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(temp) || b <= 0 ||
      static_cast<size_t>(b) >= sizeof(backup)) return false;
  if (card.exists(temp)) card.remove(temp);
  FsFile file = card.open(temp, O_RDWR | O_CREAT | O_TRUNC);
  if (!file) return false;
  const bool okay = file.write(static_cast<const uint8_t*>(data), size) == size && file.sync();
  file.close();
  if (!okay) return false;
  bool rotate = card.exists(path);
  if (rotate && card.exists(backup)) {
    // The backup may be the only readable copy. Keep it until the new
    // primary is in place, and leave both files alone on a read error.
    const auto status = check(card, path);
    if (status == RecordStatus::IoError || status == RecordStatus::Missing) return false;
    rotate = status == RecordStatus::Valid;
    if (!card.remove(rotate ? backup : path)) return false;
  }
  if (rotate && !card.rename(path, backup)) return false;
  if (!card.rename(temp, path)) {
    if (rotate) card.rename(backup, path);
    return false;
  }
  if (card.exists(backup)) card.remove(backup);
  return true;
}

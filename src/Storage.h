#pragma once

#include <BookStorage.h>
#include <SDCardManager.h>

#include <cstddef>
#include <cstdint>

class SdBookSource final : public freeink::book::BookSource {
 public:
  bool open(SDCardManager& card, const char* path);
  void close();
  int32_t readAt(uint64_t offset, void* dst, uint32_t len) override;
  uint64_t size() const override { return length_; }

 private:
  FsFile file_;
  uint64_t length_ = 0;
  uint32_t lastYieldMs_ = 0;
};

class SdCache final : public freeink::book::CacheStorage {
 public:
  enum class ReadIssue : uint8_t { None, SizeError, InvalidOffset };
  bool open(SDCardManager& card, uint32_t bookId);
  void close();
  void abortWrite();
  bool exists(const char* name) override;
  bool remove(const char* name) override;
  int64_t fileSize(const char* name) override;
  ReadIssue readIssue() const { return readIssue_; }
  int32_t readAt(const char* name, uint32_t offset, void* dst, uint32_t len) override;
  bool beginWrite(const char* name) override;
  bool write(const void* data, uint32_t len) override;
  bool endWrite() override;
  int32_t readBackAt(uint32_t offset, void* dst, uint32_t len) override;

 private:
  bool openInput(const char* name);
  bool pathFor(const char* name, char* out, size_t cap) const;
  SDCardManager* card_ = nullptr;
  char dir_[48]{};
  char final_[96]{};
  char temp_[96]{};
  FsFile output_;
  FsFile input_;
  char inputPath_[96]{};
  ReadIssue readIssue_ = ReadIssue::None;
};

uint32_t bookIdFor(const char* path);
uint32_t recordChecksum(const void* data, size_t size);
enum class RecordStatus : uint8_t { Valid, Invalid, Missing, IoError };

template <size_t Capacity, typename Decode>
RecordStatus readRecord(SDCardManager& card, const char* path, Decode decode) {
  FsFile file = card.open(path, O_RDONLY);
  if (!file) return card.exists(path) ? RecordStatus::IoError : RecordStatus::Missing;
  if (file.isDirectory()) return RecordStatus::IoError;
  const auto size = file.size();
  if (file.getError()) return RecordStatus::IoError;
  if (size > Capacity) return RecordStatus::Invalid;
  uint8_t bytes[Capacity];
  if (file.read(bytes, size) != static_cast<int32_t>(size) || file.getError()) return RecordStatus::IoError;
  return decode(bytes, size) ? RecordStatus::Valid : RecordStatus::Invalid;
}

// Only called when both the primary and its backup exist. Must not apply the record.
using CheckRecord = RecordStatus (*)(SDCardManager& card, const char* path);
bool writeAtomic(SDCardManager& card, const char* path, const void* data, size_t size, CheckRecord check);

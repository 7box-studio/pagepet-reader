#pragma once

#include "Storage.h"

#include <FreeInkBook.h>
#include <BookCatalog.h>
#include <FreeInkUIBookFont.h>
#include <FreeInkDisplay.h>
#include <ReaderFont.h>
#include <ReaderSmallFont.h>
#include <cache/PageCache.h>
#include <render/PageRenderer.h>

#include <memory>
#include <optional>

class TextReader {
 public:
  enum class TextSize : uint8_t { Small = 0, Standard = 1 };
  enum class Typeface : uint8_t { Sans, Serif, Condensed, Count };
  enum class Move : uint8_t { Moved, End, Error };
  enum class JumpResult : uint8_t { Opened, Missing, Error };
  size_t noteCount() const { return noteCount_; }
  void noteLabel(size_t index, char* label, size_t capacity) const;
  JumpResult openNote(freeink::FreeInkDisplay& display, size_t index);
  bool returnFromNote(freeink::FreeInkDisplay& display);
  bool hasNamedContents() const { return epub_ && catalog_.tocCount() > 0; }
  size_t contentsCount() const;
  int currentContentsEntry() const;
  bool contentsEntry(size_t index, char* title, size_t capacity, uint8_t& depth) const;
  JumpResult jumpToContents(freeink::FreeInkDisplay& display, size_t index);
  void setBuildCallback(void (*callback)()) { buildCallback_ = callback; }
  void setRenderCallback(void (*callback)()) { renderCallback_ = callback; }

  bool open(SDCardManager& card, freeink::FreeInkDisplay& display, const char* path,
            uint32_t savedChar, uint16_t width, uint16_t height, TextSize textSize,
            uint32_t savedSpine = 0, Typeface typeface = Typeface::Sans);
  static const freeink::ui::BitmapFont& fontFor(TextSize size, Typeface typeface);
  void close();
  bool render(freeink::FreeInkDisplay& display, const char* action = nullptr, uint32_t actionStart = 0);
  Move next(freeink::FreeInkDisplay& display);
  Move previous(freeink::FreeInkDisplay& display);
  uint32_t page() const { return page_; }
  size_t indexCapacity() const { return indexArena_.capacity(); }
  uint32_t pageCount() const { return cacheReader_.pageCount(); }
  uint32_t characterOffset() const { return character_; }
  bool isEpub() const { return epub_; }
  uint32_t spine() const { return spine_; }
  uint32_t spineCount() const { return epub_ ? catalog_.spineCount() : 1; }
  uint32_t fingerprint() const { return fingerprint_; }
  uint32_t progressPage() const { return progressPage_; }
  freeink::book::BookStatus status() const { return status_; }
  const char* path() const { return path_; }
  TextSize textSize() const { return textSize_; }
  Typeface typeface() const { return typeface_; }

 private:
  static constexpr size_t SMALL_INDEX_BYTES = 4 * 1024;
  static constexpr size_t INDEX_BYTES = 32 * 1024;
  static constexpr size_t PAGE_BYTES = 20 * 1024;
  static constexpr size_t BUILD_BYTES = 112 * 1024;
  static constexpr size_t CATALOG_LIMIT = 64 * 1024;
  static constexpr size_t LAYOUT_BYTES = 60 * 1024;
  static constexpr size_t IMAGE_BYTES = 96 * 1024;
  bool prepareCatalog(freeink::FreeInkDisplay& display);
  bool canRebuildCache();
  bool loadCatalog();
  bool prepareCache(freeink::FreeInkDisplay& display, uint32_t chapter, const char* noteHref);
  bool openChapter(freeink::FreeInkDisplay& display, uint32_t spine, uint32_t character,
                   const char* noteHref = nullptr);
  bool restorePage(freeink::FreeInkDisplay& display, uint32_t spine, uint32_t page,
                   uint32_t character);
  bool seekPage(uint32_t character);
  bool seekAnchor(uint32_t offset);
  freeink::book::BookStatus decodePage(uint32_t index, freeink::book::Page& page);
  bool readPage(freeink::book::Page& page);
  void collectNotes(const freeink::book::Page& page);
  Move moveChapter(freeink::FreeInkDisplay& display, bool forward);
  bool readIndex();
  bool readIndex(size_t bytes);
  void notifyBuild();
  SdBookSource source_;
  SdCache cache_;
  freeink::book::PageCacheReader cacheReader_;
  freeink::book::BookCatalog catalog_;
  std::unique_ptr<uint8_t[]> catalogMemory_;
  freeink::book::Arena catalogArena_;
  std::unique_ptr<uint8_t[]> indexMemory_;
  std::unique_ptr<uint8_t[]> pageMemory_;
  freeink::book::Arena indexArena_;
  freeink::book::Arena pageArena_;
  std::optional<freeink::ui::BitmapBookFont> activeFont_;
  TextSize textSize_ = TextSize::Standard;
  Typeface typeface_ = Typeface::Sans;
  freeink::book::FontChain fonts_;
  freeink::book::LayoutParams layout_;
  char path_[128]{};
  char cacheName_[32]{};
  uint32_t generation_ = 0;
  uint32_t fingerprint_ = 0;
  uint32_t page_ = 0;
  uint32_t spine_ = 0;
  uint32_t firstPossibleSpine_ = 0;
  uint32_t lastPossibleSpine_ = 0;
  uint32_t character_ = 0;
  // PagePet credits consecutive IDs. Skip an ID when moving backward or
  // jumping to distinguish the new timing anchor from a forward turn.
  uint32_t progressPage_ = 0;
  struct NoteLink {
    const freeink::book::PageLink* link;
    const freeink::book::PageTextRun* marker;
  };
  NoteLink notes_[16]{};
  size_t noteCount_ = 0;
  uint32_t returnSpine_ = 0;
  uint32_t returnPage_ = 0;
  uint32_t returnCharacter_ = 0;
  uint32_t noteFirstPage_ = 0;
  bool inNote_ = false;
  bool epub_ = false;
  bool reusedCache_ = false;
  bool buildShown_ = false;
  void (*buildCallback_)() = nullptr;
  void (*renderCallback_)() = nullptr;
  freeink::book::BookStatus status_ = freeink::book::BookStatus::Ok;
};

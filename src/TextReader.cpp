#include "TextReader.h"

#include <epub/PackageParsers.h>
#include "BookFormat.h"

#include <Arduino.h>
#include <FreeInkDisplay.h>
#include <ReaderCondensedFont.h>
#include <ReaderCondensedSmallFont.h>
#include <ReaderSerifFont.h>
#include <ReaderSerifSmallFont.h>
#include <layout/ChapterLayout.h>

#include <cstdio>
#include <cstring>
#include <new>

using namespace freeink::book;

namespace {
// Always return the framebuffer, including after failed SD writes or parses.
class FrameLoan {
 public:
  explicit FrameLoan(freeink::FreeInkDisplay& display) : display_(display) {
    data = display_.lendBuildStorage(&size);
  }
  ~FrameLoan() { if (data) display_.returnBuildStorage(); }
  uint8_t* data;
  uint32_t size = 0;
 private:
  freeink::FreeInkDisplay& display_;
};

// Long chapters still give the ESP scheduler/watchdog time between pages.
class YieldingSink final : public PageSink {
 public:
  explicit YieldingSink(PageCacheWriter& writer) : writer_(writer) {}
  bool onPage(const Page& page) override {
    const bool okay = writer_.onPage(page);
    delay(1);
    return okay;
  }
  void onAnchor(uint32_t hash, uint32_t character) override { writer_.onAnchor(hash, character); }
 private:
  PageCacheWriter& writer_;
};
}

void TextReader::notifyBuild() {
  if (!buildShown_ && buildCallback_) buildCallback_();
  buildShown_ = true;
}

const freeink::ui::BitmapFont& TextReader::fontFor(TextSize size, Typeface typeface) {
  namespace ui = freeink::ui;
  const bool small = size == TextSize::Small;
  switch (typeface) {
    case Typeface::Serif: return small ? ui::kReaderSerifSmallFont : ui::kReaderSerifFont;
    case Typeface::Condensed: return small ? ui::kReaderCondensedSmallFont : ui::kReaderCondensedFont;
    default: return small ? ui::kReaderSmallFont : ui::kReaderFont;
  }
}

bool TextReader::open(SDCardManager& card, freeink::FreeInkDisplay& display, const char* path,
                      uint32_t savedChar, uint16_t width, uint16_t height, TextSize textSize,
                      uint32_t savedSpine, Typeface typeface) {
  close();
  buildShown_ = false;
  status_ = BookStatus::Ok;
  textSize_ = textSize;
  typeface_ = typeface;
  if (!path || strlen(path) >= sizeof(path_) || !isBookPath(path)) {
    status_ = BookStatus::Unsupported;
    return false;
  }
  if (!source_.open(card, path) || !cache_.open(card, bookIdFor(path))) {
    status_ = BookStatus::IoError;
    close();
    return false;
  }
  memcpy(path_, path, strlen(path) + 1);
  epub_ = isEpubPath(path);

  if (!fonts_.add(&activeFont_.emplace(fontFor(textSize_, typeface)))) { close(); return false; }
  layout_ = LayoutParams{};
  layout_.pageWidth = width;
  layout_.pageHeight = height;
  layout_.marginLeft = 26;
  layout_.marginRight = 26;
  layout_.marginTop = 32;
  layout_.marginBottom = 46;
  layout_.baseSizePx = textSize_ == TextSize::Small ? 18 : 22;
  layout_.font = &fonts_;

  const uint32_t fingerprintStart = millis();
  status_ = bookFingerprint(source_, epub_, &fingerprint_);
  if (status_ != BookStatus::Ok) { close(); return false; }
  if (epub_) {
    if (!prepareCatalog(display)) { close(); return false; }
    layout_.stylesheet = catalog_.stylesheet();
    if (catalog_.metadata().language[0]) layout_.language = catalog_.metadata().language;
  } else {
    Serial.printf("[reader] TXT fingerprint=%lums bytes=%lu\n",
                  static_cast<unsigned long>(millis() - fingerprintStart),
                  static_cast<unsigned long>(source_.size()));
  }
  const uint32_t fontFingerprint = 0x50455402u + static_cast<uint32_t>(typeface);
  generation_ = layoutGenerationHash(layout_, fontFingerprint ^ fingerprint_);
  firstPossibleSpine_ = 0;
  lastPossibleSpine_ = spineCount() - 1;
  const uint32_t firstSpine = savedSpine < spineCount() ? savedSpine : 0;
  if (!openChapter(display, firstSpine, firstSpine == savedSpine ? savedChar : 0)) {
    close();
    return false;
  }
  // Empty XHTML (common in covers/front matter) is valid. Find readable content.
  if (cacheReader_.pageCount() == 0 && moveChapter(display, true) != Move::Moved) {
    if (status_ == BookStatus::Ok) status_ = BookStatus::NotFound;
    close();
    return false;
  }
  if (firstSpine == 0) firstPossibleSpine_ = spine_;
  // Reopening for a font change starts a fresh timer without earning a page.
  progressPage_ += 2;
  return true;
}

bool TextReader::loadCatalog() {
  size_t bytes = 0;
  status_ = BookCatalog::residentBytes(cache_, &bytes);
  if (status_ != BookStatus::Ok) return false;
  if (bytes > CATALOG_LIMIT) { status_ = BookStatus::OutOfMemory; return false; }
  catalogMemory_.reset(new (std::nothrow) uint8_t[bytes]);
  if (!catalogMemory_) { status_ = BookStatus::OutOfMemory; return false; }
  catalogArena_.init(catalogMemory_.get(), bytes);
  uint8_t fingerprintBuffer[2048];
  Arena scratch(fingerprintBuffer, sizeof(fingerprintBuffer));
  status_ = catalog_.open(source_, cache_, catalogArena_, scratch);
  return status_ == BookStatus::Ok && catalog_.spineCount() > 0;
}

bool TextReader::canRebuildCache() {
  if (cache_.readIssue() == SdCache::ReadIssue::SizeError) status_ = BookStatus::IoError;
  if (status_ == BookStatus::IoError && cache_.readIssue() == SdCache::ReadIssue::InvalidOffset) {
    status_ = BookStatus::Stale;
  }
  return status_ != BookStatus::OutOfMemory && status_ != BookStatus::IoError;
}

bool TextReader::prepareCatalog(freeink::FreeInkDisplay& display) {
  if (loadCatalog()) return true;
  if (!canRebuildCache()) return false;
  catalog_ = BookCatalog{};
  catalogArena_.init(nullptr, 0);
  catalogMemory_.reset();
  {
    auto memory = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[BUILD_BYTES]);
    if (!memory) { status_ = BookStatus::OutOfMemory; return false; }
    notifyBuild();
    FrameLoan frame(display);
    if (!frame.data) { status_ = BookStatus::OutOfMemory; return false; }
    Arena tables(memory.get(), BUILD_BYTES);
    Arena parse(frame.data, frame.size);
    const uint32_t start = millis();
    status_ = BookCatalog::build(source_, cache_, tables, &parse);
    Serial.printf("[reader] catalog status=%s time=%lums tables=%u parse=%u\n",
                  bookStatusName(status_), static_cast<unsigned long>(millis() - start),
                  static_cast<unsigned>(tables.highWater()), static_cast<unsigned>(parse.highWater()));
    if (status_ != BookStatus::Ok) { cache_.abortWrite(); return false; }
  }
  return loadCatalog();
}

bool TextReader::readIndex() {
  if (readIndex(SMALL_INDEX_BYTES)) return true;
  if (status_ != BookStatus::OutOfMemory || !indexMemory_) return false;
  // Release the small arena before retrying long chapters or dense anchor tables.
  cacheReader_ = PageCacheReader{};
  indexArena_.init(nullptr, 0);
  indexMemory_.reset();
  return readIndex(INDEX_BYTES);
}

bool TextReader::readIndex(size_t bytes) {
  indexMemory_.reset(new (std::nothrow) uint8_t[bytes]);
  if (!indexMemory_) { status_ = BookStatus::OutOfMemory; return false; }
  indexArena_.init(indexMemory_.get(), bytes);
  status_ = cacheReader_.open(cache_, cacheName_, generation_, indexArena_);
  if (status_ != BookStatus::Ok || cacheReader_.isPartial()) return false;
  // pageForChar uses binary search. Check the resident index before seeking,
  // allowing equal offsets for pages without additional text.
  uint32_t previous = 0;
  for (uint32_t i = 0; i < cacheReader_.pageCount(); ++i) {
    const uint32_t start = cacheReader_.charStart(i);
    if (start < previous || start > cacheReader_.totalChars()) {
      status_ = BookStatus::Stale;
      return false;
    }
    previous = start;
  }
  return true;
}

bool TextReader::prepareCache(freeink::FreeInkDisplay& display, uint32_t chapter, const char* noteHref) {
  reusedCache_ = readIndex();
  if (reusedCache_) return true;
  if (!canRebuildCache()) return false;
  cacheReader_ = PageCacheReader{};
  indexArena_.init(nullptr, 0);
  indexMemory_.reset();
  {
    auto buildMemory = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[BUILD_BYTES]);
    if (!buildMemory) { status_ = BookStatus::OutOfMemory; return false; }
    notifyBuild();
    FrameLoan frame(display);
    if (!frame.data) { status_ = BookStatus::OutOfMemory; return false; }
    Arena index(frame.data, frame.size);
    PageCacheWriter writer;
    if (!writer.begin(cache_, cacheName_, generation_, index)) {
      status_ = BookStatus::IoError;
      cache_.abortWrite();
      return false;
    }
    YieldingSink sink(writer);
    uint32_t totalChars = 0;
    const uint32_t start = millis();
    Arena buildArena(buildMemory.get(), epub_ ? LAYOUT_BYTES : BUILD_BYTES);
    if (epub_) {
      ZipEntry entry;
      char href[512];
      if (noteHref) {
        const auto* found = catalog_.zip().find(noteHref);
        status_ = found ? BookStatus::Ok : BookStatus::NotFound;
        if (found) entry = *found;
      } else {
        status_ = catalog_.spineEntry(chapter, &entry);
        if (status_ == BookStatus::Ok) status_ = catalog_.spineHref(chapter, href, sizeof(href));
      }
      if (status_ == BookStatus::Ok) {
        Arena parse(buildMemory.get() + LAYOUT_BYTES, BUILD_BYTES - LAYOUT_BYTES);
        ChapterLayoutSession session;
        status_ = session.begin(source_, &catalog_.zip(), source_, entry, noteHref ? noteHref : href, layout_, buildArena, sink, &parse);
        while (status_ == BookStatus::Ok && !session.done()) {
          status_ = session.step(4);
          delay(1);
        }
        totalChars = session.totalChars();
      }
    } else {
      status_ = ChapterLayout::layoutPlainText(source_, layout_, buildArena, sink, nullptr, &totalChars);
    }
    Serial.printf("[reader] layout spine=%s status=%s time=%lums arena=%u index=%u\n",
                  cacheName_, bookStatusName(status_), static_cast<unsigned long>(millis() - start),
                  static_cast<unsigned>(buildArena.highWater()), static_cast<unsigned>(index.highWater()));
    if (status_ != BookStatus::Ok || writer.failed()) {
      if (writer.failed()) status_ = BookStatus::IoError;
      cache_.abortWrite();
      return false;
    }
    writer.setTotalChars(totalChars);
    if (!writer.finish()) { status_ = BookStatus::IoError; cache_.abortWrite(); return false; }
  }
  return readIndex();
}

bool TextReader::openChapter(freeink::FreeInkDisplay& display, uint32_t chapter, uint32_t character,
                             const char* noteHref) {
  // Build memory and reading memory never coexist. Keep the logical position
  // intact until the new chapter has opened, so an SD failure saves the old one.
  noteCount_ = 0;
  cacheReader_ = PageCacheReader{};
  indexArena_.init(nullptr, 0);
  pageArena_.init(nullptr, 0);
  indexMemory_.reset();
  pageMemory_.reset();
  if (noteHref) {
    snprintf(cacheName_, sizeof(cacheName_), "n%08lx-%08lx.fibp",
             static_cast<unsigned long>(ZipCatalog::hashPath(noteHref)),
             static_cast<unsigned long>(generation_));
  } else if (!pageCacheName(chapter, generation_, cacheName_, sizeof(cacheName_))) {
    status_ = BookStatus::Unsupported;
    return false;
  }
  if (!prepareCache(display, chapter, noteHref)) return false;
  pageMemory_.reset(new (std::nothrow) uint8_t[PAGE_BYTES]);
  if (!pageMemory_) { status_ = BookStatus::OutOfMemory; return false; }
  pageArena_.init(pageMemory_.get(), PAGE_BYTES);
  if (!seekPage(character)) return false;
  spine_ = chapter;
  // Retain a valid resume offset inside the page across repeated reflows.
  character_ = character <= cacheReader_.totalChars() ? character : cacheReader_.charStart(page_);
  return true;
}

TextReader::Move TextReader::moveChapter(freeink::FreeInkDisplay& display, bool forward) {
  uint32_t chapter = spine_;
  const uint32_t oldSpine = spine_, oldCharacter = character_, oldPage = page_;
  const bool hadNotes = noteCount_ != 0;
  while (forward ? chapter < lastPossibleSpine_ : chapter > firstPossibleSpine_) {
    chapter = forward ? chapter + 1 : chapter - 1;
    if (!openChapter(display, chapter, forward ? 0 : UINT32_MAX)) {
      spine_ = oldSpine;
      character_ = oldCharacter;
      page_ = oldPage;
      return Move::Error;
    }
    if (cacheReader_.pageCount() > 0) return Move::Moved;
  }
  if (spine_ == oldSpine) return Move::End;
  // Only empty chapters followed. Remember the boundary for this open book
  // so another press leaves the current page and its buffers alone.
  if (!restorePage(display, oldSpine, oldPage, oldCharacter)) {
    spine_ = oldSpine;
    character_ = oldCharacter;
    page_ = oldPage;
    return Move::Error;
  }
  // Opening a chapter released the page that owned the note links. A cold
  // build redraws it in next/previous, but a cache hit leaves the screen as is.
  if (hadNotes && !buildShown_) {
    Page source{};
    if (!readPage(source)) return Move::Error;
    collectNotes(source);
  }
  if (forward) lastPossibleSpine_ = oldSpine;
  else firstPossibleSpine_ = oldSpine;
  return Move::End;
}

TextReader::Move TextReader::next(freeink::FreeInkDisplay& display) {
  buildShown_ = false;
  Move result = Move::Moved;
  if (page_ + 1 < pageCount()) ++page_;
  else if (inNote_) return Move::End;
  else result = moveChapter(display, true);
  if (result == Move::Moved) {
    character_ = cacheReader_.charStart(page_);
    if (!inNote_) ++progressPage_;
  }
  if (result == Move::End && buildShown_ && !render(display)) return Move::Error;
  return result;
}

TextReader::Move TextReader::previous(freeink::FreeInkDisplay& display) {
  buildShown_ = false;
  Move result = Move::Moved;
  if (inNote_ && page_ == noteFirstPage_) return Move::End;
  if (page_ > 0) --page_;
  else result = moveChapter(display, false);
  if (result == Move::Moved) {
    character_ = cacheReader_.charStart(page_);
    if (!inNote_) progressPage_ += 2;
  }
  if (result == Move::End && buildShown_ && !render(display)) return Move::Error;
  return result;
}

void TextReader::collectNotes(const Page& page) {
  if (!epub_ || inNote_) return;
  for (size_t i = 0; i < page.linkCount && noteCount_ < sizeof(notes_) / sizeof(notes_[0]); ++i) {
    const auto& link = page.links[i];
    if (!link.fragment[0]) continue;
    bool duplicate = false;
    for (size_t n = 0; n < noteCount_; ++n) {
      const auto& existing = *notes_[n].link;
      if (strcmp(existing.target, link.target) == 0 && strcmp(existing.fragment, link.fragment) == 0) {
        duplicate = true;
        break;
      }
    }
    if (duplicate) continue;
    for (size_t r = 0; r < page.runCount; ++r) {
      const auto& run = page.runs[r];
      if ((run.styleFlags & StyleSuperscript) && run.x == link.x &&
          run.baselineY == link.y + run.sizePx) {
        notes_[noteCount_++] = {&link, &run};
        break;
      }
    }
  }
}

void TextReader::noteLabel(size_t index, char* label, size_t capacity) const {
  if (!capacity) return;
  label[0] = '\0';
  if (index >= noteCount_) return;
  const auto& marker = *notes_[index].marker;
  // A superscript run can include the space after the preceding word.
  const char* text = marker.text;
  size_t bytes = marker.len;
  while (bytes && *text == ' ') {
    ++text;
    --bytes;
  }
  size_t length = bytes < capacity - 1 ? bytes : capacity - 1;
  while (length && length < bytes && (static_cast<uint8_t>(text[length]) & 0xc0) == 0x80) --length;
  memcpy(label, text, length);
  label[length] = '\0';
}

TextReader::JumpResult TextReader::openNote(freeink::FreeInkDisplay& display, size_t index) {
  if (inNote_ || index >= noteCount_) return JumpResult::Missing;
  const auto& link = *notes_[index].link;
  const uint32_t anchor = ZipCatalog::hashPath(link.fragment);
  int chapter = link.target[0] ? catalog_.spineIndexForHref(link.target) : static_cast<int>(spine_);
  char href[160]{};
  if (chapter < 0 && !catalog_.zip().find(link.target)) {
    // The SDK can store a fragment-only link as the source directory.
    char sourceHref[512], directory[512];
    status_ = catalog_.spineHref(spine_, sourceHref, sizeof(sourceHref));
    if (status_ != BookStatus::Ok) return JumpResult::Error;
    if (!dirName(sourceHref, directory, sizeof(directory)) || strcmp(link.target, directory) != 0) {
      return JumpResult::Missing;
    }
    chapter = static_cast<int>(spine_);
  }
  if (chapter < 0 &&
      snprintf(href, sizeof(href), "%s", link.target) >= static_cast<int>(sizeof(href))) {
    return JumpResult::Missing;
  }
  returnSpine_ = spine_;
  returnCharacter_ = character_;
  returnPage_ = page_;
  const bool changeChapter = chapter != static_cast<int>(spine_);
  if (changeChapter &&
      !openChapter(display, chapter < 0 ? spine_ : static_cast<uint32_t>(chapter), 0,
                   chapter < 0 ? href : nullptr)) return JumpResult::Error;
  uint32_t offset = 0;
  if (!cacheReader_.pageCount() || !cacheReader_.charForAnchor(anchor, &offset)) {
    if (changeChapter) {
      Page source{};
      if (!restorePage(display, returnSpine_, returnPage_, returnCharacter_) || !readPage(source)) return JumpResult::Error;
      collectNotes(source);
    }
    return JumpResult::Missing;
  }
  if (!seekAnchor(offset)) return JumpResult::Error;
  character_ = cacheReader_.charStart(page_);
  noteFirstPage_ = page_;
  inNote_ = true;
  return JumpResult::Opened;
}

bool TextReader::returnFromNote(freeink::FreeInkDisplay& display) {
  if (!inNote_) return false;
  inNote_ = false;
  return restorePage(display, returnSpine_, returnPage_, returnCharacter_);
}

bool TextReader::restorePage(freeink::FreeInkDisplay& display, uint32_t spine, uint32_t page,
                             uint32_t character) {
  if (!openChapter(display, spine, character)) return false;
  if (page < pageCount() && cacheReader_.charStart(page) == cacheReader_.charStart(page_)) page_ = page;
  return true;
}

size_t TextReader::contentsCount() const {
  if (!epub_) return 0;
  if (hasNamedContents()) return catalog_.tocCount();
  return spineCount() > 1 ? spineCount() : 0;
}

int TextReader::currentContentsEntry() const {
  if (!contentsCount()) return -1;
  if (!hasNamedContents()) return static_cast<int>(spine_);
  const int chapter = static_cast<int>(spine_);
  for (int index = catalog_.tocIndexForSpine(chapter); index >= 0; --index) {
    BookCatalog::TocItem item{};
    char title[2], fragment[512];
    if (catalog_.tocItem(index, &item, title, sizeof(title), fragment, sizeof(fragment)) != BookStatus::Ok) break;
    if (item.spineIndex < 0 || item.spineIndex > chapter) continue;
    if (item.spineIndex < chapter) break;
    uint32_t offset = 0;
    if (!item.hasFragment ||
        (cacheReader_.charForAnchor(ZipCatalog::hashPath(fragment), &offset) && offset <= character_)) {
      return index;
    }
  }
  return chapter > 0 ? catalog_.tocIndexForSpine(chapter - 1) : -1;
}

bool TextReader::contentsEntry(size_t index, char* title, size_t capacity, uint8_t& depth) const {
  BookCatalog::TocItem item{};
  char fragment[2];
  if (catalog_.tocItem(index, &item, title, capacity, fragment, sizeof(fragment)) != BookStatus::Ok) {
    return false;
  }
  depth = item.depth;
  return true;
}

TextReader::JumpResult TextReader::jumpToContents(freeink::FreeInkDisplay& display, size_t index) {
  if (index >= contentsCount()) return JumpResult::Missing;
  BookCatalog::TocItem item{};
  char fragment[512];
  if (hasNamedContents()) {
    char title[2];
    status_ = catalog_.tocItem(index, &item, title, sizeof(title), fragment, sizeof(fragment));
    if (status_ != BookStatus::Ok) return JumpResult::Error;
    if (item.spineIndex < 0) return JumpResult::Missing;
  } else {
    item.spineIndex = static_cast<int>(index);
  }

  const uint32_t sourceSpine = spine_, sourcePage = page_, sourceCharacter = character_;
  const auto targetSpine = static_cast<uint32_t>(item.spineIndex);
  const bool changeChapter = targetSpine != sourceSpine;
  if (changeChapter && !openChapter(display, targetSpine, 0)) return JumpResult::Error;
  uint32_t offset = 0;
  if (!pageCount() || (item.hasFragment && !cacheReader_.charForAnchor(ZipCatalog::hashPath(fragment), &offset))) {
    if (changeChapter && !restorePage(display, sourceSpine, sourcePage, sourceCharacter)) {
      return JumpResult::Error;
    }
    return JumpResult::Missing;
  }
  if (item.hasFragment) {
    if (!seekAnchor(offset)) return JumpResult::Error;
  } else {
    page_ = 0;
  }
  character_ = offset;
  progressPage_ += 2;
  return JumpResult::Opened;
}

bool TextReader::seekAnchor(uint32_t offset) {
  // Unlike an old save after a book edit, an anchor comes from this
  // exact layout. Clamping a corrupt one would silently save the last page.
  if (offset <= cacheReader_.totalChars()) return seekPage(offset);
  status_ = BookStatus::Stale;
  cache_.remove(cacheName_);
  return false;
}

bool TextReader::seekPage(uint32_t character) {
  const uint32_t target = cacheReader_.pageForChar(character);
  // A shifted index entry can put a saved character on the preceding
  // page, whose own start still matches. Verify the upper bound only
  // for seeks inside a cached page, reusing the render buffer.
  if (reusedCache_ && target + 1 < pageCount() && character > cacheReader_.charStart(target)) {
    Page next{};
    const auto result = decodePage(target + 1, next);
    // A genuinely oversized neighbor must not block this page.
    if (result != BookStatus::Ok && result != BookStatus::OutOfMemory) {
      status_ = result;
      return false;
    }
  }
  page_ = target;
  return true;
}

BookStatus TextReader::decodePage(uint32_t index, Page& page) {
  noteCount_ = 0;
  pageArena_.reset();
  auto result = cacheReader_.readPage(index, pageArena_, &page);
  if (result == BookStatus::Ok && page.charStart != cacheReader_.charStart(index)) {
    result = BookStatus::Stale;
  }
  if (result == BookStatus::Stale) cache_.remove(cacheName_);
  return result;
}

bool TextReader::readPage(Page& page) {
  status_ = decodePage(page_, page);
  // Corrupt record counts can exhaust the fixed decode arena before
  // bounds checks run. Keep fresh builds if the page really is too large.
  if (reusedCache_ && status_ == BookStatus::OutOfMemory) cache_.remove(cacheName_);
  return status_ == BookStatus::Ok;
}

bool TextReader::render(freeink::FreeInkDisplay& display, const char* action, uint32_t actionStart) {
  if (!display.getFrameBuffer()) return false;
  const uint32_t start = millis();
  Page page{};
  if (!readPage(page)) return false;
  display.clearScreen();
  FrameTarget target{display.getFrameBuffer(), static_cast<int16_t>(display.getDisplayWidth()),
                     static_cast<int16_t>(display.getDisplayHeight()),
                     static_cast<int16_t>(display.getDisplayWidthBytes()), FrameFormat::Mono1Dithered,
                     FrameRotation::Portrait};
  PageRenderer::renderText(page, fonts_, target);
  if (epub_ && page.imageCount) {
    // No resident decoder on text pages. Large/unsupported illustrations may
    // be omitted, but an actual SD read error must enter the normal retry path.
    auto imageMemory = std::unique_ptr<uint8_t[]>(new (std::nothrow) uint8_t[IMAGE_BYTES]);
    BookStatus imageStatus = BookStatus::OutOfMemory;
    if (imageMemory) {
      Arena images(imageMemory.get(), IMAGE_BYTES);
      imageStatus = PageRenderer::renderImages(page, source_, catalog_.zip(), images, target);
    }
    if (imageStatus == BookStatus::IoError || imageStatus == BookStatus::Truncated) {
      status_ = imageStatus;
      return false;
    }
    if (imageStatus != BookStatus::Ok) Serial.printf("[reader] image skipped: %s\n", bookStatusName(imageStatus));
  }
  collectNotes(page);
  if (renderCallback_) renderCallback_();
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
  const uint32_t finished = millis();
  Serial.printf("[reader] chapter %lu/%lu page %lu/%lu render=%lums free=%u largest=%u action=%s total=%lums\n",
                static_cast<unsigned long>(spine_ + 1), static_cast<unsigned long>(spineCount()),
                static_cast<unsigned long>(page_ + 1), static_cast<unsigned long>(pageCount()),
                static_cast<unsigned long>(finished - start), static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(ESP.getMaxAllocHeap()), action ? action : "render",
                static_cast<unsigned long>(finished - (action ? actionStart : start)));
  return true;
}

void TextReader::close() {
  source_.close();
  cache_.close();
  cacheReader_ = PageCacheReader{};
  catalog_ = BookCatalog{};
  fonts_ = FontChain{};
  activeFont_.reset();
  layout_ = LayoutParams{};
  pageArena_.init(nullptr, 0);
  indexArena_.init(nullptr, 0);
  catalogArena_.init(nullptr, 0);
  pageMemory_.reset();
  indexMemory_.reset();
  catalogMemory_.reset();
  path_[0] = '\0';
  page_ = spine_ = character_ = 0;
  epub_ = false;
  inNote_ = false;
  noteCount_ = 0;
}

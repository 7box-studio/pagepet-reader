#include <Arduino.h>
#include <BoardConfig.h>
#include <DragonAccessories.h>
#include <DragonSprite.h>
#include <FreeInkDisplay.h>
#include <FreeInkUIDisplayTarget.h>
#include <InputManager.h>
#include <PowerManager.h>
#include <ReaderFont.h>
#include <SDCardManager.h>
#include <XteinkDetect.h>
#include <companion_engine.h>
#include <progression.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "Storage.h"
#include "Strings.h"
#include "TextReader.h"
#include "BookFormat.h"
#include "ReadingState.h"
#include "ReaderChrome.h"
#include "LibraryBrowser.h"
#include "PetCalendar.h"
#include "PetProgress.h"
#include "FinishedShelf.h"
#include "ReadingNook.h"

namespace {
namespace ui = freeink::ui;

constexpr char STATE_PATH[] = "/.pagepet/state.dat";
constexpr char POSITIONS_DIR[] = "/.pagepet/positions";
constexpr char PET_PATH[] = "/.pagepet/pet.dat";
constexpr char PET_BACKUP_PATH[] = "/.pagepet/pet.dat.bak";
constexpr char SETTINGS_PATH[] = "/.pagepet/settings.dat";
constexpr uint32_t STATE_MAGIC = READING_STATE_MAGIC;
constexpr uint32_t STATE_VERSION = READING_STATE_VERSION;
constexpr uint32_t SETTINGS_MAGIC = 0x50504c31;
constexpr uint32_t SETTINGS_VERSION = 3;
enum HomeItem : uint8_t { ResumeItem, LibraryItem, PetItem, SettingsItem, HomeItemCount };
enum PetMenuItem : uint8_t { CalendarItem, AccessoriesItem, AchievementsItem, ShelfItem, PetMenuCount };
enum SettingsItemIndex : uint8_t { LanguageItem, ReadingStyleItem, ClockItem, SettingsItemCount };

using SavedState = ReadingState;

struct SavedSettings {
  uint32_t magic;
  uint32_t version;
  uint32_t language;
  uint32_t textSize;
  uint32_t typeface;
  uint32_t checksum;
};

uint32_t checksum(const void* data, size_t size) {
  uint32_t hash = 2166136261u;
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 16777619u;
  return hash;
}

const auto& pins = BoardConfig::XTEINK_X3.display;
freeink::FreeInkDisplay display(pins.sclk, pins.mosi, pins.cs, pins.dc, pins.rst, pins.busy);
InputManager input;
SDCardManager& card = SDCardManager::getInstance();
TextReader reader;
ReaderChrome chrome;
LibraryBrowser library;
companion::CompanionEngine pet;
freeink::Rtc petRtc;
constexpr size_t PET_BASE_BYTES = companion::CompanionEngine::kRecordSize;
constexpr size_t PET_LEGACY_JOURNAL_BYTES = PET_BASE_BYTES + 4 * sizeof(uint32_t);
constexpr size_t PET_GOAL_JOURNAL_BYTES = PET_BASE_BYTES + 6 * sizeof(uint32_t);
constexpr size_t PET_OUTFIT_BYTES = PET_BASE_BYTES + 7 * sizeof(uint32_t);
constexpr size_t PET_SHELF_BYTES = PET_BASE_BYTES + 14 * sizeof(uint32_t);
constexpr size_t PET_BYTES = PET_SHELF_BYTES + sizeof(uint32_t);
// Only previous firmware's earned rewards are grandfathered. Re-evaluating its
// thresholds on every boot would unlock low-cost items for new readers too.
uint32_t legacyRewards = 0;
petProgress::Bookmark bookmark;
uint32_t seenAccessories = 0;
uint32_t lastBookPath = 0, lastBookFingerprint = 0;
uint32_t shelfFirst = 0, shelfCount = 0;
bool shelfConfirm = false;
uint64_t petHistory = 0;
unsigned bestPetStreak = 0;
uint32_t equippedAccessories = 0;
bool petJournalDirty = false;
bool petJournalReady = false;
// Identify the last journal loaded or committed, including older formats.
size_t petRecordSize = 0;
uint32_t petRecordChecksum = 0;
constexpr uint16_t MAX_DAILY_GOAL = 50;
struct DailyGoal {
  uint16_t before = companion::CompanionEngine::kDefaultDailyGoal;
  uint16_t after = companion::CompanionEngine::kDefaultDailyGoal;
  uint32_t startsOn = 0;

  uint16_t forDay(int32_t day) const {
    return day >= 0 && static_cast<uint32_t>(day) >= startsOn ? after : before;
  }
};
DailyGoal dailyGoal;
uint16_t pendingGoal = companion::CompanionEngine::kDefaultDailyGoal;
bool calendarGoalSelected = false;
int calendarPastMonth = -1;
int calendarCurrentMonth = -1;
bool calendarHasPrevious = false;
// The wardrobe journal saves these IDs as bit positions. Append new items.
enum AccessoryId : uint8_t {
  NoAccessory, Lantern, PocketBook, RoundGlasses, ReadingCap, StarMedal, SquareGlasses, TopHat, RibbonMedal,
  ReadingScarf, BookSatchel, ReaderCrown, Daisy, MoonPendant, StargazerHat, AccessoryCount
};
enum class AccessorySlot : uint8_t { None, Paw, Eyes, Head, Chest };
struct Accessory {
  strings::Text name;
  AccessorySlot slot;
};
constexpr Accessory accessories[] = {
    {strings::Text::PetAccessoryNone, AccessorySlot::None},
    {strings::Text::PetAccessoryLantern, AccessorySlot::Paw},
    {strings::Text::PetAccessoryBook, AccessorySlot::Paw},
    {strings::Text::PetAccessoryGlasses, AccessorySlot::Eyes},
    {strings::Text::PetAccessoryCap, AccessorySlot::Head},
    {strings::Text::PetAccessoryStar, AccessorySlot::Chest},
    {strings::Text::PetAccessorySquare, AccessorySlot::Eyes},
    {strings::Text::PetAccessoryTopHat, AccessorySlot::Head},
    {strings::Text::PetAccessoryRibbon, AccessorySlot::Chest},
    {strings::Text::PetAccessoryScarf, AccessorySlot::Chest},
    {strings::Text::PetAccessorySatchel, AccessorySlot::Paw},
    {strings::Text::PetAccessoryCrown, AccessorySlot::Head},
    {strings::Text::PetAccessoryDaisy, AccessorySlot::Paw},
    {strings::Text::PetAccessoryMoon, AccessorySlot::Chest},
    {strings::Text::PetAccessoryStargazer, AccessorySlot::Head},
};
// Menu order determines the price, independently of the on-card IDs.
constexpr unsigned rewardStep = 250;
constexpr AccessoryId rewardOrder[] = {
    NoAccessory, Lantern, Daisy, ReadingCap, RoundGlasses, ReadingScarf, PocketBook, MoonPendant,
    TopHat, StarMedal, BookSatchel, SquareGlasses, RibbonMedal, ReaderCrown, StargazerHat,
};
constexpr size_t accessoryCount = sizeof(accessories) / sizeof(accessories[0]);
static_assert(accessoryCount == AccessoryCount && accessoryCount <= 29);
static_assert(sizeof(rewardOrder) / sizeof(rewardOrder[0]) == accessoryCount);
constexpr auto rewardRanks = [] {
  std::array<unsigned char, accessoryCount> ranks{};
  for (size_t row = 0; row < accessoryCount; ++row) ranks[rewardOrder[row]] = row;
  return ranks;
}();
static_assert([] {
  for (size_t i = 0; i < accessoryCount; ++i) if (rewardOrder[rewardRanks[i]] != i) return false;
  return true;
}());
constexpr uint32_t ACCESSORY_MASK_FLAG = UINT32_C(1) << 31;
constexpr uint32_t ACCESSORY_BITS = ((UINT32_C(1) << accessoryCount) - 1) & ~UINT32_C(1);
size_t petSelection = CalendarItem;
bool offerAchievementClock = false;
size_t accessorySelection = 0;
petCalendar::Date pendingDate{};
size_t dateField = 0;

uint32_t accessoryBit(size_t id) { return id == NoAccessory ? 0 : UINT32_C(1) << id; }

size_t firstWornAccessory() {
  for (size_t i = 1; i < accessoryCount; ++i) {
    if (equippedAccessories & accessoryBit(i)) return i;
  }
  return NoAccessory;
}

unsigned requiredPages(size_t id) { return rewardRanks[id] * rewardStep; }

bool accessoryAvailable(size_t id) {
  return (legacyRewards & accessoryBit(id)) || pet.state().valid_pages >= requiredPages(id);
}

struct WardrobeProgress {
  unsigned unlocked = 0;
  size_t next = NoAccessory;
  size_t fresh = NoAccessory;
};

WardrobeProgress wardrobeProgress() {
  WardrobeProgress result;
  for (const auto id : rewardOrder) {
    if (id == NoAccessory) continue;
    if (accessoryAvailable(id)) {
      ++result.unlocked;
      if (!result.fresh && !(seenAccessories & accessoryBit(id))) result.fresh = id;
    } else if (!result.next) {
      result.next = id;
    }
  }
  return result;
}

// Store the old room tier above the accessory bits. It is a floor, not a
// change to lifetime page counts, so the next milestone still costs the same.
constexpr unsigned roomShift = 29;
uint32_t previousRewards() {
  const auto& state = pet.state();
  constexpr unsigned thresholds[] = {0, 5, 20, 50, 10, 25, 75, 100, 150};
  static_assert(sizeof(thresholds) / sizeof(thresholds[0]) == ReadingScarf);
  uint32_t mask = equippedAccessories;
  for (size_t id = 1; id < ReadingScarf; ++id)
    if (state.valid_pages >= thresholds[id]) mask |= accessoryBit(id);
  if (state.valid_pages >= 35) mask |= accessoryBit(BookSatchel);
  if (bestPetStreak >= 3) mask |= accessoryBit(ReadingScarf);
  if (companion::levelForXp(state.total_xp) >= 3) mask |= accessoryBit(ReaderCrown);
  const uint32_t tier = state.valid_pages >= 500 ? 3 : state.valid_pages >= 300 ? 2 :
                        state.valid_pages >= 150 ? 1 : 0;
  return mask | (tier << roomShift);
}

unsigned nookTier() {
  const unsigned earned = std::min<unsigned>(3, pet.state().valid_pages / readingNook::step);
  return std::max<unsigned>(legacyRewards >> roomShift, earned);
}

uint32_t outfitWith(size_t id, bool removeWorn = false) {
  if (id == NoAccessory) return 0;
  const uint32_t bit = accessoryBit(id);
  if (removeWorn && (equippedAccessories & bit)) return equippedAccessories & ~bit;
  uint32_t outfit = equippedAccessories;
  for (size_t i = 1; i < accessoryCount; ++i) {
    if (accessories[i].slot == accessories[id].slot) outfit &= ~accessoryBit(i);
  }
  return outfit | bit;
}

enum class Screen : uint8_t {
  Home, Library, Reading, ReadingSettings, ReadingMenu, Contents, Note, Companion, Calendar,
  Accessories, Achievements, Shelf, PetClock, PetGoal, Settings, Language, Error
};
Screen screen = Screen::Home;
bool cardReady = false;
strings::Text mountError = strings::Text::NoCard;
size_t selection = LibraryItem;
SavedState saved{};
// One extra record lets the reader switch books during a temporary SD failure.
SavedState pendingArchive{};
strings::Language language = strings::Language::English;
TextReader::TextSize textSize = TextReader::TextSize::Standard;
TextReader::Typeface typeface = TextReader::Typeface::Sans;
constexpr size_t TEXT_SIZE_COUNT = 2;
constexpr size_t TEXT_CHOICES = TEXT_SIZE_COUNT + static_cast<size_t>(TextReader::Typeface::Count);
size_t textSelection = 0;
Screen textSettingsParent = Screen::Reading;
Screen clockParent = Screen::Calendar;
size_t settingsSelection = LanguageItem;
strings::Language pendingLanguage = strings::Language::English;
bool settingsReady = false;
bool readingStyleUnsaved = false;
enum class PositionSave : uint8_t { Clean, RewriteOnResume, Pending };
PositionSave positionSave = PositionSave::Clean;
uint32_t lastStateWriteMs = 0;
bool wakePowerReleasePending = true;
char errorText[64]{};
char errorPath[sizeof(saved.path)]{};
bool errorIsLibrary = false;
size_t readingMenuSelection = 0;
size_t contentsSelection = 0;
int contentsCurrent = -1;

const char* uiText(strings::Text key) { return strings::tr(key, language); }

ui::DisplayTarget canvas() {
  ui::DisplayTarget target(display.getFrameBuffer(), display.getDisplayWidth(), display.getDisplayHeight(),
                           display.getDisplayWidthBytes());
  target.setFont(ui::kReaderFont);
  return target;
}

void label(ui::DisplayTarget& target, int x, int y, int w, const char* value,
           ui::TextAlign align = ui::TextAlign::Left) {
  const int available = target.logicalWidth() - x - 24;
  if (w > available) w = available;
  ui::TextStyle style{};
  style.align = align;
  target.text({static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(w), 30}, value, style);
}

bool previousReleased() {
  return input.wasReleased(InputManager::BTN_UP) || input.wasReleased(InputManager::BTN_LEFT);
}

bool nextReleased() {
  return input.wasReleased(InputManager::BTN_DOWN) || input.wasReleased(InputManager::BTN_RIGHT);
}

void drawChrome(Screen view, bool resumable = false) {
  ReaderButtonHints hints{};
  if (view == Screen::Home) {
    if (cardReady) {
      if (saved.path[0]) {
        hints.back = uiText(resumable ? strings::Text::HintResume : strings::Text::HintRetry);
      }
      hints.confirm = uiText(strings::Text::HintChoose);
      hints.previous = uiText(strings::Text::HintUp);
      hints.next = uiText(strings::Text::HintDown);
      hints.previousSide = hints.nextSide = true;
    } else hints.confirm = uiText(strings::Text::HintRetry);
  } else if (view == Screen::Library) {
    hints = {uiText(library.atRoot() ? strings::Text::HintHome : strings::Text::HintParent),
             library.count() ? uiText(strings::Text::HintOpen) : "",
             library.count() ? uiText(strings::Text::HintUp) : "",
             library.count() ? uiText(strings::Text::HintDown) : "", library.count() > 0, library.count() > 0};
  } else if (view == Screen::Reading) {
    hints = {uiText(strings::Text::HintBooks),
             uiText(reader.noteCount() ? strings::Text::Notes :
                    reader.contentsCount() ? strings::Text::HintMenu : strings::Text::HintText),
             uiText(strings::Text::HintPrevious), uiText(strings::Text::HintNext), true, true};
  } else if (view == Screen::ReadingMenu || view == Screen::Contents) {
    hints = {uiText(strings::Text::HintRead), uiText(strings::Text::HintOpen),
             uiText(strings::Text::HintUp), uiText(strings::Text::HintDown), true, true};
  } else if (view == Screen::Note) {
    hints = {uiText(strings::Text::HintRead), "", uiText(strings::Text::HintPrevious),
             uiText(strings::Text::HintNext), true, true};
  } else if (!settingsReady && (view == Screen::Settings || view == Screen::ReadingSettings)) {
    hints.back = uiText(view == Screen::Settings ? strings::Text::HintHome : strings::Text::HintRead);
    hints.confirm = uiText(strings::Text::HintRetry);
  } else if (view == Screen::Settings || view == Screen::Language || view == Screen::ReadingSettings) {
    hints = {uiText(view == Screen::Settings ? strings::Text::HintHome :
                    view == Screen::ReadingSettings && textSettingsParent == Screen::Reading
                        ? strings::Text::HintRead : strings::Text::HintBack),
             uiText(view == Screen::Settings ? strings::Text::HintOpen : strings::Text::HintApply),
             uiText(strings::Text::HintUp), uiText(strings::Text::HintDown), true, true};
  } else if (view == Screen::Companion && !petJournalReady) {
    hints.back = uiText(strings::Text::HintHome);
    hints.confirm = uiText(strings::Text::HintRetry);
  } else if (view == Screen::Companion || view == Screen::Accessories || view == Screen::PetClock) {
    hints = {uiText(view == Screen::Companion ? strings::Text::HintHome :
                    view == Screen::PetClock ? strings::Text::HintBack : strings::Text::Companion),
             uiText(view == Screen::PetClock ? (dateField == 4 ? strings::Text::HintApply : strings::Text::HintNext) :
                    view == Screen::Accessories ? strings::Text::HintApply : strings::Text::HintOpen),
             uiText(strings::Text::HintUp), uiText(strings::Text::HintDown), true, true};
    if (view == Screen::Accessories) {
      if (!accessoryAvailable(accessorySelection) || (accessorySelection == NoAccessory && !equippedAccessories)) {
        hints.confirm = "";
      } else {
        hints.confirm = uiText(accessorySelection == NoAccessory ? strings::Text::PetAccessoryClear :
                               equippedAccessories & accessoryBit(accessorySelection)
                                   ? strings::Text::PetAccessoryRemove : strings::Text::PetAccessoryWear);
      }
    }
  } else if (view == Screen::Achievements) {
    hints.back = uiText(strings::Text::Companion);
    if (offerAchievementClock) hints.confirm = uiText(strings::Text::PetClock);
  } else if (view == Screen::Shelf) {
    const bool canAdd = saved.path[0] && lastBookPath == bookIdFor(saved.path);
    hints = {uiText(shelfConfirm ? strings::Text::HintBack : strings::Text::Companion),
             canAdd ? uiText(shelfConfirm ? strings::Text::ShelfAdd : strings::Text::HintChoose) : "",
             !shelfConfirm && shelfFirst ? uiText(strings::Text::HintPrevious) : "",
             !shelfConfirm && shelfFirst + finishedShelf::rows < shelfCount ? uiText(strings::Text::HintNext) : "",
             !shelfConfirm && shelfFirst > 0, !shelfConfirm && shelfFirst + finishedShelf::rows < shelfCount};
  } else if (view == Screen::Calendar) {
    const char* select = calendarCurrentMonth >= 0 ? uiText(strings::Text::HintChoose) : "";
    hints = {uiText(strings::Text::Companion), uiText(strings::Text::HintOpen), select, select,
             calendarHasPrevious, calendarPastMonth >= 0};
  } else if (view == Screen::PetGoal) {
    hints = {uiText(strings::Text::HintBack), uiText(strings::Text::HintApply),
             uiText(strings::Text::HintUp), uiText(strings::Text::HintDown), true, true};
  } else if (view == Screen::Error) {
    hints.back = uiText(strings::Text::HintHome);
    if (errorPath[0]) hints.confirm = uiText(strings::Text::HintRetry);
  }
  chrome.draw(display, hints);
}

void drawError(const char* message) {
  snprintf(errorText, sizeof(errorText), "%s", message);
  screen = Screen::Error;
  if (!display.getFrameBuffer()) return;
  display.clearScreen();
  auto target = canvas();
  label(target, 24, 48, 740, uiText(strings::Text::Title));
  label(target, 24, 150, 740, errorText);
  drawChrome(Screen::Error);
  display.displayBuffer(freeink::FreeInkDisplay::HALF_REFRESH);
}

void showError(const char* message, const char* path = nullptr) {
  errorIsLibrary = false;
  snprintf(errorPath, sizeof(errorPath), "%s", path ? path : "");
  drawError(message);
}

bool canResume() { return cardReady && saved.path[0] && card.exists(saved.path); }

void smallLabel(ui::DisplayTarget& target, int x, int y, int width, const char* value,
                ui::TextAlign align = ui::TextAlign::Left) {
  target.setFont(ui::kReaderSmallFont);
  label(target, x, y, width, value, align);
  target.setFont(ui::kReaderFont);
}

void screenTitle(ui::DisplayTarget& target, const char* title) {
  label(target, 28, 34, 472, title);
  target.line({28, 78}, {500, 78}, 1, ui::Paint::solid(ui::Color::Black));
}

// A solid spine and outline stay legible on a one-bit panel without dithering
// the paper underneath the text. Keep room outside for the physical side keys.
void focusRow(ui::DisplayTarget& target, int16_t y, int16_t height) {
  const auto ink = ui::Paint::solid(ui::Color::Black);
  target.stroke({28, y, 472, height}, ink, 2);
  target.fill({28, y, 6, height}, ink);
}

// Keep the end of the folder path visible when books share a long prefix.
void drawResumeFolder(ui::DisplayTarget& target, const char* slash) {
  char folder[sizeof(saved.path) + 3]{};
  char* start = folder + 3;
  memcpy(start, saved.path, slash - saved.path);
  target.setFont(ui::kReaderSmallFont);
  if (target.measureText(0, start, {}).width > 432) {
    const int available = 432 - target.measureText(0, "...", {}).width;
    while (*start && target.measureText(0, start, {}).width > available) {
      ++start;
      while ((*start & 0xc0) == 0x80) ++start;
    }
    start -= 3;
    memcpy(start, "...", 3);
  }
  label(target, 48, 204, 432, start);
  target.setFont(ui::kReaderFont);
}

void drawHome() {
  screen = Screen::Home;
  if (!display.getFrameBuffer()) return;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::Title));
  const bool resumable = canResume();
  if (!cardReady) {
    label(target, 40, 138, 448, uiText(mountError));
    smallLabel(target, 40, 184, 448, uiText(strings::Text::CardRetry));
  }
  else {
    if (!resumable && selection == ResumeItem) selection = LibraryItem;
    constexpr int rowY[] = {126, 284, 368, 452};
    const auto resumeTitle = saved.path[0] && !resumable ? strings::Text::BookUnavailable
                                                         : strings::Text::ContinueReading;
    const strings::Text names[] = {resumeTitle, strings::Text::Library, strings::Text::Companion,
                                   strings::Text::DeviceSettings};
    for (size_t i = 0; i < HomeItemCount; ++i) {
      if (i == ResumeItem) {
        target.stroke({28, 110, 472, 126}, ui::Paint::solid(ui::Color::Black), 1);
      }
      if (selection == i) focusRow(target, rowY[i] - 16, i == ResumeItem ? 126 : 64);
      label(target, 48, rowY[i], 432, uiText(names[i]));
    }
    const char* slash = strrchr(saved.path, '/');
    const char* name = slash ? slash + 1 : saved.path;
    smallLabel(target, 48, 176, 432, saved.path[0] ? name : uiText(strings::Text::NoResume));
    if (positionSave == PositionSave::Pending) {
      smallLabel(target, 48, 204, 432, uiText(strings::Text::PositionError));
    } else if (slash && slash != saved.path) {
      drawResumeFolder(target, slash);
    }
    if (!petJournalReady) smallLabel(target, 48, 546, 432, uiText(strings::Text::PetPaused));
  }
  drawChrome(Screen::Home, resumable);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawLibrary() {
  screen = Screen::Library;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::Library));
  smallLabel(target, 28, 96, 472, library.path());
  if (positionSave == PositionSave::Pending) {
    smallLabel(target, 28, 122, 472, uiText(strings::Text::PositionError));
  }
  if (!library.count()) {
    label(target, 40, 170, 448, uiText(strings::Text::EmptyFolder));
    smallLabel(target, 40, 218, 448, uiText(strings::Text::AddBooks));
  }
  for (size_t row = 0; row < library.rows(); ++row) {
    const auto* entry = library.row(row);
    const int16_t y = 158 + row * 60;
    if (library.selection() == library.first() + row) {
      focusRow(target, y - 4, 48);
    }
    const auto ink = ui::Paint::solid(ui::Color::Black);
    if (entry->directory) {
      target.stroke({44, static_cast<int16_t>(y + 12), 20, 15}, ink, 1);
      target.stroke({44, static_cast<int16_t>(y + 8), 9, 5}, ink, 1);
    } else {
      target.stroke({46, static_cast<int16_t>(y + 7), 15, 22}, ink, 1);
      target.line({49, static_cast<int16_t>(y + 14)}, {58, static_cast<int16_t>(y + 14)}, 1, ink);
      target.line({49, static_cast<int16_t>(y + 19)}, {58, static_cast<int16_t>(y + 19)}, 1, ink);
    }
    label(target, 76, y + 3, 412, entry->name);
  }
  if (library.count()) {
    // Repeat the selected name in a smaller, two-line area so long filenames
    // can be distinguished without changing the eight-row browsing window.
    if (const auto* entry = library.selectedEntry()) {
      target.setFont(ui::kReaderSmallFont);
      ui::TextStyle detail{};
      detail.maxLines = 2;
      target.text({40, 650, 448, 48}, entry->name, detail);
      target.setFont(ui::kReaderFont);
    }
    char range[48];
    snprintf(range, sizeof(range), "%lu-%lu / %lu", static_cast<unsigned long>(library.first() + 1),
             static_cast<unsigned long>(library.first() + library.rows()),
             static_cast<unsigned long>(library.count()));
    smallLabel(target, 24, 706, 480, range, ui::TextAlign::Center);
  }
  drawChrome(Screen::Library);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void showLibraryError(LibraryBrowser::Status status) {
  if (status == LibraryBrowser::Status::PathTooLong) showError(uiText(strings::Text::PathTooLong));
  else {
    showError(uiText(strings::Text::FolderError), library.path());
    errorIsLibrary = true;
  }
}

void openLibrary() {
  const auto status = library.refresh(card);
  if (status == LibraryBrowser::Status::Ok) drawLibrary();
  else showLibraryError(status);
}

template <size_t Capacity, typename Decode>
RecordStatus readRecord(const char* path, Decode decode) {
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

RecordStatus readState(const char* path, SavedState& state, bool* legacy = nullptr) {
  return readRecord<sizeof(SavedState)>(path, [&](const uint8_t* bytes, size_t size) {
    if (!decodeReadingState(bytes, size, &state)) return false;
    if (legacy) *legacy = size != sizeof(state);
    return true;
  });
}

RecordStatus checkState(const char* path) {
  SavedState state{};
  return readState(path, state);
}

RecordStatus readStateWithBackup(const char* path, SavedState& state, bool* needsRewrite = nullptr) {
  const auto primary = readState(path, state, needsRewrite);
  // A read failure says nothing about the primary's contents. Falling back
  // to an older page here could overwrite the newer one on the next save.
  if (primary == RecordStatus::Valid || primary == RecordStatus::IoError) return primary;
  if (needsRewrite) *needsRewrite = true;
  char backup[64];
  const int n = snprintf(backup, sizeof(backup), "%s.bak", path);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(backup)) return RecordStatus::IoError;
  const auto fallback = readState(backup, state);
  return fallback == RecordStatus::Missing ? primary : fallback;
}

// Before the first pet save, Continue is the only record linking pending
// progress to the card. An I/O failure must leave both pending saves intact.
enum class StateLoad { Matched, Unmatched, IoError };
StateLoad loadState() {
  SavedState onCard{};
  bool rewrite = false;
  const auto status = readStateWithBackup(STATE_PATH, onCard, &rewrite);
  if (status == RecordStatus::IoError) return StateLoad::IoError;
  const bool found = status == RecordStatus::Valid;
  const bool matches = saved.path[0] && saved.checksum == onCard.checksum;
  // A remount after a failed close can reload an older page. Keep the
  // pending page only if the last successful save is still on the card.
  if (positionSave == PositionSave::Pending && matches && card.exists(saved.path)) {
    if (found) return StateLoad::Matched;
    // Both checksums start at zero before the first successful save. Retry
    // only with the same book paths and no existing record to overwrite.
    if (status == RecordStatus::Missing &&
        (!pendingArchive.path[0] || card.exists(pendingArchive.path))) return StateLoad::Unmatched;
  }
  saved = onCard;
  pendingArchive = {};
  positionSave = found && rewrite ? PositionSave::RewriteOnResume : PositionSave::Clean;
  return found && matches ? StateLoad::Matched : StateLoad::Unmatched;
}

void positionPath(const char* bookPath, char (&path)[48]) {
  snprintf(path, sizeof(path), "%s/%08lx.dat", POSITIONS_DIR,
           static_cast<unsigned long>(bookIdFor(bookPath)));
}

bool flushPositionArchive() {
  if (!pendingArchive.path[0]) return true;
  char path[48];
  positionPath(pendingArchive.path, path);
  pendingArchive.checksum = readingStateChecksum(&pendingArchive, offsetof(SavedState, checksum));
  if ((!card.exists(POSITIONS_DIR) && !card.mkdir(POSITIONS_DIR, true)) ||
      !writeAtomic(card, path, &pendingArchive, sizeof(pendingArchive), checkState)) {
    Serial.printf("[reader] could not save the previous book's position\n");
    return false;
  }
  pendingArchive = {};
  return true;
}

bool decodeSettings(const uint8_t* bytes, size_t size, SavedSettings& candidate) {
  if (size == sizeof(candidate)) {
    memcpy(&candidate, bytes, size);
    if (candidate.version != SETTINGS_VERSION ||
        candidate.checksum != checksum(&candidate, offsetof(SavedSettings, checksum))) return false;
  } else {
    struct LegacySettings { uint32_t magic, version, language, textSize, checksum; } legacy{};
    if (size != sizeof(legacy)) return false;
    memcpy(&legacy, bytes, size);
    if (legacy.version != 2 || legacy.checksum != checksum(&legacy, offsetof(LegacySettings, checksum))) return false;
    candidate = {};
    candidate.magic = legacy.magic;
    candidate.language = legacy.language;
    candidate.textSize = legacy.textSize;
  }
  return candidate.magic == SETTINGS_MAGIC && candidate.language <= 1 &&
         candidate.textSize < TEXT_SIZE_COUNT &&
         candidate.typeface < static_cast<uint32_t>(TextReader::Typeface::Count);
}

RecordStatus readSettings(const char* path, SavedSettings& candidate) {
  return readRecord<sizeof(SavedSettings)>(path, [&](const uint8_t* bytes, size_t size) {
    return decodeSettings(bytes, size, candidate);
  });
}

RecordStatus checkSettings(const char* path) {
  SavedSettings candidate{};
  return readSettings(path, candidate);
}

bool loadSettings() {
  SavedSettings candidate{};
  auto status = readSettings(SETTINGS_PATH, candidate);
  if (status == RecordStatus::Missing || status == RecordStatus::Invalid) {
    status = readSettings("/.pagepet/settings.dat.bak", candidate);
  }
  // Keep reading with the current style, but don't let a partial edit
  // overwrite preferences we couldn't load from this card.
  if (status == RecordStatus::IoError) return false;
  if (status != RecordStatus::Valid) return card.exists("/.pagepet");
  language = static_cast<strings::Language>(candidate.language);
  textSize = static_cast<TextReader::TextSize>(candidate.textSize);
  typeface = static_cast<TextReader::Typeface>(candidate.typeface);
  readingStyleUnsaved = false;
  return true;
}

bool saveSettings(strings::Language newLanguage, TextReader::TextSize newTextSize, TextReader::Typeface newTypeface) {
  if (!cardReady || !settingsReady) return false;
  SavedSettings value{};
  value.magic = SETTINGS_MAGIC;
  value.version = SETTINGS_VERSION;
  value.language = static_cast<uint32_t>(newLanguage);
  value.textSize = static_cast<uint32_t>(newTextSize);
  value.typeface = static_cast<uint32_t>(newTypeface);
  value.checksum = checksum(&value, offsetof(SavedSettings, checksum));
  if (!writeAtomic(card, SETTINGS_PATH, &value, sizeof(value), checkSettings)) return false;
  language = newLanguage;
  textSize = newTextSize;
  typeface = newTypeface;
  readingStyleUnsaved = false;
  return true;
}

void rememberReadingPosition() {
  if (positionSave != PositionSave::RewriteOnResume &&
      saved.characterOffset == reader.characterOffset() && saved.spine == reader.spine() &&
      strcmp(saved.path, reader.path()) == 0) return;
  positionSave = PositionSave::Pending;
  saved.magic = STATE_MAGIC;
  saved.version = STATE_VERSION;
  saved.characterOffset = reader.characterOffset();
  saved.spine = reader.spine();
  snprintf(saved.path, sizeof(saved.path), "%s", reader.path());
}

void saveState(bool force = false) {
  // Only a rendered book page becomes pending. Sleep can retry a failed
  // write from any screen without saving a footnote or migrating an unread book.
  if (positionSave != PositionSave::Pending || !cardReady || !saved.path[0]) return;
  if (!force && millis() - lastStateWriteMs < 15000) return;
  // Continue may still be the only durable copy of the previous position.
  if (!flushPositionArchive()) return;
  // Keep saved.checksum tied to the on-card record until the rename succeeds.
  const uint32_t previousChecksum = saved.checksum;
  saved.checksum = readingStateChecksum(&saved, offsetof(SavedState, checksum));
  if (writeAtomic(card, STATE_PATH, &saved, sizeof(saved), checkState)) {
    positionSave = PositionSave::Clean;
    lastStateWriteMs = millis();
  } else {
    saved.checksum = previousChecksum;
  }
}

bool petSavePending() { return pet.dirty() || petJournalDirty; }

bool decodePet(const uint8_t* bytes, size_t size, bool apply) {
  if (size != PET_BASE_BYTES && size != PET_LEGACY_JOURNAL_BYTES &&
      size != PET_GOAL_JOURNAL_BYTES && size != PET_OUTFIT_BYTES &&
      size != PET_SHELF_BYTES && size != PET_BYTES) return false;
  uint32_t journal[14]{};
  DailyGoal storedGoal;
  uint32_t crc;
  if (size == PET_BASE_BYTES) {
    crc = checksum(bytes, size);
  } else {
    const size_t payload = size - sizeof(uint32_t);
    memcpy(&crc, bytes + payload, sizeof(crc));
    if (crc != checksum(bytes, payload)) return false;
    memcpy(journal, bytes + PET_BASE_BYTES, payload - PET_BASE_BYTES);
    if (size >= PET_GOAL_JOURNAL_BYTES) {
      storedGoal = {static_cast<uint16_t>(journal[3]), static_cast<uint16_t>(journal[3] >> 16), journal[4]};
      if (storedGoal.before < 1 || storedGoal.before > MAX_DAILY_GOAL ||
          storedGoal.after < 1 || storedGoal.after > MAX_DAILY_GOAL) return false;
    }
  }
  if (journal[8] > petProgress::bookmarkCost) return false;
  companion::CompanionState candidate{};
  if (!companion::decodeState(bytes, PET_BASE_BYTES, candidate)) return false;
  if (!apply) return true;
  // A retry can read an older copy of the progress still held in RAM.
  if (petSavePending() && size == petRecordSize && crc == petRecordChecksum) return true;
  petRecordSize = size;
  petRecordChecksum = crc;
  pet.setState(candidate);
  petHistory = static_cast<uint64_t>(journal[1]) << 32 | journal[0];
  if (size == PET_BASE_BYTES && pet.state().last_qualified_day >= 0 && pet.state().streak_days) {
    const unsigned days = pet.state().streak_days > 64 ? 64 : pet.state().streak_days;
    petHistory = UINT64_MAX >> (64 - days);
  }
  // Old journals store one item ID here. The high bit marks a multi-item outfit.
  equippedAccessories = journal[2] & ACCESSORY_MASK_FLAG ? journal[2] & ACCESSORY_BITS
                       : journal[2] < accessoryCount ? accessoryBit(journal[2]) : 0;
  dailyGoal = storedGoal;
  const unsigned recordedBest = size >= PET_OUTFIT_BYTES ? journal[5] : petCalendar::longestStreak(petHistory);
  bestPetStreak = recordedBest > pet.state().streak_days ? recordedBest : pet.state().streak_days;
  bookmark.history = static_cast<uint64_t>(journal[7]) << 32 | journal[6];
  bookmark.charge = journal[8];
  // Avoid replaying the entire wardrobe as new when upgrading an old card.
  legacyRewards = size == PET_BYTES ? journal[13] : previousRewards();
  seenAccessories = (size >= PET_SHELF_BYTES ? journal[9] : legacyRewards) & ACCESSORY_BITS;
  lastBookPath = journal[10];
  lastBookFingerprint = journal[11];
  shelfCount = journal[12];
  petJournalDirty = false;
  return true;
}

RecordStatus readPet(const char* path, bool apply) {
  return readRecord<PET_BYTES>(path, [apply](const uint8_t* bytes, size_t size) {
    return decodePet(bytes, size, apply);
  });
}

RecordStatus checkPet(const char* path) { return readPet(path, false); }

bool loadPet(bool sameReadingRecord) {
  // Keep pending rewards in RAM until the card's journal can be identified.
  // An I/O error on the primary must not roll progress back to a stale backup.
  const auto primary = readPet(PET_PATH, true);
  if (primary == RecordStatus::Valid) return true;
  if (primary == RecordStatus::IoError) return false;
  const auto backup = readPet(PET_BACKUP_PATH, true);
  if (backup == RecordStatus::Valid) return true;
  if (backup == RecordStatus::IoError || !card.exists("/.pagepet")) return false;
  if (primary == RecordStatus::Missing && backup == RecordStatus::Missing &&
      petSavePending() && !petRecordSize && sameReadingRecord) return true;
  // A different/empty card must not inherit the previous card's progress.
  petRecordSize = petRecordChecksum = 0;
  pet.setState({});
  petHistory = bestPetStreak = equippedAccessories = seenAccessories = legacyRewards = 0;
  lastBookPath = lastBookFingerprint = shelfCount = 0;
  dailyGoal = {};
  bookmark = {};
  petJournalDirty = false;
  return true;
}

bool savePet() {
  if (!petJournalReady) return false;
  if (!petSavePending()) return true;
  if (!cardReady) return false;
  uint8_t bytes[PET_BYTES];
  if (!pet.encode(bytes, PET_BASE_BYTES)) return false;
  const size_t firstAccessory = firstWornAccessory();
  const uint32_t outfit = equippedAccessories == accessoryBit(firstAccessory)
                              ? firstAccessory : ACCESSORY_MASK_FLAG | equippedAccessories;
  const uint32_t journal[] = {static_cast<uint32_t>(petHistory), static_cast<uint32_t>(petHistory >> 32),
                              outfit, (static_cast<uint32_t>(dailyGoal.after) << 16) | dailyGoal.before,
                              dailyGoal.startsOn, bestPetStreak, static_cast<uint32_t>(bookmark.history),
                              static_cast<uint32_t>(bookmark.history >> 32), bookmark.charge,
                              seenAccessories, lastBookPath, lastBookFingerprint, shelfCount, legacyRewards};
  static_assert(PET_BASE_BYTES + sizeof(journal) + sizeof(uint32_t) == PET_BYTES);
  memcpy(bytes + PET_BASE_BYTES, journal, sizeof(journal));
  const uint32_t crc = checksum(bytes, PET_BYTES - sizeof(uint32_t));
  memcpy(bytes + PET_BYTES - sizeof(crc), &crc, sizeof(crc));
  if (!writeAtomic(card, PET_PATH, bytes, sizeof(bytes), checkPet)) return false;
  petRecordSize = sizeof(bytes);
  petRecordChecksum = crc;
  pet.markFlushed();
  petJournalDirty = false;
  return true;
}

// Retry a failed load outside the page-turn path. A later attempt cannot
// assume that Continue still matches the record checked during mount.
void syncPet() {
  if (!cardReady) return;
  if (!petJournalReady) petJournalReady = loadPet(false);
  savePet();
}

int32_t petDay(petCalendar::Date& date) {
  return petRtc.now(date) ? petCalendar::civilDay(date) : -1;
}

void petRenderedPage() {
  if (!petJournalReady) return;
  companion::PageTurnEvent event{};
  event.book_id = bookIdFor(reader.path());
  event.page_index = reader.progressPage();
  event.monotonic_ms = millis();
  petCalendar::Date date;
  event.local_day = petDay(date);
  event.clock_trusted = event.local_day >= 0;
  if (event.clock_trusted) {
    // The RTC stores local time with no timezone data.
    event.unix_seconds = static_cast<uint32_t>(event.local_day) * 86400u +
                         date.hour * 3600u + date.minute * 60u + date.second;
    event.local_hour = date.hour;
    event.weekday = petCalendar::weekday(event.local_day);
  }
  const int32_t previousDay = pet.state().last_qualified_day;
  pet.onPageTurn(event, dailyGoal.forDay(event.local_day), bookmark.ready());
  if (pet.state().last_qualified_day > previousDay) {
    bookmark.recordGoal(previousDay, pet.state().last_qualified_day, pet.state().streak_days);
    petJournalDirty = true;
    petHistory = petCalendar::recordDay(petHistory, previousDay, pet.state().last_qualified_day);
    if (pet.state().streak_days > bestPetStreak) bestPetStreak = pet.state().streak_days;
    savePet();
  } else if (pet.flushDue(event.monotonic_ms)) savePet();
}

bool mountCard() {
  mountError = strings::Text::NoCard;
  cardReady = card.begin();
  if (!cardReady) return false;
  if (!card.mkdir("/.pagepet", true) && !card.exists("/.pagepet")) {
    cardReady = false;
    return false;
  }
  settingsReady = loadSettings();
  const auto state = loadState();
  if (state == StateLoad::IoError) {
    mountError = strings::Text::PositionReadError;
    cardReady = false;
    card.shutdown();
    return false;
  }
  petJournalReady = loadPet(state == StateLoad::Matched);
  savePet();  // Retry a pending journal without blocking reading.
  selection = canResume() ? ResumeItem : LibraryItem;
  return true;
}

void openBook(const char* path, uint32_t started, const char* action) {
  if (!settingsReady) settingsReady = loadSettings();
  char absolute[128];
  if (snprintf(absolute, sizeof(absolute), "%s%s", path[0] == '/' ? "" : "/", path) >= static_cast<int>(sizeof(absolute))) {
    showError(uiText(strings::Text::OpenError));
    return;
  }
  const SavedState previous = saved;
  const bool switching = strcmp(previous.path, absolute) != 0;
  uint32_t offset = previous.characterOffset;
  uint32_t spine = previous.spine;
  if (switching && strcmp(pendingArchive.path, absolute) == 0) {
    offset = pendingArchive.characterOffset;
    spine = pendingArchive.spine;
  } else if (switching) {
    // Make room before opening a third book. A failed open or render must
    // leave both positions available for Retry or a return to reading.
    if (!flushPositionArchive()) {
      showError(uiText(strings::Text::PositionError), absolute);
      return;
    }
    char path[48];
    positionPath(absolute, path);
    SavedState position{};
    const auto status = readStateWithBackup(path, position);
    if (status == RecordStatus::IoError) {
      showError(uiText(strings::Text::PositionReadError), absolute);
      return;
    }
    const bool found = status == RecordStatus::Valid && strcmp(position.path, absolute) == 0;
    offset = found ? position.characterOffset : 0;
    spine = found ? position.spine : 0;
  }
  if (!reader.open(card, display, absolute, offset, display.getDisplayHeight(), display.getDisplayWidth(),
                   textSize, spine, typeface)) {
    const auto status = reader.status();
    const auto key = status == freeink::book::BookStatus::Encrypted ? strings::Text::EncryptedBook
                   : status == freeink::book::BookStatus::OutOfMemory ? strings::Text::BookTooComplex
                   : strings::Text::OpenError;
    showError(uiText(key), absolute);
    return;
  }
  screen = Screen::Reading;
  if (!reader.render(display, action, started)) {
    char failedPath[sizeof(saved.path)]{};
    snprintf(failedPath, sizeof(failedPath), "%s", reader.path());
    reader.close();
    showError(uiText(strings::Text::PageError), failedPath);
    return;
  }
  // The new page is visible now, so the previous book can take the spare slot.
  if (switching) pendingArchive = previous;
  if (!petJournalReady) syncPet();
  if (petJournalReady) {
    pet.beginSession(millis());
    petRenderedPage();
    const uint32_t pathId = bookIdFor(absolute);
    if (lastBookPath != pathId || lastBookFingerprint != reader.fingerprint()) {
      lastBookPath = pathId;
      lastBookFingerprint = reader.fingerprint();
      petJournalDirty = true;  // Persist on close/sleep with the existing journal.
    }
  }
  saveState(true);
}

const char* textSizeLabel(TextReader::TextSize value) {
  return uiText(value == TextReader::TextSize::Small ? strings::Text::TextSizeSmall
                                                     : strings::Text::TextSizeStandard);
}

const char* typefaceLabel(TextReader::Typeface value) {
  constexpr strings::Text names[] = {strings::Text::TypefaceSans, strings::Text::TypefaceSerif,
                                     strings::Text::TypefaceCondensed};
  return uiText(names[static_cast<size_t>(value)]);
}

void drawSettings() {
  screen = Screen::Settings;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::DeviceSettings));
  const strings::Text items[] = {strings::Text::InterfaceLanguage, strings::Text::Settings,
                                 strings::Text::PetClock};
  char clock[32];
  petCalendar::Date date;
  if (petDay(date) >= 0) {
    snprintf(clock, sizeof(clock), "%02u.%02u.%04u  %02u:%02u",
             date.day, date.month, date.year, date.hour, date.minute);
  } else {
    snprintf(clock, sizeof(clock), "%s", uiText(strings::Text::ClockUnset));
  }
  char readingStyle[96];
  snprintf(readingStyle, sizeof(readingStyle), "%s / %s", typefaceLabel(typeface), textSizeLabel(textSize));
  const char* values[] = {uiText(strings::Text::LanguageName), readingStyle, clock};
  for (size_t i = 0; i < SettingsItemCount; ++i) {
    const int16_t y = 112 + i * 94;
    if (settingsSelection == i) focusRow(target, y, 82);
    label(target, 48, y + 8, 432, uiText(items[i]));
    smallLabel(target, 48, y + 44, 432, values[i]);
  }
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawLanguage(bool failed = false) {
  screen = Screen::Language;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::InterfaceLanguage));
  const strings::Language choices[] = {strings::Language::English, strings::Language::Russian};
  for (size_t i = 0; i < 2; ++i) {
    const int16_t y = 112 + i * 76;
    if (pendingLanguage == choices[i]) focusRow(target, y, 64);
    label(target, 48, y + 16, 300, strings::tr(strings::Text::LanguageName, choices[i]));
    if (language == choices[i]) {
      smallLabel(target, 348, y + 19, 132, uiText(strings::Text::CurrentSize), ui::TextAlign::Right);
    }
  }
  if (failed) smallLabel(target, 40, 286, 448, uiText(strings::Text::SettingsError));
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

size_t readingSettingsRow() {
  return reader.noteCount() + (reader.contentsCount() ? 1 : 0);
}

const char* contentsTitle() {
  return uiText(reader.hasNamedContents() ? strings::Text::Contents : strings::Text::Sections);
}

void drawReadingMenu(bool missing = false) {
  screen = Screen::ReadingMenu;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(reader.noteCount() ? strings::Text::Notes : strings::Text::ReadingMenu));
  constexpr size_t visible = 8;
  const size_t first = (readingMenuSelection / visible) * visible;
  for (size_t i = first; i < first + visible && i <= readingSettingsRow(); ++i) {
    const int16_t y = 108 + (i - first) * 64;
    if (i == readingMenuSelection) focusRow(target, y, 56);
    char marker[64];
    const char* title = uiText(strings::Text::Settings);
    if (i < reader.noteCount()) {
      reader.noteLabel(i, marker, sizeof(marker));
      title = marker;
    } else if (i < readingSettingsRow()) {
      title = contentsTitle();
    }
    label(target, 48, y + 12, 420, title);
  }
  if (missing) label(target, 48, 650, 420, uiText(strings::Text::NoteMissing));
  drawChrome(Screen::ReadingMenu);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawContents(bool missing = false) {
  screen = Screen::Contents;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, contentsTitle());
  constexpr size_t visible = 8;
  const size_t first = (contentsSelection / visible) * visible;
  const size_t end = std::min(first + visible, reader.contentsCount());
  for (size_t i = first; i < end; ++i) {
    const int16_t y = 108 + (i - first) * 64;
    if (i == contentsSelection) focusRow(target, y, 56);
    char title[256];
    uint8_t depth = 0;
    if (!reader.hasNamedContents()) {
      snprintf(title, sizeof(title), uiText(strings::Text::SectionNumber), static_cast<unsigned>(i + 1));
    } else if (!reader.contentsEntry(i, title, sizeof(title), depth)) {
      showError(uiText(strings::Text::PageError), reader.path());
      return;
    }
    const int16_t indent = std::min<int16_t>(depth, 4) * 14;
    if (static_cast<int>(i) == contentsCurrent) {
      const int16_t markerX = 40 + indent;
      target.fill({markerX, static_cast<int16_t>(y + 12), 5, 5}, ui::Paint::solid(ui::Color::Black));
    }
    ui::TextStyle titleStyle{};
    titleStyle.maxLines = 2;
    target.text({static_cast<int16_t>(48 + indent), static_cast<int16_t>(y + 3),
                 static_cast<int16_t>(432 - indent), 52}, title, titleStyle);
  }
  if (missing) label(target, 48, 650, 420, uiText(strings::Text::SectionMissing));
  char range[32];
  snprintf(range, sizeof(range), "%u-%u / %u", static_cast<unsigned>(first + 1),
           static_cast<unsigned>(end), static_cast<unsigned>(reader.contentsCount()));
  smallLabel(target, 24, 706, 480, range, ui::TextAlign::Center);
  drawChrome(Screen::Contents);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

bool renderReadingPage(const char* action = nullptr, uint32_t started = 0) {
  if (reader.render(display, action, started)) return true;
  showError(uiText(strings::Text::PageError), reader.path());
  return false;
}

TextReader::TextSize previewTextSize() {
  return textSelection < TEXT_SIZE_COUNT ? static_cast<TextReader::TextSize>(textSelection) : textSize;
}

TextReader::Typeface previewTypeface() {
  return textSelection < TEXT_SIZE_COUNT ? typeface
                                        : static_cast<TextReader::Typeface>(textSelection - TEXT_SIZE_COUNT);
}

void drawReadingSettings(bool failed = false) {
  screen = Screen::ReadingSettings;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::Settings));
  smallLabel(target, 40, 98, 448, uiText(strings::Text::TextSize));
  smallLabel(target, 40, 246, 448, uiText(strings::Text::Typeface));
  for (size_t i = 0; i < TEXT_CHOICES; ++i) {
    const bool sizeRow = i < TEXT_SIZE_COUNT;
    const auto rowSize = static_cast<TextReader::TextSize>(i);
    const auto rowTypeface = sizeRow ? typeface : static_cast<TextReader::Typeface>(i - TEXT_SIZE_COUNT);
    const int16_t y = sizeRow ? 130 + i * 50 : 278 + (i - TEXT_SIZE_COUNT) * 50;
    if (textSelection == i) focusRow(target, y, 44);
    label(target, 48, y + 6, 300, sizeRow ? textSizeLabel(rowSize) : typefaceLabel(rowTypeface));
    if (!readingStyleUnsaved && (sizeRow ? textSize == rowSize : typeface == rowTypeface)) {
      smallLabel(target, 348, y + 7, 132, uiText(strings::Text::CurrentSize), ui::TextAlign::Right);
    }
  }
  target.line({40, 447}, {488, 447}, 1, ui::Paint::solid(ui::Color::Black));
  smallLabel(target, 40, 458, 448, uiText(strings::Text::Preview));
  target.setFont(TextReader::fontFor(previewTextSize(), previewTypeface()));
  ui::TextStyle preview{};
  preview.maxLines = 6;
  target.text({40, 498, 448, 160}, uiText(strings::Text::PreviewPassage), preview);
  target.setFont(ui::kReaderFont);
  smallLabel(target, 40, 664, 448,
             uiText(failed ? strings::Text::SettingsError : strings::Text::PositionKept));
  drawChrome(Screen::ReadingSettings);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

bool reflowBook(TextReader::TextSize newSize, TextReader::Typeface newTypeface) {
  const uint32_t started = millis();
  saveState(true);
  const uint32_t offset = reader.characterOffset();
  const uint32_t spine = reader.spine();
  char path[sizeof(saved.path)]{};
  snprintf(path, sizeof(path), "%s", reader.path());
  reader.close();
  if (!reader.open(card, display, path, offset, display.getDisplayHeight(), display.getDisplayWidth(),
                   newSize, spine, newTypeface)) {
    showError(uiText(strings::Text::OpenError), path);
    return false;
  }
  screen = Screen::Reading;
  if (!renderReadingPage("reflow", started)) {
    reader.close();
    return false;
  }
  petRenderedPage();
  saveState(true);
  return true;
}

void returnFromSettings() {
  if (textSettingsParent == Screen::Home) drawHome();
  else if (textSettingsParent == Screen::Settings) drawSettings();
  else if (reader.textSize() != textSize || reader.typeface() != typeface) {
    // Retry may have restored a different font. Reflow only when leaving
    // the menu, so we never display or save an intermediate page.
    reflowBook(textSize, typeface);
  } else {
    screen = Screen::Reading;
    renderReadingPage();
  }
}

void openSettings(Screen parent) {
  textSettingsParent = parent;
  if (!settingsReady) {
    settingsReady = loadSettings();
    if (!settingsReady) {
      screen = parent == Screen::Home ? Screen::Settings : Screen::ReadingSettings;
      display.clearScreen();
      auto target = canvas();
      screenTitle(target, uiText(parent == Screen::Home ? strings::Text::DeviceSettings : strings::Text::Settings));
      label(target, 40, 138, 448, uiText(strings::Text::SettingsReadError));
      drawChrome(screen);
      display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
      return;
    }
  }
  if (parent == Screen::Home) {
    settingsSelection = LanguageItem;
    drawSettings();
  } else {
    textSelection = static_cast<size_t>(textSize);
    drawReadingSettings(readingStyleUnsaved);
  }
}

void applyReadingStyle() {
  const auto newSize = previewTextSize();
  const auto newTypeface = previewTypeface();
  const bool unchanged = newSize == textSize && newTypeface == typeface;
  if (textSettingsParent == Screen::Settings || unchanged ||
      (reader.textSize() == newSize && reader.typeface() == newTypeface)) {
    if ((unchanged && !readingStyleUnsaved) || saveSettings(language, newSize, newTypeface)) {
      returnFromSettings();
    } else drawReadingSettings(true);
    return;
  }
  if (!reflowBook(newSize, newTypeface)) return;
  if (!saveSettings(language, newSize, newTypeface)) {
    textSize = newSize;
    typeface = newTypeface;
    readingStyleUnsaved = true;
    drawReadingSettings(true);
  }
}

void closeBook() {
  saveState(true);
  syncPet();
  char path[sizeof(saved.path)];
  snprintf(path, sizeof(path), "%s", reader.path());
  reader.close();
  const auto status = library.focusBook(card, path);
  if (status == LibraryBrowser::Status::Ok) drawLibrary();
  else showLibraryError(status);
}

void resumeBook() {
  const uint32_t started = millis();
  if (!saved.path[0]) return;
  if (canResume()) openBook(saved.path, started, "resume");
  else showError(uiText(strings::Text::BookUnavailable), saved.path);
}

void retryError() {
  const uint32_t started = millis();
  // A failed first save may leave no Continue record to reload.
  const SavedState position = saved;
  reader.close();
  card.shutdown();
  if (!mountCard()) {
    drawError(uiText(mountError));
    return;
  }
  if (errorIsLibrary) {
    openLibrary();
  } else {
    if (!saved.path[0] && strcmp(position.path, errorPath) == 0) {
      saved = position;
      positionSave = PositionSave::RewriteOnResume;
    }
    openBook(errorPath, started, "retry");
  }
}

template <typename Sprite>
void drawDragonAccessory(ui::DisplayTarget& target, int16_t x, int16_t y, const Sprite& sprite) {
  const ui::Rect bounds{static_cast<int16_t>(x + sprite.x), static_cast<int16_t>(y + sprite.y),
                        Sprite::width, Sprite::height};
  target.bitmap(bounds, {sprite.paper.data(), Sprite::width, Sprite::height, ui::BitmapFormat::BW1, true},
                ui::BitmapMode::Center, ui::Paint::solid(ui::Color::White));
  target.bitmap(bounds, {sprite.ink.data(), Sprite::width, Sprite::height, ui::BitmapFormat::BW1, true},
                ui::BitmapMode::Center);
}

void drawDragon(ui::DisplayTarget& target, int16_t y, uint32_t outfit,
                petProgress::Reaction reaction = petProgress::Reaction::Idle) {
  const int16_t x = (target.logicalWidth() - dragon_art::kWidth) / 2;
  // The bitmap and every piece of clothing share the dragon's coordinates.
  target.bitmap({x, y, dragon_art::kWidth, dragon_art::kHeight},
                {dragon_art::kBitmap, dragon_art::kWidth, dragon_art::kHeight,
                 ui::BitmapFormat::Mask1, true}, ui::BitmapMode::Center);
  using namespace dragon_art;
  if (reaction == petProgress::Reaction::Welcome) readingNook::welcome(target, x, y);
  if (reaction == petProgress::Reaction::Happy) readingNook::celebrate(target, x, y);
  if (reaction == petProgress::Reaction::Reading) {
    if (!(outfit & accessoryBit(PocketBook))) drawDragonAccessory(target, x - 99, y + 49, pocketBook);
    readingNook::stamp(target, x + 46, y + 121, readingNook::spark, 2);
  }
  if (outfit & accessoryBit(StargazerHat)) drawDragonAccessory(target, x, y, stargazerHat);
  if (outfit & accessoryBit(ReadingCap)) drawDragonAccessory(target, x, y, readingCap);
  if (outfit & accessoryBit(TopHat)) drawDragonAccessory(target, x, y, topHat);
  if (outfit & accessoryBit(ReaderCrown)) drawDragonAccessory(target, x, y, crown);
  if (outfit & accessoryBit(RoundGlasses)) drawDragonAccessory(target, x, y, roundGlasses);
  if (outfit & accessoryBit(SquareGlasses)) drawDragonAccessory(target, x, y, squareGlasses);
  if (outfit & accessoryBit(StarMedal)) drawDragonAccessory(target, x, y, starMedal);
  if (outfit & accessoryBit(RibbonMedal)) drawDragonAccessory(target, x, y, ribbonMedal);
  if (outfit & accessoryBit(ReadingScarf)) drawDragonAccessory(target, x, y, scarf);
  if (outfit & accessoryBit(Daisy)) drawDragonAccessory(target, x, y, daisy);
  if (outfit & accessoryBit(MoonPendant)) drawDragonAccessory(target, x, y, moonPendant);
  if (outfit & accessoryBit(Lantern)) drawDragonAccessory(target, x, y, lantern);
  if (outfit & accessoryBit(PocketBook)) drawDragonAccessory(target, x, y, pocketBook);
  if (outfit & accessoryBit(BookSatchel)) drawDragonAccessory(target, x, y, bookSatchel);
}

void drawShelf(finishedShelf::Result result = finishedShelf::Result::Ready) {
  using namespace finishedShelf;
  using strings::Text;
  screen = Screen::Shelf;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(Text::Shelf));
  const bool canAdd = saved.path[0] && lastBookPath == bookIdFor(saved.path);
  const char* name = strrchr(saved.path, '/');
  if (shelfConfirm) {
    label(target, 40, 166, 448, uiText(Text::ShelfPrompt));
    ui::TextStyle wrap{};
    wrap.maxLines = 5;
    target.text({40, 230, 448, 190}, name ? name + 1 : saved.path, wrap);
    focusRow(target, 456, 60);
    label(target, 48, 470, 430, uiText(Text::ShelfAdd));
  } else {
    FsFile file = card.open(finishedShelf::path, O_RDONLY);
    uint32_t count = 0;
    if (file) {
      if (!readCount(file, count)) result = Result::Error;
    } else if (!card.exists("/.pagepet") || card.exists(finishedShelf::path)) {
      result = Result::Error;
    }
    if (result != Result::Error) {
      if (shelfFirst >= count) shelfFirst = 0;
      Entry entry{};
      for (unsigned i = 0; i < rows && shelfFirst + i < count; ++i) {
        const auto number = count - shelfFirst - i;
        if (!file.seekSet((number - 1) * sizeof(Entry)) || !readNext(file, entry)) {
          result = Result::Error;
          break;
        }
        char index[16];
        snprintf(index, sizeof(index), "%lu", static_cast<unsigned long>(number));
        smallLabel(target, 32, 292 + 56 * i, 64, index, ui::TextAlign::Right);
        ui::TextStyle title{};
        title.maxLines = 2;
        target.setFont(ui::kReaderSmallFont);
        target.text({112, static_cast<int16_t>(280 + 56 * i), 382, 48}, entry.name, title);
        target.setFont(ui::kReaderFont);
      }
      if (result != Result::Error && shelfCount != count) {
        shelfCount = count;
        petJournalDirty = true;
        savePet();
      }
      if (!count) smallLabel(target, 40, 300, 448, uiText(Text::ShelfEmpty));
    }
    if (canAdd) {
      focusRow(target, 102, 92);
      label(target, 48, 114, 430, uiText(Text::ShelfReady));
      smallLabel(target, 48, 152, 430, name ? name + 1 : saved.path);
    } else smallLabel(target, 40, 140, 448, uiText(Text::ShelfNeedBook));
    if (result != Result::Ready)
      smallLabel(target, 40, 216, 448, uiText(result == Result::Added ? Text::ShelfAdded :
                 result == Result::Exists ? Text::ShelfExists : Text::ShelfError));
    if (shelfCount) {
      char range[48];
      snprintf(range, sizeof(range), "%lu-%lu / %lu", static_cast<unsigned long>(shelfFirst + 1),
               static_cast<unsigned long>(std::min(shelfFirst + rows, shelfCount)),
               static_cast<unsigned long>(shelfCount));
      smallLabel(target, 40, 652, 448, range, ui::TextAlign::Center);
    }
    const unsigned tier = nookTier();
    const auto next = tier == 0 && !shelfCount ? Text::NookShelf : tier < 2 ? Text::NookLamp :
                      tier < 3 ? Text::NookChair : Text::NookDone;
    smallLabel(target, 40, 704, 448, uiText(next), ui::TextAlign::Center);
  }
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

struct Achievement {
  companion::Achievement flag;
  strings::Text title;
  strings::Text rule;
};

constexpr Achievement achievements[] = {
    {companion::NightReader, strings::Text::PetNightReader, strings::Text::PetNightRule},
    {companion::WeekendReader, strings::Text::PetWeekendReader, strings::Text::PetWeekendRule},
    {companion::Marathon, strings::Text::PetMarathon, strings::Text::PetMarathonRule},
};

void drawAchievementCount(ui::DisplayTarget& target, int x, int y, int width) {
  unsigned earned = 0;
  for (const auto& item : achievements)
    if (pet.state().achievement_bits & item.flag) ++earned;
  char count[48];
  snprintf(count, sizeof(count), uiText(strings::Text::PetUnlockedCount), earned,
           static_cast<unsigned>(sizeof(achievements) / sizeof(achievements[0])));
  smallLabel(target, x, y, width, count, ui::TextAlign::Right);
}

void drawAchievements() {
  screen = Screen::Achievements;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::PetAchievements));
  drawAchievementCount(target, 282, 39, 218);
  petCalendar::Date date;
  const bool hasClock = petDay(date) >= 0;
  offerAchievementClock = false;
  const auto ink = ui::Paint::solid(ui::Color::Black);
  int16_t y = 115;
  for (const auto& item : achievements) {
    const bool earned = pet.state().achievement_bits & item.flag;
    if (item.flag == companion::NightReader) {
      readingNook::stamp(target, 50, y + 14, readingNook::crescent, 5);
      readingNook::stamp(target, 99, y + 23, readingNook::spark, 3);
    } else if (item.flag == companion::WeekendReader) {
      readingNook::stamp(target, 51, y + 18, readingNook::mug);
    } else {
      readingNook::stamp(target, 49, y + 18, readingNook::trophy);
    }
    label(target, 152, y, 348, uiText(item.title));
    ui::TextStyle rule{};
    rule.maxLines = 2;
    target.setFont(ui::kReaderSmallFont);
    target.text({152, static_cast<int16_t>(y + 38), 348, 48}, uiText(item.rule), rule);
    target.setFont(ui::kReaderFont);
    const int16_t mark = y + 100;
    target.stroke({152, mark, 19, 19}, ink, 2);
    const char* status = uiText(strings::Text::PetLocked);
    char progress[40];
    if (earned) {
      target.line({156, static_cast<int16_t>(mark + 9)}, {161, static_cast<int16_t>(mark + 14)}, 3, ink);
      target.line({161, static_cast<int16_t>(mark + 14)}, {172, static_cast<int16_t>(mark - 1)}, 3, ink);
      status = uiText(strings::Text::PetEarned);
    } else if (item.flag == companion::Marathon) {
      snprintf(progress, sizeof(progress), uiText(strings::Text::PetLastSession),
               static_cast<unsigned>(pet.state().session_pages));
      status = progress;
    } else if (!hasClock) {
      offerAchievementClock = true;
      status = uiText(strings::Text::PetNeedsClock);
    }
    smallLabel(target, 182, mark - 5, 316, status);
    y += 190;
  }
  smallLabel(target, 28, 687, 472, uiText(strings::Text::PetPageTime), ui::TextAlign::Center);
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawLevelProgress(ui::DisplayTarget& target, uint32_t xp) {
  const auto level = companion::levelProgressForXp(xp);
  char text[64];
  snprintf(text, sizeof(text), uiText(strings::Text::PetXp), static_cast<unsigned long>(xp));
  smallLabel(target, 190, 29, 314, text, ui::TextAlign::Right);
  snprintf(text, sizeof(text), uiText(strings::Text::PetLevel), static_cast<unsigned>(level.level));
  smallLabel(target, 40, 376, 156, text);
  if (level.required) {
    snprintf(text, sizeof(text), uiText(strings::Text::PetNextLevel),
             static_cast<unsigned>(level.remaining()), level.level + 1u);
  } else {
    snprintf(text, sizeof(text), "%s", uiText(strings::Text::PetMaxLevel));
  }
  smallLabel(target, 196, 376, 292, text, ui::TextAlign::Right);
  const auto ink = ui::Paint::solid(ui::Color::Black);
  constexpr int16_t width = 448;
  target.stroke({40, 409, width, 10}, ink, 1);
  const int16_t filled = level.required ? (width - 4) * level.earned / level.required : width - 4;
  if (filled) target.fill({42, 411, filled, 6}, ink);
}

void drawCompanion() {
  screen = Screen::Companion;
  display.clearScreen();
  auto target = canvas();
  label(target, 24, 24, 740, uiText(strings::Text::Companion));
  if (!petJournalReady) {
    label(target, 40, 138, 448, uiText(strings::Text::PetReadError));
    smallLabel(target, 40, 184, 448, uiText(strings::Text::PetPaused));
    drawChrome(screen);
    display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
    return;
  }

  const int contentWidth = target.logicalWidth() - 48;
  char progress[64];
  petCalendar::Date date;
  const int32_t today = petDay(date);
  readingNook::draw(target, nookTier(), shelfCount);
  const auto reaction = petProgress::reaction(pet.state(), today);
  drawDragon(target, 70, equippedAccessories, reaction);
  if (today >= 0 && (date.hour >= 22 || date.hour < 5) &&
      (reaction == petProgress::Reaction::Reading || reaction == petProgress::Reaction::Happy))
    readingNook::night(target, (target.logicalWidth() - dragon_art::kWidth) / 2, 70);
  if (today >= 0) {
    const unsigned pages = pet.state().last_read_day == today ? pet.state().day_pages : 0;
    const unsigned goal = dailyGoal.forDay(today);
    if (pages >= goal) snprintf(progress, sizeof(progress), uiText(strings::Text::PetGoalReached), pages);
    else snprintf(progress, sizeof(progress), strings::countFormat(strings::Text::PetDayProgress, language, goal),
                  pages, goal);
    label(target, 24, 340, contentWidth, progress, ui::TextAlign::Center);
  } else {
    label(target, 24, 340, contentWidth, uiText(strings::Text::PetSetClock), ui::TextAlign::Center);
  }
  drawLevelProgress(target, pet.state().total_xp);
  snprintf(progress, sizeof(progress), uiText(strings::Text::PagesRead),
           static_cast<unsigned long>(pet.state().valid_pages));
  smallLabel(target, 40, 423, 224, progress);
  snprintf(progress, sizeof(progress), uiText(strings::Text::SessionPages),
           static_cast<unsigned>(pet.state().session_pages));
  smallLabel(target, 276, 423, 212, progress, ui::TextAlign::Right);
  if (petSelection == CalendarItem) focusRow(target, 465, 54);
  label(target, 48, 476, 428, uiText(strings::Text::PetCalendar));
  if (petSelection == AccessoriesItem) focusRow(target, 527, 88);
  label(target, 48, 538, 240, uiText(strings::Text::PetAccessories));
  const auto wardrobe = wardrobeProgress();
  snprintf(progress, sizeof(progress), uiText(strings::Text::PetUnlockedCount),
           wardrobe.unlocked, static_cast<unsigned>(accessoryCount - 1));
  smallLabel(target, 288, 543, 190, progress, ui::TextAlign::Right);
  if (wardrobe.fresh) {
    snprintf(progress, sizeof(progress), uiText(strings::Text::PetNewReward),
             uiText(accessories[wardrobe.fresh].name));
    smallLabel(target, 48, 578, 430, progress);
  } else if (wardrobe.next != NoAccessory) {
    const auto& item = accessories[wardrobe.next];
    snprintf(progress, sizeof(progress), uiText(strings::Text::PetNextReward), uiText(item.name));
    smallLabel(target, 48, 578, 262, progress);
    snprintf(progress, sizeof(progress), uiText(strings::Text::PetRewardPages),
             static_cast<unsigned long>(pet.state().valid_pages), requiredPages(wardrobe.next));
    smallLabel(target, 310, 578, 168, progress, ui::TextAlign::Right);
  } else {
    smallLabel(target, 48, 578, 430, uiText(strings::Text::PetWardrobeComplete));
  }
  if (petSelection == AchievementsItem) focusRow(target, 623, 54);
  label(target, 48, 634, 240, uiText(strings::Text::PetAchievements));
  drawAchievementCount(target, 288, 639, 190);
  if (petSelection == ShelfItem) focusRow(target, 686, 54);
  label(target, 48, 697, 430, uiText(strings::Text::Shelf));
  drawChrome(Screen::Companion);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

unsigned activeStreak(int32_t today) {
  return pet.activeStreak(today, bookmark.ready());
}

void drawCalendar() {
  screen = Screen::Calendar;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::PetCalendar));
  petCalendar::Date date;
  const int32_t today = petDay(date);
  calendarCurrentMonth = today >= 0 ? petCalendar::monthIndex(date) : -1;
  if (calendarPastMonth >= calendarCurrentMonth) calendarPastMonth = -1;
  calendarHasPrevious = false;
  const auto ink = ui::Paint::solid(ui::Color::Black);
  char text[64];
  if (today < 0) {
    calendarGoalSelected = false;
    ui::TextStyle help{};
    help.maxLines = 3;
    target.text({40, 132, 448, 130}, uiText(strings::Text::PetDateMissing), help);
  } else {
    const bool currentMonth = calendarPastMonth < 0;
    const int displayedMonth = currentMonth ? calendarCurrentMonth : calendarPastMonth;
    const auto month = petCalendar::monthStart(displayedMonth);
    const int32_t firstDay = petCalendar::civilDay(month);
    const int32_t oldestDay = petCalendar::oldestCompletedDay(petHistory | bookmark.history, pet.state().last_qualified_day);
    calendarHasPrevious = displayedMonth > 0 && oldestDay >= 0 && oldestDay < firstDay;
    snprintf(text, sizeof(text), "%02u.%04u", month.month, month.year);
    label(target, 40, 106, 448, text, ui::TextAlign::Center);
    const char* const weekdaysEn[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    const char* const weekdaysRu[] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
    const auto weekdays = language == strings::Language::Russian ? weekdaysRu : weekdaysEn;
    for (unsigned i = 0; i < 7; ++i) {
      smallLabel(target, 34 + i * 66, 164, 64, weekdays[i], ui::TextAlign::Center);
    }
    const unsigned firstColumn = petCalendar::weekday(firstDay);
    for (unsigned day = 1; day <= petCalendar::monthDays(month.year, month.month); ++day) {
      const unsigned index = firstColumn + day - 1;
      const int16_t x = 34 + (index % 7) * 66;
      const int16_t y = 210 + (index / 7) * 52;
      const bool done = petCalendar::completed(petHistory, pet.state().last_qualified_day, firstDay + day - 1);
      if (petCalendar::completed(bookmark.history, pet.state().last_qualified_day, firstDay + day - 1))
        target.stroke({static_cast<int16_t>(x + 11), static_cast<int16_t>(y + 3), 42, 40}, ink, 2, 18);
      if (currentMonth && day == date.day) target.stroke({x, y, 64, 46}, ink, 1);
      if (done) target.fill({static_cast<int16_t>(x + 11), static_cast<int16_t>(y + 3), 42, 40}, ink, 18);
      ui::TextStyle number{};
      number.align = ui::TextAlign::Center;
      number.color = done ? ui::Color::White : ui::Color::Black;
      snprintf(text, sizeof(text), "%u", day);
      target.text({x, static_cast<int16_t>(y + 9), 64, 30}, text, number);
    }
    const unsigned streak = activeStreak(today);
    snprintf(text, sizeof(text), strings::countFormat(strings::Text::PetStreak, language, streak), streak);
    smallLabel(target, 40, 541, 224, text);
    snprintf(text, sizeof(text), strings::countFormat(strings::Text::PetBestStreak, language, bestPetStreak),
             bestPetStreak);
    smallLabel(target, 272, 541, 216, text);
    smallLabel(target, 40, 613, 448, uiText(bookmark.history ? strings::Text::PetProtectedLegend :
                                             strings::Text::PetCalendarLegend));
    snprintf(text, sizeof(text), uiText(bookmark.ready() ? strings::Text::PetBookmarkReady :
             strings::Text::PetBookmark), bookmark.charge, petProgress::bookmarkCost);
    smallLabel(target, 272, 580, 222, text);
    if (currentMonth) {
      const unsigned pages = pet.state().last_read_day == today ? pet.state().day_pages : 0;
      const unsigned goal = dailyGoal.forDay(today);
      snprintf(text, sizeof(text), uiText(strings::Text::PetCalendarProgress), pages, goal);
      smallLabel(target, 40, 580, 224, text);
      const unsigned tomorrow = dailyGoal.forDay(today + 1);
      if (tomorrow != goal) {
        snprintf(text, sizeof(text), strings::countFormat(strings::Text::PetGoalTomorrow, language, tomorrow),
                 tomorrow);
        smallLabel(target, 40, 646, 448, text);
      } else {
        smallLabel(target, 40, 646, 448, uiText(strings::Text::PetBookmarkHelp));
      }
    }
  }
  target.stroke({static_cast<int16_t>(calendarGoalSelected ? 268 : 28), 686, 232, 44}, ink, 2);
  label(target, 28, 693, 232, uiText(strings::Text::PetClock), ui::TextAlign::Center);
  if (today >= 0) label(target, 268, 693, 232, uiText(strings::Text::PetGoal), ui::TextAlign::Center);
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawPetGoal(bool failed = false) {
  screen = Screen::PetGoal;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::PetGoal));
  char text[32];
  snprintf(text, sizeof(text), strings::countFormat(strings::Text::PetGoalPages, language, pendingGoal),
           static_cast<unsigned>(pendingGoal));
  focusRow(target, 146, 64);
  label(target, 40, 163, 448, text, ui::TextAlign::Center);
  smallLabel(target, 40, 246, 448, uiText(strings::Text::PetGoalHelp));
  if (failed) smallLabel(target, 40, 286, 448, uiText(strings::Text::PetGoalError));
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

bool applyPetGoal() {
  petCalendar::Date date;
  const int32_t today = petDay(date);
  if (today < 0) return false;
  if (pendingGoal == dailyGoal.forDay(today + 1)) return true;
  const DailyGoal previous = dailyGoal;
  const bool wasDirty = petJournalDirty;
  dailyGoal = {dailyGoal.forDay(today), pendingGoal, static_cast<uint32_t>(today + 1)};
  petJournalDirty = true;
  if (savePet()) return true;
  dailyGoal = previous;
  petJournalDirty = wasDirty;
  return false;
}

void drawAccessories(bool saveFailed = false) {
  screen = Screen::Accessories;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::PetAccessories));
  drawDragon(target, 92, outfitWith(accessorySelection));
  constexpr size_t visible = 3;
  const size_t first = rewardRanks[accessorySelection] / visible * visible;
  const size_t end = std::min(first + visible, accessoryCount);
  for (size_t row = first; row < end; ++row) {
    const size_t i = rewardOrder[row];
    const int16_t y = 358 + (row - first) * 103;
    if (accessorySelection == i) focusRow(target, y, 90);
    label(target, 48, y + 10, 430, uiText(accessories[i].name));
    if ((i == NoAccessory && !equippedAccessories) || (equippedAccessories & accessoryBit(i))) {
      smallLabel(target, 48, y + 48, 430, uiText(strings::Text::PetAccessoryEquipped));
    } else if (accessoryAvailable(i)) {
      if (!(seenAccessories & accessoryBit(i))) smallLabel(target, 48, y + 48, 430, uiText(strings::Text::PetNew));
    } else {
      char requirement[64];
      snprintf(requirement, sizeof(requirement), uiText(strings::Text::PetAccessoryUnlock),
               static_cast<unsigned long>(pet.state().valid_pages), requiredPages(i));
      smallLabel(target, 48, y + 48, 430, requirement);
    }
  }
  if (saveFailed) smallLabel(target, 40, 676, 448, uiText(strings::Text::PetAccessoryError));
  char range[32];
  snprintf(range, sizeof(range), "%u-%u / %u", static_cast<unsigned>(first + 1),
           static_cast<unsigned>(end), static_cast<unsigned>(accessoryCount));
  smallLabel(target, 24, 714, 480, range, ui::TextAlign::Center);
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void drawPetClock(bool failed = false) {
  screen = Screen::PetClock;
  display.clearScreen();
  auto target = canvas();
  screenTitle(target, uiText(strings::Text::PetClock));
  const strings::Text fields[] = {strings::Text::PetClockYear, strings::Text::PetClockMonth,
                                 strings::Text::PetClockDay, strings::Text::PetClockHour,
                                 strings::Text::PetClockMinute};
  const unsigned values[] = {pendingDate.year, pendingDate.month, pendingDate.day,
                             pendingDate.hour, pendingDate.minute};
  for (size_t i = 0; i < 5; ++i) {
    const int16_t y = 118 + i * 79;
    if (i == dateField) focusRow(target, y, 60);
    char value[12];
    snprintf(value, sizeof(value), "%02u", values[i]);
    label(target, 48, y + 13, 290, uiText(fields[i]));
    label(target, 342, y + 13, 130, value, ui::TextAlign::Right);
  }
  if (failed) smallLabel(target, 40, 551, 448, uiText(strings::Text::PetClockError));
  drawChrome(screen);
  display.displayBuffer(freeink::FreeInkDisplay::FAST_REFRESH);
}

void openClock(Screen parent) {
  clockParent = parent;
  if (petDay(pendingDate) < 0) pendingDate = {2026, 1, 1, 12, 0, 0, 0};
  pendingDate.second = 0;
  dateField = 0;
  drawPetClock();
}

void returnFromClock() {
  if (clockParent == Screen::Settings) drawSettings();
  else if (clockParent == Screen::Achievements) drawAchievements();
  else drawCalendar();
}

void adjustPetClock(int step) {
  const auto wrap = [step](int value, int min, int max) {
    return min + (value - min + step + (max - min + 1)) % (max - min + 1);
  };
  if (dateField == 0) pendingDate.year = wrap(pendingDate.year, petCalendar::firstYear, petCalendar::lastYear);
  else if (dateField == 1) pendingDate.month = wrap(pendingDate.month, 1, 12);
  const unsigned days = petCalendar::monthDays(pendingDate.year, pendingDate.month);
  if (pendingDate.day > days) pendingDate.day = days;
  if (dateField == 2) pendingDate.day = wrap(pendingDate.day, 1, days);
  else if (dateField == 3) pendingDate.hour = wrap(pendingDate.hour, 0, 23);
  else if (dateField == 4) pendingDate.minute = wrap(pendingDate.minute, 0, 59);
}

void enterSleep() {
  saveState(true);
  syncPet();
  reader.close();
  display.deepSleep();
  card.shutdown();
  freeink::PowerManager::powerDownRailsForSleep();
  freeink::PowerManager::deepSleepUntilPowerButton();
}

}  // namespace

void setup() {
  Serial.begin(115200);
  input.begin();
  reader.setRenderCallback([] {
    if (screen == Screen::Reading) {
      rememberReadingPosition();
      if (reader.isEpub()) {
        char location[96];
        snprintf(location, sizeof(location), uiText(strings::Text::EpubLocation),
                 static_cast<unsigned long>(reader.spine() + 1), static_cast<unsigned long>(reader.spineCount()),
                 static_cast<unsigned long>(reader.page() + 1), static_cast<unsigned long>(reader.pageCount()));
        auto target = canvas();
        smallLabel(target, 26, 0, 370, location);
      }
    }
    drawChrome(screen);
  });
  reader.setBuildCallback([] {
    display.clearScreen();
    auto target = canvas();
    label(target, 24, 180, 740, uiText(strings::Text::Rebuilding), ui::TextAlign::Center);
    chrome.draw(display, {});
    display.displayBuffer(freeink::FreeInkDisplay::HALF_REFRESH);
  });
  freeink::applyXteinkDisplayController();
  display.setDisplayX3();
  display.begin();
  if (!display.getFrameBuffer()) {
    Serial.printf("[boot] framebuffer unavailable\n");
    return;
  }
  petRtc.begin();
  mountCard();
  drawHome();
  Serial.printf("[boot] free=%u largest=%u\n", static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(ESP.getMaxAllocHeap()));
}

void loop() {
  input.update();
  if (wakePowerReleasePending) {
    if (!input.isPowerButtonPhysicallyPressed()) wakePowerReleasePending = false;
  } else if (input.wasReleased(InputManager::BTN_POWER)) {
    enterSleep();
  }
  if (screen == Screen::Home) {
    if (!cardReady) {
      if (input.wasReleased(InputManager::BTN_CONFIRM)) {
        mountCard();
        drawHome();
      }
    } else if (previousReleased() || nextReleased()) {
      const bool forward = nextReleased();
      selection = forward ? (selection + 1) % HomeItemCount
                          : (selection + HomeItemCount - 1) % HomeItemCount;
      if (selection == ResumeItem && !canResume()) selection = forward ? LibraryItem : SettingsItem;
      drawHome();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (selection == SettingsItem) {
        openSettings(Screen::Home);
      } else if (selection == PetItem) {
        petSelection = CalendarItem;
        if (!petJournalReady) syncPet();
        drawCompanion();
      } else if (selection == LibraryItem) openLibrary();
      else resumeBook();
    } else if (input.wasReleased(InputManager::BTN_BACK)) resumeBook();
  } else if (!settingsReady && (screen == Screen::Settings || screen == Screen::ReadingSettings)) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      returnFromSettings();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      openSettings(textSettingsParent);
    }
  } else if (screen == Screen::Settings) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawHome();
    else if (previousReleased() || nextReleased()) {
      settingsSelection = (settingsSelection + (nextReleased() ? 1 : SettingsItemCount - 1)) % SettingsItemCount;
      drawSettings();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (settingsSelection == LanguageItem) {
        pendingLanguage = language;
        drawLanguage();
      } else if (settingsSelection == ReadingStyleItem) openSettings(Screen::Settings);
      else openClock(Screen::Settings);
    }
  } else if (screen == Screen::Language) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawSettings();
    else if (previousReleased() || nextReleased()) {
      pendingLanguage = pendingLanguage == strings::Language::English ? strings::Language::Russian
                                                                      : strings::Language::English;
      drawLanguage();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (pendingLanguage == language || saveSettings(pendingLanguage, textSize, typeface)) drawSettings();
      else drawLanguage(true);
    }
  } else if (screen == Screen::Library) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      if (library.atRoot()) drawHome();
      else {
        const auto status = library.parent(card);
        if (status == LibraryBrowser::Status::Ok) drawLibrary();
        else showLibraryError(status);
      }
    } else if (previousReleased() || nextReleased()) {
      const auto status = library.move(card, nextReleased());
      if (status == LibraryBrowser::Status::Ok) drawLibrary();
      else showLibraryError(status);
    } else if (input.wasReleased(InputManager::BTN_CONFIRM) && library.count()) {
      const uint32_t started = millis();
      const auto* entry = library.selectedEntry();
      if (entry && entry->directory) {
        const auto status = library.enter(card);
        if (status == LibraryBrowser::Status::Ok) drawLibrary();
        else showLibraryError(status);
      } else {
        char path[LibraryBrowser::PATH_BYTES];
        const auto status = library.selectedPath(path, sizeof(path));
        if (status == LibraryBrowser::Status::Ok) openBook(path, started, "open");
        else showLibraryError(status);
      }
    }
  } else if (screen == Screen::Reading) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      closeBook();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (reader.noteCount() || reader.contentsCount()) {
        readingMenuSelection = 0;
        drawReadingMenu();
      } else {
        openSettings(Screen::Reading);
      }
    } else if (previousReleased()) {
      const uint32_t started = millis();
      const auto move = reader.previous(display);
      if (move == TextReader::Move::Moved && reader.render(display, "previous", started)) {
        petRenderedPage();
      } else if (move != TextReader::Move::End) {
        saveState(true);
        showError(uiText(strings::Text::PageError), reader.path());
      }
      saveState();
    } else if (nextReleased()) {
      const uint32_t started = millis();
      const auto move = reader.next(display);
      if (move == TextReader::Move::Error) {
        saveState(true);
        showError(uiText(strings::Text::PageError), reader.path());
      } else if (move == TextReader::Move::Moved) {
        if (reader.render(display, "next", started)) petRenderedPage();
        else {
          saveState(true);
          showError(uiText(strings::Text::PageError), reader.path());
        }
        saveState();
      }
    }
  } else if (screen == Screen::ReadingMenu) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      screen = Screen::Reading;
      renderReadingPage();
    } else if (previousReleased() && readingMenuSelection > 0) {
      --readingMenuSelection;
      drawReadingMenu();
    } else if (nextReleased() && readingMenuSelection < readingSettingsRow()) {
      ++readingMenuSelection;
      drawReadingMenu();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (readingMenuSelection == readingSettingsRow()) {
        openSettings(Screen::Reading);
      } else if (readingMenuSelection == reader.noteCount()) {
        contentsCurrent = reader.currentContentsEntry();
        contentsSelection = contentsCurrent >= 0 ? static_cast<size_t>(contentsCurrent) : 0;
        drawContents();
      } else {
        saveState(true);
        const auto result = reader.openNote(display, readingMenuSelection);
        if (result == TextReader::JumpResult::Opened) {
          screen = Screen::Note;
          renderReadingPage();
        } else if (result == TextReader::JumpResult::Missing) {
          if (readingMenuSelection >= reader.noteCount()) readingMenuSelection = 0;
          drawReadingMenu(true);
        } else {
          showError(uiText(strings::Text::PageError), reader.path());
        }
      }
    }
  } else if (screen == Screen::Contents) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      screen = Screen::Reading;
      renderReadingPage();
    } else if (previousReleased() && contentsSelection > 0) {
      --contentsSelection;
      drawContents();
    } else if (nextReleased() && contentsSelection + 1 < reader.contentsCount()) {
      ++contentsSelection;
      drawContents();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      const uint32_t started = millis();
      saveState(true);
      const auto result = reader.jumpToContents(display, contentsSelection);
      if (result == TextReader::JumpResult::Opened) {
        screen = Screen::Reading;
        if (renderReadingPage("contents", started)) {
          petRenderedPage();
          saveState(true);
        }
      } else if (result == TextReader::JumpResult::Missing) {
        drawContents(true);
      } else {
        showError(uiText(strings::Text::PageError), reader.path());
      }
    }
  } else if (screen == Screen::Note) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      screen = Screen::Reading;
      if (reader.returnFromNote(display)) renderReadingPage();
      else showError(uiText(strings::Text::PageError), reader.path());
    } else if (previousReleased() || nextReleased()) {
      const auto move = nextReleased() ? reader.next(display) : reader.previous(display);
      if (move == TextReader::Move::Moved) renderReadingPage();
      else if (move == TextReader::Move::Error) showError(uiText(strings::Text::PageError), reader.path());
    }
  } else if (screen == Screen::ReadingSettings) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      returnFromSettings();
    } else if (previousReleased() || nextReleased()) {
      textSelection = (textSelection + (nextReleased() ? 1 : TEXT_CHOICES - 1)) % TEXT_CHOICES;
      drawReadingSettings(readingStyleUnsaved);
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      applyReadingStyle();
    }
  } else if (screen == Screen::Companion) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawHome();
    else if (!petJournalReady) {
      if (input.wasReleased(InputManager::BTN_CONFIRM)) {
        card.shutdown();
        if (mountCard()) {
          selection = PetItem;
          drawCompanion();
        } else drawHome();
      }
    } else if (previousReleased() || nextReleased()) {
      petSelection = (petSelection + (nextReleased() ? 1 : PetMenuCount - 1)) % PetMenuCount;
      drawCompanion();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (petSelection == CalendarItem) {
        calendarGoalSelected = false;
        calendarPastMonth = -1;
        drawCalendar();
      } else if (petSelection == AccessoriesItem) {
        const auto wardrobe = wardrobeProgress();
        accessorySelection = wardrobe.fresh ? wardrobe.fresh : firstWornAccessory();
        drawAccessories();
      } else if (petSelection == AchievementsItem) {
        drawAchievements();
      } else {
        shelfFirst = 0;
        shelfConfirm = false;
        drawShelf();
      }
    }
  } else if (screen == Screen::Achievements) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawCompanion();
    else if (offerAchievementClock && input.wasReleased(InputManager::BTN_CONFIRM)) openClock(screen);
  } else if (screen == Screen::Shelf) {
    if (input.wasReleased(InputManager::BTN_BACK)) {
      if (shelfConfirm) { shelfConfirm = false; drawShelf(); }
      else drawCompanion();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM) &&
               saved.path[0] && lastBookPath == bookIdFor(saved.path)) {
      if (shelfConfirm) {
        shelfConfirm = false;
        shelfFirst = 0;
        drawShelf(finishedShelf::add(card, lastBookFingerprint, saved.path));
      } else {
        shelfConfirm = true;
        drawShelf();
      }
    } else if (!shelfConfirm && nextReleased() && shelfFirst + finishedShelf::rows < shelfCount) {
      shelfFirst += finishedShelf::rows;
      drawShelf();
    } else if (!shelfConfirm && previousReleased() && shelfFirst) {
      shelfFirst -= finishedShelf::rows;
      drawShelf();
    }
  } else if (screen == Screen::Calendar) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawCompanion();
    else if (calendarHasPrevious && input.wasReleased(InputManager::BTN_UP)) {
      calendarPastMonth = (calendarPastMonth < 0 ? calendarCurrentMonth : calendarPastMonth) - 1;
      drawCalendar();
    } else if (calendarPastMonth >= 0 && input.wasReleased(InputManager::BTN_DOWN)) {
      ++calendarPastMonth;
      drawCalendar();
    } else if (calendarCurrentMonth >= 0 &&
               (input.wasReleased(InputManager::BTN_LEFT) || input.wasReleased(InputManager::BTN_RIGHT))) {
      calendarGoalSelected = !calendarGoalSelected;
      drawCalendar();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (calendarGoalSelected) {
        petCalendar::Date date;
        pendingGoal = dailyGoal.forDay(petDay(date) + 1);
        drawPetGoal();
      } else {
        openClock(Screen::Calendar);
      }
    }
  } else if (screen == Screen::PetGoal) {
    if (input.wasReleased(InputManager::BTN_BACK)) drawCalendar();
    else if (previousReleased() || nextReleased()) {
      pendingGoal = previousReleased() ? pendingGoal % MAX_DAILY_GOAL + 1
                                       : (pendingGoal + MAX_DAILY_GOAL - 2) % MAX_DAILY_GOAL + 1;
      drawPetGoal();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (applyPetGoal()) drawCalendar();
      else drawPetGoal(true);
    }
  } else if (screen == Screen::PetClock) {
    if (input.wasReleased(InputManager::BTN_BACK)) returnFromClock();
    else if (previousReleased() || nextReleased()) {
      adjustPetClock(previousReleased() ? 1 : -1);
      drawPetClock();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM)) {
      if (dateField < 4) {
        ++dateField;
        drawPetClock();
      } else {
        const int32_t day = petCalendar::civilDay(pendingDate);
        pendingDate.weekday = (petCalendar::weekday(day) + 1) % 7;
        if (petRtc.set(pendingDate) && petDay(pendingDate) == day) {
          calendarPastMonth = -1;
          returnFromClock();
        } else drawPetClock(true);
      }
    }
  } else if (screen == Screen::Accessories) {
    // A reward counts as seen only after its preview was actually displayed.
    if ((previousReleased() || nextReleased() || input.wasReleased(InputManager::BTN_BACK) ||
         input.wasReleased(InputManager::BTN_CONFIRM)) && accessoryAvailable(accessorySelection) &&
        accessorySelection && !(seenAccessories & accessoryBit(accessorySelection))) {
      seenAccessories |= accessoryBit(accessorySelection);
      petJournalDirty = true;
    }
    if (input.wasReleased(InputManager::BTN_BACK)) {
      savePet();
      drawCompanion();
    }
    else if (previousReleased() || nextReleased()) {
      const size_t row = rewardRanks[accessorySelection];
      accessorySelection = rewardOrder[(row + (nextReleased() ? 1 : accessoryCount - 1)) % accessoryCount];
      drawAccessories();
    } else if (input.wasReleased(InputManager::BTN_CONFIRM) && accessoryAvailable(accessorySelection)) {
      const uint32_t previous = equippedAccessories;
      const uint32_t outfit = outfitWith(accessorySelection, true);
      if (outfit != previous) {
        const bool wasDirty = petJournalDirty;
        equippedAccessories = outfit;
        petJournalDirty = true;
        if (savePet()) drawCompanion();
        else {
          equippedAccessories = previous;
          petJournalDirty = wasDirty;
          drawAccessories(true);
        }
      }
    }
  } else if (screen == Screen::Error) {
    if (input.wasReleased(InputManager::BTN_CONFIRM) && errorPath[0]) {
      retryError();
    } else if (input.wasReleased(InputManager::BTN_BACK)) {
      reader.close();
      if (errorIsLibrary) library.reset();
      drawHome();
    }
  } else if (input.wasReleased(InputManager::BTN_BACK)) {
    reader.close();
    drawHome();
  }
  delay(10);
}

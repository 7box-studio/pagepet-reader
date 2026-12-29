# PagePet Reader development priorities

The firmware's core job on Xteink X3 is to let a person return to a book quickly and read comfortably using physical buttons. PagePet is an optional companion that progresses with reading and requires no care.

These priorities describe the intended order, not release dates or claims of completed hardware support.

## Progress and next steps

1. **Resume reading.** Verified in the simulator that Home keeps the filename and offers Retry when the file disappears. Library stays available. Restoring the file at its original path lets the reader resume on the saved page.
2. **Books with identical names.** Home shows the last book’s folder. Simulator checks cover long Cyrillic paths and verify that the unsaved position warning takes priority.
3. **EPUB layout changes.** In the simulator, a typeface change moved the passage to a different page near a chapter boundary. Sleep, returning from a long footnote and restarting all preserved the exact character and page image. The [X3 check](X3-BENCHMARK.md#epub-reflow-and-footnotes) uses the same book.
4. **Hardware checks.** Run the [benchmarks on both X3 variants](X3-BENCHMARK.md). Use open times, page-turn latency and available memory to prioritize fixes before release.

## 1. Resume the last book

Home now separates Continue reading, Library, PagePet and Settings, while Back opens the saved book in one action. Library browses SD folders with eight resident rows and returns to the selected book after reading. Verify that this path is discoverable without instructions.

Done when the book can be found and opened with buttons, reading resumes at the saved position after sleep or restart, and missing-book or missing-card cases have clear paths back to Home.

## 2. Adjust text while reading

Reading settings are available from a book and from device settings. Readers can preview three typefaces in two sizes. Consider line spacing and margins after device feedback. Back returns to the book without losing position.

Done when changing a setting rebuilds the page index without losing the reading position or exhausting X3 memory. Verify the entire button path on hardware.

## 3. Recover from card and cache errors

The error screen now shows a clear retry action and a Home path. A damaged page index is rebuilt on retry while the last saved reading position survives.

Done when a reader can return to the book with buttons after card removal, interrupted cache writing, and restart. A PagePet save error must not block reading. Measure [TXT content verification time on warm opens](X3-BENCHMARK.md#measurements) on both X3 variants.

## 4. EPUB and book import

Experimental native EPUB reading now uses an SD-backed catalog and lazy per-chapter page caches. Chapter/character positions survive relayout, links and anchors remain cached, and ordinary text turns skip decompression and parsing. Button navigation to superscript footnotes is implemented. The reading menu opens the book’s table of contents and saves the new reading position after a successful jump. Verify the jump on the physical X3.

Measure first open, cached reopen, page turns, chapter-boundary turns, a jump near the end, free heap, largest free block, and cache size on a physical X3 with representative books. Use the results to validate the native path or choose conversion during transfer if needed. Keep import controls out of the main reading path.

Done when the selected approach preserves ordinary page-turn responsiveness and position recovery.

### EPUB footnotes and endnotes

Confirm opens the current page’s note list, and Back returns from a note to the source page. The simulator covers same-file and separate-file notes, multiple notes, pagination, missing targets, and resume after sleep. Verify these scenarios on the X3.

## 5. Develop PagePet

Someone opens a book for a few minutes, reads a few pages and puts the reader away. When they choose to visit the dragon, they should be able to tell what changed. The dragon needs no care. Reading works with an unset clock and without ever opening PagePet.

### Available today

A forward turn after 15 seconds to five minutes on a page earns XP and wardrobe progress. The daily goal defaults to five pages. A new goal of 1–50 pages takes effect the next day. The calendar keeps a 64-day window ending on the most recent completed day and stores the best streak separately.

[PagePet](../README.md#pagepet) shows the dragon reading, smiling at a completed goal or waving after a break. A moon and stars appear at night. The wardrobe unlocks one of 14 items every 250 credited pages up to 3,500. Seven completed goals earn a bookmark that bridges one missed day. The first pages after a broken streak no longer earn its expired bonus.

PagePet shows the XP needed for the next level and keeps counting pages after the daily goal. The Achievements screen lists Night owl, Weekend reader and Marathon. Changing the typeface preserves marathon progress.

The shelf, lamp and chair appear at 300, 600 and 900 pages. Upgrades preserve furniture and unlocked items. Readers add finished books themselves, which works for short stories and books with endnotes after the last chapter.

### Next checks

1. Compare memory and page-turn timing before and after the update on both X3 variants. Measure additions to a long shelf and test card removal and recovery using the [hardware checklist](X3-BENCHMARK.md).
2. Check the eyes behind glasses, the book in the dragon’s paw and the calendar marks on the actual display. Compare starting to read, meeting the goal and returning after a break.
3. Check whether earning a bookmark and adding a book manually make sense to readers. Keep the current thresholds until there is feedback and preserve earned items.

### How to evaluate the game

Ask readers to find their first reward, equip it and resume reading without instructions. Note when they need help. After a week, ask what they remember about the dragon and when they chose to visit it. Include people returning after a break and those who filled the wardrobe quickly. Revisit the reward rules if people turn pages for the counter or expect to lose items after a break. Observation and interviews are enough for this test. Book data stays on the card.

## Release gate

Test physical X3 units with both known display controllers: buttons, sleep/wake, missing card, interrupted writes, first and cached open, page-turn timing, free heap, and largest free block. A successful build alone does not establish release readiness.

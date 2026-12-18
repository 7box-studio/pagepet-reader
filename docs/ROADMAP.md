# PagePet Reader development priorities

The firmware's core job on Xteink X3 is to let a person return to a book quickly and read comfortably using physical buttons. PagePet is an optional companion that progresses with reading and requires no care.

These priorities describe the intended order, not release dates or claims of completed hardware support.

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

The wardrobe holds 11 items across four slots. PagePet shows the unlocked count and the next page reward. The lantern unlocks at five pages, the satchel at 35, the crown at level three and the scarf after three consecutive goals. The final page reward comes at 150 pages. That takes 30 days at five credited pages per day, or just six days at 25. Test whether watching the dragon’s reading nook grow is rewarding beyond that point.

### Order of work

1. **Make the first reward easy to find.** Test the transition from four pages to the lantern. If readers miss the unlock, show the new item on their next visit to PagePet and let them preview it from Accessories. Confirm equips it and Back keeps the previous outfit. Test multiple unlocks in one session, sleep, restart and an unset clock. There should be no extra display refresh while reading.
2. **Check streak consistency.** Compare the calendar, best streak, XP and scarf eligibility after a missed day. The engine currently uses the stored streak for bonus XP even when the calendar can show zero. Test the first page after a break, midnight, clock rollback, a goal change and backup recovery. A failed companion write must leave position saving available.
3. **Let the dragon react to reading.** Try two still poses first. The dragon turns a page after the first credited turn and waves when the daily goal is met. Show the pose on entry to PagePet. Keep the reading reaction with an unset clock and welcome readers back after a break without reproach. Check the fit of all four accessory slots.
4. **Prototype a reading nook.** Try three permanent details on the PagePet screen. A shelf at 150 pages, a lamp at 300 and a chair at 500 are trial thresholds. Derive the scene from lifetime pages so existing readers see earned details immediately. Check both X3 panels for overlap with the dragon, outfit and text. Avoid a timer or second framebuffer.
5. **Test a bookmark for a missed day.** Use sample calendars to check whether readers want this help. In the prototype, hold one bookmark earned by reading. Mark a protected day separately without adding pages or XP. Test one and two missed days, a missing clock and a restart on the day of use. Decide how protection affects the record and scarf before changing the save format.
6. **Connect the shelf to finished books.** First distinguish finishing a book from a contents jump. Test a short TXT, an EPUB with endnotes, reopening and file replacement. Keep the shelf tied to page totals until these cases can be distinguished reliably.

### How to evaluate the game

Ask readers to find their first reward, equip it and resume reading without instructions. Note when they need help. After a week, ask what they remember about the dragon and when they chose to visit it. Include people returning after a break and those who filled the wardrobe quickly. Revisit the reward rules if people turn pages for the counter or expect to lose items after a break. Observation and interviews are enough for this test. Book data stays on the card.

## Release gate

Test physical X3 units with both known display controllers: buttons, sleep/wake, missing card, interrupted writes, first and cached open, page-turn timing, free heap, and largest free block. A successful build alone does not establish release readiness.

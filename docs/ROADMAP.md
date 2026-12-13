# PagePet Reader development priorities

The firmware's core job on Xteink X3 is to let a person return to a book quickly and read comfortably using physical buttons. PagePet is an optional companion that progresses with reading and requires no care.

These priorities describe the intended order, not release dates or claims of completed hardware support.

## 1. Resume the last book

Home now separates Continue reading, Library, PagePet and language, while Back opens the saved book in one action. Library browses SD folders with eight resident rows and returns to the selected book after reading. Verify that this path is discoverable without instructions.

Done when the book can be found and opened with buttons, reading resumes at the saved position after sleep or restart, and missing-book or missing-card cases have clear paths back to Home.

## 2. Adjust text while reading

The reading screen now has a small button-operated text-size screen with Small and Standard sizes. Consider line spacing and margins after device feedback. Back returns to the book without losing position.

Done when changing a setting rebuilds the page index without losing the reading position or exhausting X3 memory. Verify the entire button path on hardware.

## 3. Recover from card and cache errors

The error screen now shows a clear retry action and a Home path. A damaged page index is rebuilt on retry while the last saved reading position survives.

Done when a reader can return to the book with buttons after card removal, interrupted cache writing, and restart. A PagePet save error must not block reading.

## 4. EPUB and book import

Experimental native EPUB reading now uses an SD-backed catalog and lazy per-chapter page caches. Chapter/character positions survive relayout, links and anchors remain cached, and ordinary text turns skip decompression and parsing. Button navigation to superscript footnotes is implemented. The reading menu opens the book’s table of contents and saves the new reading position after a successful jump. Verify the jump on the physical X3.

Measure first open, cached reopen, page turns, chapter-boundary turns, a jump near the end, free heap, largest free block, and cache size on a physical X3 with representative books. Use the results to validate the native path or choose conversion during transfer if needed. Keep import controls out of the main reading path.

Done when the selected approach preserves ordinary page-turn responsiveness and position recovery.

### EPUB footnotes and endnotes

Confirm opens the current page’s note list, and Back returns from a note to the source page. The simulator covers same-file and separate-file notes, multiple notes, pagination, missing targets, and resume after sleep. Verify these scenarios on the X3.

## 5. Develop PagePet

PagePet has a monthly reading calendar, an adjustable daily goal of 1 to 50 pages and a wardrobe with hats, glasses, medals and items the dragon can hold. The dragon can wear one accessory of each kind at the same time. The goal is optional, defaults to five pages and is visible from PagePet. Reading and position saving continue if companion state fails.

1. Validate the clock, day rollover, interrupted saves and accessory legibility on both X3 panel variants.
2. Verify browsing past months with the side buttons and check the saved completion marks and best streak after a break.
3. Prototype a bookmark that can protect one missed day. Earn it through reading, limit how many can be held, and give protected days their own calendar mark.
4. Add a wool scarf, a tiny satchel and a reading nook. Try cosmetic unlocks for lifetime reading and books finished.

Keep progress on the card. Show rewards and goals inside PagePet, with no interruptions while reading or mandatory care.

## Release gate

Test physical X3 units with both known display controllers: buttons, sleep/wake, missing card, interrupted writes, first and cached open, page-turn timing, free heap, and largest free block. A successful build alone does not establish release readiness.

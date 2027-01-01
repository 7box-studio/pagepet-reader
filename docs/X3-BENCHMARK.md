# Xteink X3 benchmark checklist

This checklist is the release gate for the reading path and the decision about EPUB support. Run it on physical Xteink X3 units; a PlatformIO build cannot replace these measurements.

## Hardware matrix

Run the same card and books on both known X3 panel-controller variants:

- UC8253
- UC8279d

Record the board identifier, firmware commit, card model, card filesystem, and battery level before each run.

## Book fixtures

Generate a card archive with Python 3 from the repository root, then extract its `Books` directory into the microSD root.

```sh
python3 tools/make_x3_benchmark_card.py /tmp/pagepet-x3-benchmark.zip
```

The archive contains:

1. UTF-8 plain text, 100–300 KB.
2. UTF-8 plain text, 1–5 MB.
3. An EPUB with eleven contents entries, nested sections, a long footnote in a separate XHTML file and a broken footnote link. Use section 10 for the near-end jump.
4. Compressed and stored variants of the same DRM-free EPUB, a large single-chapter EPUB and an illustrated EPUB. Include representative books from the reader’s own collection in the hardware run.

Use the same files for cold and warm runs. Remove only the relevant directory under `/.pagepet/cache/` for a cold run; keep it for a warm run.

## Measurements

For every fixture and controller, record:

| Run | What to record |
| --- | --- |
| Cold open | Time from Confirm on a selected book in Library (or Continue reading on Home) to the first rendered page, free heap, largest free block, and cache bytes written. |
| Warm reopen | Time from opening an indexed book to the first rendered page, free heap, and largest free block. |
| Page turns | Time and free heap for 10 ordinary forward turns, 10 backward turns, and a chapter or page-boundary turn. |
| Near-end jump | Select a late section in Contents. Time from confirming the section to seeing its page. Measure both an uncached and a cached jump. Restart and verify the new position. |
| Recovery | Card removal during cache creation, interrupted power, retry result, and saved position after restart. |

The firmware logs page timing in this form at 115200 baud:

```text
[reader] chapter 2/18 page 12/34 render=123ms free=... largest=... action=next total=148ms
```

Use `total` for successful Library opens (`open`), Home resumes (`resume`), error retries (`retry`), book page turns (`next`, `previous`), Contents jumps (`contents`) and text reflow (`reflow`). It starts when the firmware handles the action and ends when the blocking display update returns. It includes any cache building and chapter loading. It excludes button debounce and work after the refresh. Record cold and warm runs separately.

`render` measures only the final page rendering and display update. For `action=render`, including menu returns and footnote views, only this interval is timed and `total` equals `render`. Exclude these rows from navigation measurements. Failed actions have no successful page timing.

Copy the largest observed `render`, the lowest `free`, and the lowest `largest` values into the test notes. Measure cache size on the card after the build and after a warm reopen.

For both TXT sizes, compare three warm opens with the previous firmware on the same card. Record the median Confirm-to-page time and the new `[reader] TXT fingerprint=…ms` time separately. An unchanged book should produce no layout log. With the device off, edit a visible word in place, preserving the byte count and modification time. Resume and check for one rebuild, the new text, and a cache hit on the following open. Ordinary page turns should produce no fingerprint log.

### Summarize serial logs

Save one capture per controller, firmware, book and scenario. Keep cold opens, warm opens, ordinary turns and chapter crossings in separate files. For a warm TXT run, capture three opens of the same book. Start and stop at complete lines. Then run this command from the repository root with Python 3.8 or later.

```sh
python3 tools/summarize_x3.py UC8253-txt-warm.log UC8279d-txt-warm.log > timings.csv
```

Each CSV row covers one operation in one file. Check the sample count before comparing medians. Navigation rows report median and maximum `total`, maximum `render` and the lowest memory readings in bytes. The `render` and `legacy-render` rows only measure rendering. Older firmware needs a separate manual measurement for button-to-page time.

Look for `fingerprint` on TXT opens and check for unexpected `catalog-Ok` or `layout-Ok` rows on warm runs. Build attempts are grouped by status, including failed attempts. Their durations and fingerprint times can overlap the navigation measurement, so do not add them to it. The script rejects captures without page samples and flags malformed timing records before writing any CSV. Measure cache size separately on the card.

## Button path to verify

Home → Library → Up/Down → Confirm enters folders or opens a book. Back from reading returns to its folder with the book selected; Back from a folder selects that folder in its parent, and Back from the root returns Home. Continue reading on Home (or Back as a shortcut) resumes the saved full path. In Reading, Confirm opens the reading menu on pages with footnotes or in books with contents. Select Reading settings there to test both sizes. On books without these menu items, Confirm opens text settings directly. Up/Down previews a size and Confirm applies it. Error screen: Confirm retries, Back returns Home. Power enters sleep; releasing the power button after wake must not trigger a second sleep.

Also test more than eight entries and more than fourteen books in one folder, nested Russian names, empty folders, a removed/renamed folder, card removal while crossing a list-page boundary, and resume after sleep from a nested EPUB. Check that a cold boot does not scan the entire folder tree and that repeatedly opening/closing folders does not grow heap use.

Time Back from a book near the end of a large folder and from a subfolder beyond the first eight rows. Compare with the previous firmware on the same card. Repeat with the card removed just before Back. Reinsert it and press Retry. Verify the selected name and surrounding rows, including a page containing both folders and books. If the selected item was removed while the card was out, expect the first page instead.

Read into a later EPUB chapter, switch to a TXT book, then restart. Check that Continue reading opens the TXT and that selecting the EPUB from the library restores its chapter and page.

With the card removed, press Confirm twice on the reading or library error screen. Reinsert the same card and press Confirm again. Check that reading returns to the last page shown before the failed turn, and that the library returns to the folder and row it was loading. Check that Back returns Home while the card is still absent.

Turn a page within 15 seconds of opening a book, remove the card and press Back. Reinsert the same card and retry until Library opens. Sleep from Library, wake and resume. Check that the last displayed page survived. Repeat with a return to Home before sleep.

On two test cards, put the same book at the same path. Start with a saved position on the first card and an empty `.pagepet` directory on the second. Turn a page, remove the first card, trigger a read error and press Back. Insert the second card and sleep without pressing Confirm. Check that no position or PagePet journal was written to the second card. After waking, open the book there and check that it starts at the beginning.

On a disposable card with a fresh `.pagepet` directory, create an empty file named `.pagepet/positions` to block per-book saves. Read into two books, switch between them and check both positions and the warning in Library and on Home. Try a third book and verify Retry and Home. Power down with the fault still present, remove the blocking file and check that Continue reading still opens the first book at its last saved page.

On a test card, copy `state.dat`, `settings.dat` and `pet.dat` to their respective `.dat.bak` files with the device off. Truncate the originals. Verify the saved page, language and PagePet progress after boot. Interrupt the next save and verify recovery again. After a successful save, check that the updated record loads without a backup. Repeat for a book under `.pagepet/positions/` by switching between two books.

With the device off, rename `.pagepet/state.dat` to `state.dat.bak` on a test card and create an empty directory named `state.dat` in its place. Start the reader and check that Home reports **Could not read position** even after Retry. Remove the card, remove only the empty directory, reinsert the card and press Retry. Resume the book and verify the original page after sleep. Repeat with a per-book record in `.pagepet/positions/` and check that Back from the error still lets you resume the other book.

Save a different language and font. With the reader off, move `settings.dat` to `settings.dat.bak` and create an empty directory named `settings.dat`. Check that books still open and both settings menus offer Retry. From the reading settings warning, go back to the book and turn a page. Open the menu again, remove the test card, remove only the empty directory and reinsert the card. Press Retry and check the saved language and font. Back should show the same passage in the restored font, with no extra PagePet credit. Check the position again after sleep.

Check contents with more than eight entries, nested sections, a missing target, and Back without selecting a section. From a long footnote, test page turns, Back to the source page, and sleep/wake while the note is open. Check that opening either a section or a footnote does not award PagePet progress.

### EPUB reflow and footnotes

1. Generate a fresh card archive and open `07-contents-and-notes.epub` with the Standard size and Sans serif typeface. Jump to Section 10 in Contents.
2. Turn forward until you see “Second chapter”, then go back one page. Record the first visible numbered passage and a few words of the text.
3. Switch to Condensed. Check that the same passage is on screen even if the page number changed. Record the new page number and first line.
4. Sleep, wake and resume. Check the new page number and first line. Open note 1, turn a page in the note and press Back. Check both again.
5. Reopen the note and restart the reader. Resume the book and verify the same page and first line. Check that reading the note earned no PagePet pages or XP.

### Empty chapters and card recovery

In `07-contents-and-notes.epub`, sleep on the first page and resume. Press Up twice. The page should stay on screen without refreshing. Open note 1, remove the card and press Back. Reinsert the card and retry. Check that you return to the first page with the same PagePet count. On the last page, press Down to cache the trailing empty chapter. Resume there after sleep and press Down twice. Check that the note still appears in the menu.

Test every path on both controller variants. Record any difference before changing the UI or refresh mode.

## PagePet calendar

Set local time from PagePet → Reading calendar → Clock. Read four credited pages and sleep. After waking, read one more and check that the day is marked complete. Repeat across midnight and a month boundary, then skip a day and check that the current streak expires. At 250 credited pages, equip the reading lantern and power-cycle the reader to verify the item and calendar marks persist. Check that the calendar prompts for a date when the RTC reports invalid time.

Change only the minutes in Clock, save, then reopen the editor and verify the time. If the clock reports a write failure, check that the edited values stay in the form for another attempt.

Set the daily goal to three pages and restart. Check that the current day still uses its original goal and that the calendar applies the new goal at the next local midnight.

## PagePet on X3

- Read past the daily goal. Check that the dragon and calendar show the same page count after sleep. At 280 XP, check that level 2 starts with any XP earned beyond 280. Look for ghosting where the level bar used to be full.
- Open Achievements with the clock unset. Check that Clock opens the editor and Back returns to Achievements. Set the time to Saturday at 22:00 and read one credited page. Check both awards after sleep. Confirm that opening the book again resets the session count and keeps earned awards.
- With the reader off, rename `.pagepet/pet.dat` to `pet.dat.bak` on a test card and put an empty directory named `pet.dat` in its place. Check the pause message on Home and the Retry and Home buttons in PagePet. Read for 30 seconds, turn a page and close the book. Verify that Continue reading saves the new page. From the PagePet warning screen, remove the card, remove only the empty directory, reinsert the card and press Retry. Check that XP and rewards match the backup. Read another page for 30 seconds and turn it. Verify one new credited page after sleep.
- Read one credited page, remove the card and try another turn. Retry twice, reinsert the same card and retry again. Verify the page and XP count after sleep. Repeat with Back instead of a turn, both before the first journal save and with an existing journal. On a separate run, insert a test card with a different journal and verify that its own progress loads.
- Compare ordinary cached turns before and after the update on the same book. Check the single refresh per turn, heap and largest free block. Leave the dragon visible for five minutes and check that it never refreshes on a timer.
- Check idle, reading, happy and welcome poses with both types of glasses and all four accessory slots occupied. Check the night scene after reading at 22:00. Try pages 249/250 and 3,499/3,500 for accessories and 299/300, 599/600 and 899/900 for furniture. Look for ghosting after returning to the book.
- Start with a copy of an old journal. Check the outfit, record and new reward preview after restart. Complete seven goals, skip one day, then meet the next goal. Check the ring and streak after sleep. Repeat with two missed days and an unset clock.
- Time opening, paging and adding a book to a shelf of 1, 100 and 1,000 entries. Check for one entry after adding a copy twice. Interrupt an append on a disposable card, retry and verify the previous entries. Check that reading and position saving still work with a damaged shelf.
- With the reader off, move a populated `shelf.dat` aside and put an empty directory in its place. Open Finished books and try adding a book. Check that the shelf reports an error and keeps the previous count. Restore the file with the reader off and check the first and last entries.

## EPUB decision

Native EPUB reading is implemented experimentally using an SD-backed catalog and lazy chapter caches; no physical-device performance results are recorded yet. Compare it against TXT before considering it validated. Test compressed and stored chapters, first entry into an uncached chapter, backward chapter turns, empty front/trailing chapters, and a warm resume directly into a late chapter. Verify an unchanged warm cache causes no build refresh.

The logs also report catalog build time and table/parse arena peaks, and chapter layout time and arena/index peaks. The build buffer is 112 KiB (EPUB layout 60 KiB + parse 52 KiB); catalog building uses the same buffer for tables and borrows the framebuffer for parsing. The resident catalog is capped at 64 KiB. The page buffer uses 20 KiB. The chapter index starts at 4 KiB and retries with 32 KiB after releasing the smaller buffer if needed. Compare free heap and warm open time for a short chapter and a chapter with more than 512 pages. Image pages may temporarily request another 96 KiB. These numbers exclude system, XML-parser and image-library heap use: record actual free heap and largest block on the device, including illustrated pages. A chapter remains subject to the SDK page cap and the 32 KiB index budget; a pathological book should return a recoverable error.

Repeat interrupted-write/retry checks for both catalog and page caches, replace an EPUB under the same filename, and verify legacy TXT saves plus EPUB chapter/character positions after sleep and text-size changes. Keep native reading only if first open, warm reopen, page turns, memory headroom, and recovery remain acceptable on both controllers. Otherwise convert EPUB during transfer and keep the on-device reader small.

<p align="center">
  <img src="assets/pagepet-pixel-dragon.png" alt="Monochrome PagePet dragon in pixel art" width="180">
</p>

<h1 align="center">PagePet Reader</h1>

<p align="center"><strong>Open firmware for Xteink X3.</strong> Focused reading, physical buttons, and an optional companion.</p>

<p align="center"><a href="README.ru.md">Русский</a></p>

PagePet Reader is firmware for the **Xteink X3**. The primary experience is returning to a book and reading comfortably with physical buttons. PagePet develops quietly as you read. It never interrupts a page or asks for attention.

## Current state

This is an early development build. It currently provides:

- Local UTF-8 `.txt` and DRM-free, reflowable `.epub` reading from microSD, with pages cached on the card.
- Saved reading positions for individual books and a Resume row for the last book.
- A separate folder-based library, PagePet screen, and English/Russian interface switch, all operated by buttons.
- A monochrome dragon on the optional PagePet screen, drawn from an 8 KB flash-resident sprite without an extra image buffer.
- A local reading calendar, daily streak, and unlockable accessories for the dragon.
- Three bundled typefaces, each in two sizes, with a preview before applying. The reading position is retained when pages are rebuilt.
- Sleep through the power button.
- Battery icon, percentage and charging marker on every screen, including reading. The X3 gauge is sampled at most every 30 seconds when drawing; no timer refreshes the e-ink just to update battery text. Failed reads keep the last good percentage; before the first good sample, the label is `--%`.
- Contextual labels for the four front buttons and arrows beside the side buttons.
- Retry and return-home actions on book, page, and cache errors.

The interface defaults to **English**. Open **Settings → Language**, select **Русский** and press Confirm to save the choice to microSD. To switch back, open **Настройки → Язык** and select **English**.

If you see **Could not read settings**, you can keep reading with the current font. Check the microSD card and press **Retry** to load your settings before making changes. Opening a book also retries the load. If the saved font differs, the reader adjusts the page around your reading position when you leave the menu.

Hardware reading, sleep, recovery, and both known X3 display-controller variants still need device validation. Native EPUB support is experimental; device performance measurements are pending. This build is not a stable daily-use release. See the [development priorities](docs/ROADMAP.md).

The measurement procedure for future hardware runs is in the [X3 benchmark checklist](docs/X3-BENCHMARK.md).

## Interface

### Dragon and rewards

<p align="center">
  <img src="docs/screenshots/dragon-outfit-en.png" alt="Dragon in a stargazer hat and moon pendant holding a daisy at night" width="175">
  <img src="docs/screenshots/wardrobe-rewards-en.png" alt="Previewing the stargazer hat before reaching 3,500 pages" width="175">
  <img src="docs/screenshots/achievements-en.png" alt="Night owl and Weekend reader earned, with 12 pages in the last session" width="175">
  <img src="docs/screenshots/pagepet-calendar-en.png" alt="Calendar with a protected leap day marked by a ring" width="175">
</p>

### Reading

Home gives the last book its own reading card. A solid outline and black spine mark the selected row on the monochrome screen. Library repeats the selected filename in a smaller two-line area to help distinguish long titles. Reading settings mark the current size and typeface and preview the selected option before applying it. Back cancels the selection and returns to reading.

<p align="center">
  <img src="docs/screenshots/epub-reading-en.png" alt="EPUB reading screen with section and page numbers above the text" width="160">
  <img src="docs/screenshots/typeface-preview-en.png" alt="Text size and typeface choices with a reading preview" width="160">
  <img src="docs/screenshots/home-en.png" alt="Home with Continue reading selected" width="160">
  <img src="docs/screenshots/library-en.png" alt="Library with a long selected filename shown below the list" width="160">
  <img src="docs/screenshots/device-settings-en.png" alt="Settings showing language, reading settings, and the local clock" width="160">
</p>

Screenshots show the actual 528×792 framebuffer from the desktop simulator with sample books; physical e-ink appearance still needs device validation.

## Button controls

| Screen | Controls |
| --- | --- |
| Home | Continue reading, Library, PagePet, and Settings. Confirm activates the selected row. Back resumes the saved book directly. |
| Settings | Choose language, preview and change the text size and typeface, or set the local clock. Back returns Home. |
| Library | Up/Down or Left/Right selects a folder/book; Confirm opens it. Back goes to the parent folder, or Home from the card root. |
| Reading | Side buttons or front Left/Right: previous/next page. Confirm opens the reading menu when the book has contents, multiple EPUB sections, or footnotes on the page. Otherwise it opens text settings. Back: return to the book's folder with that book selected. The bottom boxes name each front button's action. |
| Reading menu | Up/Down selects a footnote, Contents, or text settings. Confirm opens the selection. In a footnote, the page buttons turn pages and Back returns to the source page. |
| Contents | Up/Down selects a chapter or section. Confirm jumps to it and saves the new position. Back returns to the book at the current position. |
| PagePet | View today's progress, calendar, accessories and finished books. Back returns Home. |
| Error | Confirm: retry the failed book or page. Back: return Home. |
| Any screen | Power button: sleep. |

Place `.txt` or `.epub` files anywhere in the microSD folder tree, for example `/Books/Author/Book.epub`, then open **Library** from Home. Extensions are case-insensitive. Folders appear first, followed by supported books in the card's directory order; hidden dot-prefixed entries and other file formats are omitted. Only eight rows of the current folder are held in memory, and crossing a list-page boundary scans that folder without indexing the whole tree. There is no 14-book limit. Back restores selection of the folder just exited; returning from reading selects that book in its containing folder.

If the card becomes unavailable while leaving a book or folder, reinsert it and press **Retry**. Library finds the item by name even if its row changed. If the item was renamed or removed, Library shows the first page of the folder.

Home shows the folder below the last book’s name. Long paths show the end of the folder name. An unsaved position warning takes priority over the folder.

If Home shows **Book unavailable**, restore the file with its original name and folder and press **Back**. If the error screen is already open, press **Retry**. You can open another book from Library while the file is missing.

Continue reading saves the full book path and restores nested books after sleep/restart. Browsing folders adds no state writes to the card. Paths are limited to 127 UTF-8 bytes, including separators; an overlong nested path reports an error instead of opening a truncated path.

EPUB uses the existing FreeInkBook streaming engine. First open creates a container catalog on SD and paginates only the current chapter; later chapters are built when reached. Warm opens reuse that catalog and chapter cache. Ordinary text page turns read cached pages without ZIP decompression or XML parsing, and there is no background whole-book processing. A progress screen appears only when a cache needs building. One very long chapter can still take time on its first open.

Reading positions store the chapter and character offset and survive changes to text size and typeface. Existing TXT saves are migrated automatically. Replacing an EPUB at the same path invalidates pages using its ZIP directory, including entry CRCs.

If you see **Reading position not saved** in Library or on Home, reopen the book and close it again once the card is writable. The reader also retries before sleep. After removing the card, reinsert it and press **Retry** before sleep. If you returned Home, press Confirm there to reconnect. A temporarily missing book keeps its pending position as long as the last saved Continue record still matches. Positions held only in memory are lost when the reader powers down.

When switching books, the reader saves the previous book’s position before replacing the Continue reading record. If that save fails, you can still switch between those two books. Opening a third book requires a successful save. Press **Retry** after fixing the card or **Home** to return to the last book via Continue reading.

After an interrupted save, leave any `.bak` files in `.pagepet` in place. The reader can recover reading positions, settings and the PagePet journal from these backups. If the main file is damaged, the reader keeps the backup until a new save succeeds. It ignores unfinished `.part` files when loading.

If you see **Could not read position**, check the microSD card and press **Retry**. The reader waits for access to the saved position before opening the book. This protects a newer page from being replaced by an older backup. If the error affects Continue reading at startup, Home offers Retry until the record is accessible.

When opening a chapter, the reader rebuilds its page index if character offsets go backwards or exceed the chapter length. If the saved position falls inside a cached page, the reader also checks where the next page starts. If the index disagrees with the cached pages when resuming or turning a page, press **Retry** to rebuild the cache and return to the last displayed page.

If a cached EPUB link points past the end of a chapter or note, **Retry** returns to the source page. Follow the link again to try the rebuilt layout. A temporary error reading the catalog or page index leaves the existing cache in place.

On each TXT open, the reader scans the file in 1 KiB chunks to detect edits even when its name, size and timestamp stay the same. A matching cache skips layout. Ordinary turns read only the cached pages.

The small-memory profile uses a 112 KiB temporary build buffer, a catalog capped at 64 KiB, and 20 KiB for the current page. The chapter index starts at 4 KiB. If it does not fit, the reader releases that buffer and retries with 32 KiB. Builds also borrow the existing framebuffer; build and reading buffers do not coexist. PNG/JPEG images use a separate temporary 96 KiB budget only on illustrated pages; images exceeding available memory or using unsupported formats may be omitted. XML/image library allocations and system memory are additional to these arena budgets. Oversized catalogs or chapters fail through the retry/Home screen. DRM, embedded fonts, full browser CSS, and fixed-layout fidelity are not supported yet. The contents list uses the EPUB navigation document or NCX and reads up to eight rows at a time from the SD catalog. It opens near the current reading position and wraps long section titles. If a book has multiple sections and no table of contents, the reading menu offers a numbered section list. The running header shows the section and page within it. Superscript links can open notes in the same or a separate XHTML file. Sleep and restart resume the source page, and viewing notes does not advance PagePet.

## PagePet

The bar under the dragon shows how far you are through the current level. The number beside it tells you how much XP you need for the next one. At level 99 the bar stays full and you keep earning XP. The daily page count keeps going after you meet your goal.

If the card disconnects during reading, reinsert it and press **Retry** before sleep. PagePet keeps recent progress in memory and retries the save if the journal on the card still matches the last one it loaded or saved. Before the first journal save, it checks the Continue reading record instead. If the journal changed, PagePet loads the version on the card.

If PagePet shows **Journal unavailable**, you can keep reading and saving your place. PagePet pauses page counting to protect your progress. Check the card and select **PagePet → Retry** before sleep. The reader also checks the journal when opening or closing a book and before sleep. Pages turned during the pause do not earn XP or count toward the daily goal.

Open **PagePet → Reading calendar** to see this month. The default goal is five credited forward page turns. Select **Daily goal** to choose from 1 to 50 pages. The change is saved on the microSD card and takes effect on the next local day. PagePet credits a turn after spending 15 seconds to 5 minutes on the preceding page. Each completed goal counts as one day in the streak. You have until the end of the next day to continue it.

Use the side buttons to browse back to the earliest month with a saved goal completion and forward to the current month. The calendar keeps completion marks in a 64-day window ending on the most recent completed day. Use the front Left/Right buttons to select Clock or Daily goal.

Meet seven daily goals to earn one **bookmark**. You can hold one at a time. If you miss a day and meet the next day’s goal, the bookmark is used automatically. A ring marks the protected gap. It preserves the streak without adding a day, pages or XP. Two missed days in a row reset the streak and leave the bookmark available. The best streak stays on the card.

If the calendar asks for the date, open **Clock**. Use Up/Down to change a field and Confirm to move to the next field and save. Set the X3 clock to local time. Reading still earns XP and page-based rewards when the clock is unavailable.

The dragon reads after the first credited page and smiles when the daily goal is met. Between 10 pm and 5 am, a crescent moon and stars appear after you read. After a day away, open PagePet before your first credited page to see the dragon wink and wave. The artwork updates only when PagePet is drawn. There are no in-book notifications or background screen refreshes.

### Achievements

Open **PagePet → Achievements** to see what you've earned, including achievements from earlier saves. One credited page between 10 pm and 5 am earns **Night owl**. A page on Saturday or Sunday earns **Weekend reader**. If the clock is unset, you can set it here.

**Marathon** takes 100 credited pages in one session and works without a clock. Changing the typeface or text size keeps the session going. Closing and reopening the book starts a new session. Once earned, the achievement stays in your journal.

### Accessories

Each **250 credited pages** across all books unlocks an item. **PagePet → Accessories** shows your progress toward the next reward and opens new items in preview. Confirm equips an item, confirming a worn item removes it, and Back cancels the preview. You can wear one item each on the head, eyes, chest and paw.

| Pages | Reward | Pages | Reward |
| ---: | --- | ---: | --- |
| 250 | Reading lantern | 2,000 | Top hat |
| 500 | Daisy | 2,250 | Star medal |
| 750 | Reading cap | 2,500 | Book satchel |
| 1,000 | Round glasses | 2,750 | Square glasses |
| 1,250 | Striped scarf | 3,000 | Ribbon medal |
| 1,500 | Pocket book | 3,250 | Reader’s crown |
| 1,750 | Moon pendant | 3,500 | Stargazer hat |

### Reading nook

A bookshelf with a plant appears at 300 credited pages, a floor lamp at 600 and an armchair at 900. You can also unlock the shelf early by adding your first finished book.

In **PagePet → Finished books**, select the last book you opened and confirm to add it. Back cancels. Use the side buttons to browse six entries at a time. The illustration shows up to seven spines and the full list stays on the card. Contents jumps and footnotes never add books. A content fingerprint identifies duplicate copies. You can add a changed edition separately.

<img src="docs/screenshots/finished-books-en.png" alt="Five books on the finished shelf" width="220">

The microSD card’s `.pagepet` folder holds the companion journal `pet.dat` (98 bytes) and `shelf.dat` (136 bytes per book including its filename). Earlier saves load automatically. You keep your page count, outfit, unlocked items and furniture. The next reward skips anything you already earned. Back up the folder before downgrading because older firmware cannot read the new journal.

## Build

Git and PlatformIO are required. The hardware SDK and companion engine are pinned as submodules:

```sh
git clone --recurse-submodules git@github.com:7box-studio/pagepet-reader.git
cd pagepet-reader
pio run -e x3
```

Run `./test/host/run.sh` for integration tests using real EPUB parsing, layout, bitmap fonts, page caches and save migration, with simulated SD/display hardware. It requires C/C++ compilers and Python 3. Set `PAGEPET_SANITIZE=1` to enable AddressSanitizer/UBSan when those runtimes are installed. Tests include compressed/stored EPUB, empty chapters, relayout/resume, same-size replacement, large chapters/catalogs, images/links, malformed input, and SD write/read failures.

The firmware uses [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk) for X3 hardware and book layout, and [PagePet](https://github.com/7box-studio/pagepet) for the companion. The reader bundles DejaVu Sans, DejaVu Serif, and DejaVu Sans Condensed at 18 and 22 px. The font license is in `licenses/DejaVuSans-LICENSE.txt`.

The monochrome pet artwork source is `assets/pagepet-dragon.svg`. After changing it, run `python3 tools/generate_dragon_sprite.py` with librsvg and Pillow installed. This regenerates the one-bit firmware sprite and the README mascot.

## Desktop simulator

On Linux/macOS, run from the repository:

```sh
./tools/simulate.sh
```

Requires `make`, C/C++ compilers and Python 3 with Tk. The first launch builds a native executable; subsequent launches rebuild only changed files. The window runs the actual application in `src/main.cpp`, including menus, PagePet, reading, text settings and saved positions. It displays the real 528×792 portrait framebuffer. Hardware adapters are included only in the computer build and add nothing to the X3 firmware.

Use Up/Down (or Left/Right), Enter and Escape/Backspace as the device buttons. **Power** simulates sleep and wake; **Restart** saves pending changes and reloads the process. The virtual card stays disconnected across sleep and restart until you insert it again. For automated tests, the backend command `power-loss` restarts without saving pending changes. The simulator can also disconnect/reconnect the virtual card, advance reading time by 30 seconds for PagePet checks, and export the screen as PNG.

Four front-button controls below the display match the labels on the screen. The battery controls set the simulated percentage and charging state (initially 82%, unplugged); these are test values, independent of the computer's own battery. Battery state survives simulated sleep/restart.

By default, two sample books, nested examples under `Books/`, and persistent simulated card data live in `.cache/simulator/sdcard/`. Add your own `.epub`/`.txt` files there and reopen Library to refresh the list, or select another folder with **Папка microSD…**. To choose the card at launch:

```sh
./tools/simulate.sh --card /absolute/path/to/books
```

The selected folder acts as a writable SD card: caches, reading positions and settings are stored in its `.pagepet/` directory. Use a dedicated copy of your books if you want isolated test data. The simulator does not execute the ESP32 firmware binary, reproduce physical e-ink refresh/ghosting, measure ESP32 heap limits or predict battery life.

For a windowless PNG snapshot, use `./tools/simulate.sh --snapshot /tmp/pagepet-home.png`. Run `make -f tools/simulator/Makefile check` to build the simulator and run both button-driven test suites without Tk. They cover EPUB/TXT, settings, saved positions, sleep, power loss, card replacement, cache recovery, PagePet and library navigation. Add `PAGEPET_SANITIZE=1` to run with AddressSanitizer and UBSan in a separate build directory.

## Community and license

Updates and discussion: [t.me/pagepet_reader](https://t.me/pagepet_reader).

For project rules and contribution guidance, see the [Code of Conduct](CODE_OF_CONDUCT.md), [Contributing guide](CONTRIBUTING.md), and [Security policy](SECURITY.md). Bug reports and focused feature requests use the [issue templates](.github/ISSUE_TEMPLATE/); pull requests use the [pull request template](.github/PULL_REQUEST_TEMPLATE.md).

The firmware source is available under the [MIT license](LICENSE). Dependencies and the font retain their own licenses.

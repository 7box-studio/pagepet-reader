#!/usr/bin/env python3
"""End-to-end button tests against the native build of src/main.cpp."""
from pathlib import Path
import re
import os
import struct
import tempfile
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile

from client import Backend, gray_frame, save_png
from demo import ensure_demo


def idle_sprite():
    sprite = bytes(int(value, 16) for value in re.findall(
        r"0x([0-9a-fA-F]{2})", Path("include/DragonSprite.h").read_text()))
    return bytes(byte ^ 255 for byte in sprite)


def active_sprite(frame):
    bitmap = frame.split(b"\n", 2)[2]
    return b"".join(bitmap[row * 66 + 17:row * 66 + 49] for row in range(70, 326))


def test_footnotes(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-footnotes-") as folder:
        card = Path(folder)
        with ZipFile(card / "notes.epub", "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr("mimetype", "application/epub+zip", compress_type=ZIP_STORED)
            archive.writestr("META-INF/container.xml",
                             '<container><rootfiles><rootfile full-path="OPS/book.opf"/></rootfiles></container>')
            archive.writestr("OPS/book.opf", '<package version="3.0"><metadata/>'
                             '<manifest><item id="main" href="main.xhtml" media-type="application/xhtml+xml"/>'
                             '<item id="notes" href="notes.xhtml" media-type="application/xhtml+xml"/>'
                             '</manifest><spine><itemref idref="main"/></spine></package>')
            archive.writestr("OPS/main.xhtml", '<html><body><p>Read this '
                             '<a href="#local"><sup>1</sup></a> '
                             '<sup><a href="notes.xhtml#remote">2</a></sup> '
                             '<a href="notes.xhtml#absent"><sup>3</sup></a></p>'
                             + '<p>Body text and more words.</p>' * 85
                             + '<p id="local">The local footnote.</p></body></html>')
            archive.writestr("OPS/notes.xhtml", '<html><body><p id="remote">The long footnote.</p>'
                             + '<p>This explanation spans more than one page.</p>' * 90 + '</body></html>')

        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            key("ok")
            source = key("ok")
            assert source["screen"] == "reading"
            assert key("ok")["screen"] == "reading-menu"
            assert key("down")["screen"] == "reading-menu"
            key("down")
            assert key("ok")["screen"] == "reading-menu"  # missing anchor in another document
            key("up")
            remote = key("ok")
            assert remote["screen"] == "note" and remote["pages"] > 1
            assert key("up")["page"] == remote["page"]
            key("advance")
            turned = key("down")
            assert turned["page"] == remote["page"] + 1 and turned["petPages"] == source["petPages"]
            restored = key("back")
            assert restored["screen"] == "reading"
            assert (restored["page"], restored["character"]) == (source["page"], source["character"])
            key("ok")
            local = key("ok")
            assert local["screen"] == "note" and local["page"] > source["page"], local
            assert key("power")["sleeping"]
            key("power")
            restored = key("back")
            assert restored["screen"] == "reading" and restored["character"] == source["character"]
            key("ok")
            for _ in range(3):
                key("down")
            assert key("ok")["screen"] == "settings"
        finally:
            backend.close()


def test_contents(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-contents-") as folder:
        card = Path(folder)
        (card / "other.txt").write_text("Another book.\n", encoding="utf-8")
        with ZipFile(card / "contents.epub", "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr("mimetype", "application/epub+zip", compress_type=ZIP_STORED)
            archive.writestr("META-INF/container.xml",
                             '<container><rootfiles><rootfile full-path="OPS/book.opf"/></rootfiles></container>')
            archive.writestr("OPS/book.opf", '<package version="3.0"><metadata/><manifest>'
                             '<item id="main" href="main.xhtml" media-type="application/xhtml+xml"/>'
                             '<item id="next" href="next.xhtml" media-type="application/xhtml+xml"/>'
                             '<item id="nav" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/>'
                             '</manifest><spine><itemref idref="main"/><itemref idref="next"/></spine></package>')
            archive.writestr("OPS/nav.xhtml",
                             '<html xmlns:epub="http://www.idpf.org/2007/ops"><body><nav epub:type="toc"><ol>'
                             '<li><a href="main.xhtml">Start</a><ol>'
                             + ''.join(f'<li><a href="main.xhtml#s{i}">Section {i}</a></li>' for i in range(7))
                             + '</ol></li><li><a href="next.xhtml#missing">Missing</a></li>'
                             '<li><a href="next.xhtml#target">A chapter with a long title that wraps to the next line</a></li>'
                             '</ol></nav></body></html>')
            archive.writestr("OPS/main.xhtml", '<html><body><p>Introduction.</p>'
                             + ''.join(f'<p id="s{i}">Section {i}.</p>' for i in range(7)) + '</body></html>')
            archive.writestr("OPS/next.xhtml", '<html><body>' + '<p>Before the target section.</p>' * 90
                             + '<p id="target">Target section.</p>'
                             + '<p>Reading continues after the target section.</p>' * 90 + '</body></html>')

        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            key("ok")
            source = key("ok")
            assert key("ok")["screen"] == "reading-menu"
            assert key("ok")["screen"] == "contents"
            for _ in range(8):
                assert key("down")["screen"] == "contents"
            missing = key("ok")
            assert missing["screen"] == "contents" and missing["chapter"] == source["chapter"]
            assert key("back")["character"] == source["character"]
            key("ok")
            key("ok")
            for _ in range(9):
                key("down")
            key("advance")  # time on the source page precedes the jump
            target = key("ok")
            assert target["screen"] == "reading" and target["chapter"] == 1 and target["page"] > 0, target
            assert target["petPages"] == source["petPages"]
            turned = key("down")
            assert turned["page"] == target["page"] + 1 and turned["petPages"] == source["petPages"]
            key("advance")
            assert key("down")["petPages"] == source["petPages"] + 1
            key("up")
            returned = key("up")
            assert returned["page"] == target["page"]
            key("restart")
            resumed = key("back")
            assert resumed["screen"] == "reading"
            assert (resumed["chapter"], resumed["character"]) == (returned["chapter"], returned["character"])
            # Reflow twice, with a distinct cache for each typeface, then resume
            # at the same chapter and exact character after restarting.
            builds = resumed["builds"]
            for option, expected_typeface in ((2, 1), (3, 2)):
                assert key("ok")["screen"] == "reading-menu"
                key("down")
                assert key("ok")["screen"] == "settings"
                for _ in range(option):
                    key("down")
                changed = key("ok")
                assert changed["screen"] == "reading" and changed["typeface"] == expected_typeface
                assert (changed["chapter"], changed["character"]) == (returned["chapter"], returned["character"])
                assert changed["builds"] == builds + 1
                builds = changed["builds"]
            key("restart")
            assert key("back")["typeface"] == 2
            # Anchor at the target, then reopen Contents and press Open without
            # moving. It must focus that same subchapter across TOC screens.
            key("ok")
            key("ok")
            key("down")
            key("down")
            target = key("ok")
            assert target["screen"] == "reading" and target["chapter"] == 1
            key("ok")
            backend.send("ok")
            state, contents = backend.ready()
            assert state["screen"] == "contents"
            save_png(contents, Path("/tmp/pagepet-epub-contents.png"))
            assert key("ok")["character"] == target["character"]
            key("back")
            key("down")
            assert key("ok")["book"] == "/other.txt"
            key("back")
            key("up")
            restored = key("ok")
            assert restored["book"] == "/contents.epub"
            assert (restored["chapter"], restored["character"]) == (target["chapter"], target["character"])
        finally:
            backend.close()


def test_pet_calendar(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-calendar-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A dragon found another book.\n" * 2000, encoding="utf-8")
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="unset"))
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()

            def read_pages(count):
                for _ in range(count):
                    key("advance")
                    state, _ = key("down")
                    assert state["screen"] == "reading"
                return state

            key("down")
            state, idle = key("ok")
            assert state["screen"] == "companion"
            # Check orientation, centering and the unmodified idle pose.
            assert active_sprite(idle) == idle_sprite()
            assert (state["petUnlocked"], state["petNextReward"]) == (0, 1)  # Lantern, even without a clock.
            state, no_clock = key("ok")
            assert state["screen"] == "calendar" and state["petStreak"] == 0
            assert key("up")[1] == no_clock
            assert key("ok")[0]["screen"] == "pet-clock"
            key("up")
            for _ in range(4):
                assert key("ok")[0]["screen"] == "pet-clock"
            key("up")
            state, configured = key("ok")
            assert state["screen"] == "calendar" and no_clock != configured
            key("clock 2028-02-29T23:56")
            key("back")
            key("down")
            assert key("ok")[0]["screen"] == "accessories"
            key("down")
            assert key("ok")[0]["petAccessory"] == 0  # locked
            key("back")
            key("back")
            key("up")
            assert key("ok")[0]["screen"] == "library"
            assert key("ok")[0]["screen"] == "reading"
            assert read_pages(4)["petDayPages"] == 4
            assert key("power")[0]["sleeping"]
            assert key("power")[0]["screen"] == "home"
            assert key("back")[0]["screen"] == "reading"
            state = read_pages(1)
            assert (state["petStreak"], state["petHistory"]) == (1, "1")
            first_day = state["petQualifiedDay"]
            key("clock 2028-03-01T00:01")
            state = read_pages(5)
            assert state["petQualifiedDay"] == first_day + 1
            assert (state["petStreak"], state["petHistory"]) == (2, "3")
            assert state["petBestStreak"] == 2
            key("back")
            key("back")
            key("down")
            key("down")
            assert key("ok")[0]["screen"] == "companion"
            state, calendar = key("ok")
            assert state["screen"] == "calendar" and state["petStreak"] == 2
            save_png(calendar, Path("/tmp/pagepet-calendar.png"))
            assert key("down")[1] == calendar  # No future months.
            state, february = key("up")
            assert state["screen"] == "calendar" and february != calendar
            # February 29, 2028 was a Tuesday in the fifth calendar row.
            _, _, rows = gray_frame(february)
            assert rows[437][116] == 0  # Filled completion mark.
            assert rows[418][112] == 255  # No outline for today's date.
            assert key("up")[1] == february  # No earlier saved days.
            assert key("down")[1] == calendar
            _, january = key("clock 2029-01-01T12:00")
            _, december = key("up")
            assert december != january
            assert key("down")[1] == january
            assert key("clock 2028-03-01T00:04")[1] == calendar
            key("back")
            key("down")
            state, wardrobe = key("ok")
            assert state["screen"] == "accessories"
            save_png(wardrobe, Path("/tmp/pagepet-accessories.png"))
            assert state["petPreview"] == state["petFresh"] == 1
            assert key("ok")[0]["petAccessory"] == 1
            # Try on the hat, then equip it without replacing the lantern.
            assert key("ok")[0]["screen"] == "accessories"
            state, cap_preview = key("up")
            assert state["petPreview"] == 3
            state, cap_preview = key("down")
            assert state["petPreview"] == 4
            assert state["petOutfit"] == 1 << 1 and cap_preview != wardrobe
            assert key("ok")[0]["petOutfit"] == (1 << 1) | (1 << 4)
            key("up")
            assert key("ok")[0]["screen"] == "calendar"
            key("right")
            assert key("ok")[0]["screen"] == "pet-goal"
            key("down")
            key("down")
            state, _ = key("ok")
            assert state["screen"] == "calendar"
            assert (state["petDailyGoal"], state["petNextGoal"], state["petStreak"]) == (5, 3, 2)
            state, _ = key("restart")
            assert (state["petAccessory"], state["petStreak"], state["petHistory"]) == (1, 2, "3")
            assert state["petOutfit"] == (1 << 1) | (1 << 4)
            assert (state["petDailyGoal"], state["petNextGoal"]) == (5, 3)
            state, _ = key("clock 2028-03-02T00:00")
            assert (state["petDailyGoal"], state["petStreak"]) == (3, 2)
            key("clock 2028-03-03T12:00")
            expired = key("back")[0]
            assert expired["petStreak"] == 0
            after_break = read_pages(2)
            assert after_break["petStreak"] == 0 and after_break["petXP"] == expired["petXP"] + 20
            state = read_pages(1)
            assert (state["petStreak"], state["petHistory"]) == (1, "13")
            assert state["petBestStreak"] == 2
            key("back")
            record = card / ".pagepet/pet.dat"
            record.rename(record.with_suffix(".dat.bak"))
            state, _ = key("restart")
            assert (state["petAccessory"], state["petStreak"], state["petHistory"]) == (1, 1, "13")
            assert state["petDailyGoal"] == 3
            assert state["petBestStreak"] == 2
            backup = record.with_suffix(".dat.bak")
            latest_journal = backup.read_bytes()
            for size, goal in [(62, 3), (58, 3), (50, 5)]:
                previous_journal = bytearray(latest_journal[:size])
                previous_journal[46:50] = (1).to_bytes(4, "little")  # Legacy single-item ID
                checksum = 2166136261
                for byte in previous_journal:
                    checksum = ((checksum ^ byte) * 16777619) & 0xFFFFFFFF
                backup.write_bytes(previous_journal + checksum.to_bytes(4, "little"))
                state, _ = key("restart")
                assert (state["petAccessory"], state["petHistory"], state["petDailyGoal"]) == (1, "13", goal)
                assert state["petOutfit"] == 1 << 1
                assert state["petBestStreak"] == 2
            # The original engine record remains readable after an upgrade.
            backup.write_bytes(backup.read_bytes()[:38])
            state, _ = key("restart")
            assert (state["petPages"], state["petStreak"], state["petHistory"]) == (13, 1, "1")
            assert state["petBestStreak"] == 1
        finally:
            backend.close()


def test_accessory_unlocks(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-unlocks-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A dragon found another book.\n" * 6000, encoding="utf-8")
        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command, screen=None):
                backend.send(command)
                state, frame = backend.ready()
                if screen:
                    assert state["screen"] == screen, state
                return state, frame

            def read_pages(count):
                for _ in range(count):
                    key("advance")
                    state, _ = key("down", "reading")
                return state

            def open_wardrobe(item):
                state, _ = key("ok", "accessories")
                for _ in range((item - state["petPreview"]) % 12):
                    state, _ = key("down", "accessories")
                return state

            def visit_wardrobe(item):
                key("back", "library")
                home, _ = key("back", "home")
                for _ in range((2 - home["selection"]) % 4):
                    key("down", "home")
                key("ok", "companion")
                key("down", "companion")
                return open_wardrobe(item)

            def resume(from_preview=False):
                if from_preview:
                    key("back", "companion")
                key("back", "home")
                key("back", "reading")

            key("clock 2028-02-27T12:00")
            key("ok", "library")
            key("ok", "reading")
            state = read_pages(5)
            assert (state["petUnlocked"], state["petNextReward"]) == (1, 4)  # Cap before pocket book.
            key("clock 2028-02-28T12:00")
            assert read_pages(5)["petBestStreak"] == 2
            scarf_id, satchel_id, crown_id = 9, 10, 11
            visit_wardrobe(scarf_id)
            locked, preview = key("ok", "accessories")
            assert locked["petOutfit"] == 0
            save_png(preview, Path("/tmp/pagepet-wardrobe-locked.png"))
            resume(from_preview=True)

            key("clock 2028-02-29T12:00")
            assert read_pages(5)["petBestStreak"] == 3
            key("clock 2028-03-03T12:00")
            assert visit_wardrobe(scarf_id)["petStreak"] == 0
            scarf, _ = key("ok", "companion")
            assert scarf["petOutfit"] == 1 << scarf_id
            resume()

            state = read_pages(19)
            assert (state["petPages"], state["petNextReward"]) == (34, satchel_id)
            visit_wardrobe(satchel_id)
            assert key("ok", "accessories")[0]["petOutfit"] == 1 << scarf_id
            resume(from_preview=True)
            state = read_pages(1)
            assert (state["petPages"], state["petNextReward"]) == (35, 3)
            visit_wardrobe(satchel_id)
            current_outfit = (1 << scarf_id) | (1 << satchel_id)
            assert key("ok", "companion")[0]["petOutfit"] == current_outfit
            open_wardrobe(crown_id)
            assert key("ok", "accessories")[0]["petOutfit"] == current_outfit
            key("back", "companion")
            open_wardrobe(4)  # Equip the cap so the crown can replace it later.
            assert key("ok", "companion")[0]["petOutfit"] == current_outfit | (1 << 4)
            resume()

            assert read_pages(30)["petPages"] == 65
            visit_wardrobe(3)  # Round glasses use a separate slot.
            assert key("ok", "companion")[0]["petOutfit"] == current_outfit | (1 << 4) | (1 << 3)
            open_wardrobe(crown_id)
            equipped, outfit = key("ok", "companion")
            current_outfit |= (1 << crown_id) | (1 << 3)
            assert equipped["petOutfit"] == current_outfit
            assert (equipped["petUnlocked"], equipped["petNextReward"]) == (8, 6)
            save_png(outfit, Path("/tmp/pagepet-wardrobe-unlocked.png"))
            restored, _ = key("restart", "home")
            assert restored["petOutfit"] == current_outfit and restored["petBestStreak"] == 3
            assert (restored["petUnlocked"], restored["petNextReward"]) == (8, 6)
            key("back", "reading")
            assert read_pages(84)["petNextReward"] == 8
            state = read_pages(1)
            assert (state["petPages"], state["petUnlocked"], state["petNextReward"]) == (150, 11, 0)
        finally:
            backend.close()


def test_nook(binary):
    # Feed the original engine format to the real upgrade path. Only the
    # lifetime page count differs, so comparing the artwork isolates each tier.
    import binascii
    with tempfile.TemporaryDirectory(prefix="pagepet-nook-") as folder:
        card = Path(folder)
        data = card / ".pagepet"
        data.mkdir()
        scenes = {}
        for pages in (149, 150, 299, 300, 499, 500):
            record = struct.pack("<2sBBIIIIiiHHHBB", b"CP", 1, 0, 6000, pages, 0, 0, -1, -1, 0, 0, 0, 7, 0)
            (data / "pet.dat").write_bytes(record + struct.pack("<H", binascii.crc_hqx(record, 0xffff)))
            backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="unset"))
            try:
                backend.ready()
                backend.send("down")
                backend.ready()
                backend.send("ok")
                state, frame = backend.ready()
                assert state["petFresh"] == 0 and state["petPages"] == pages
                assert state["screen"] == "companion"
                _, _, rows = gray_frame(frame)
                scenes[pages] = (b"".join(row[35:154] for row in rows[80:315]),
                                 b"".join(row[370:490] for row in rows[80:315]))
            finally:
                backend.close()
        assert scenes[149][0] != scenes[150][0] and scenes[149][1] == scenes[150][1]
        assert scenes[150] == scenes[299] and scenes[300] == scenes[499]
        assert scenes[299][1] != scenes[300][1] and scenes[499][1] != scenes[500][1]
        assert scenes[150][0] == scenes[500][0]


def test_bookmark(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-bookmark-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long story about a dragon.\n" * 5000, encoding="utf-8")
        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            def read(count):
                for _ in range(count):
                    before = key("advance")
                    state = key("down")
                    assert state["screen"] == "reading" and state["petPages"] == before["petPages"] + 1
                    assert state["refreshes"] == before["refreshes"] + 1
                    assert state["sourceReads"] == before["sourceReads"]
                return state

            key("clock 2028-02-22T12:00")
            key("ok")
            key("ok")
            for n in range(7):
                key(f"clock 2028-02-{22+n}T12:00")
                state = read(5)
                assert state["petBookmark"] == state["petStreak"] == n + 1
            assert state["petHistory"] == "127" and state["petFresh"] == 1
            assert key("restart")["petBookmark"] == 7
            key("back")
            key("clock unset")
            assert read(1)["petBookmark"] == 7
            key("clock 2028-02-26T12:00")  # Rolling back must not spend the bookmark.
            assert read(1)["petBookmark"] == 7
            key("clock 2028-03-01T09:00")  # Leap day skipped.
            before = read(4)
            assert before["petBookmark"] == before["petStreak"] == 7
            assert before["petProtected"] == "0"
            earned = read(1)
            assert (earned["petBookmark"], earned["petProtected"], earned["petHistory"]) == (0, "2", "509")
            assert earned["petXP"] - before["petXP"] == 14
            assert earned["petStreak"] == earned["petBestStreak"] == 8
            assert key("restart")["petProtected"] == "2"
            key("back")
            assert read(1)["petBookmark"] == 0  # Same day after restarting.
            key("back")
            key("back")
            key("down")
            key("down")
            assert key("ok")["petFresh"] == 1
            key("ok")
            backend.send("up")
            state, february = backend.ready()
            assert state["screen"] == "calendar"
            _, _, rows = gray_frame(february)
            assert rows[437][116] == 255 and rows[440][111] == 0  # Feb 29 ring, not filled.
            save_png(february, Path("/tmp/pagepet-protected-month.png"))
            key("back")
            key("down")
            assert key("ok")["petPreview"] == 1
            dismissed = key("back")
            assert dismissed["petOutfit"] == 0 and dismissed["petFresh"] != 1
            assert key("restart")["petFresh"] == dismissed["petFresh"]
            key("back")
            for day in range(2, 9):
                key(f"clock 2028-03-{day:02}T09:00")
                state = read(5)
            assert state["petBookmark"] == 7
            key("clock 2028-03-11T12:00")
            state = read(5)
            assert state["petStreak"] == 1 and state["petBookmark"] == 7
            key("clock 2028-06-01T12:00")
            state = read(5)
            assert (state["petProtected"], state["petHistory"]) == ("0", "1")
        finally:
            backend.close()


def test_finished_shelf(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-shelf-") as folder:
        card = Path(folder)
        book = card / "Глава.txt"
        book.write_text("One page.\n", encoding="utf-8")
        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            def visit():
                key("back")
                home = key("back")
                for _ in range((2 - home["selection"]) % 4):
                    key("down")
                key("ok")
                key("up")
                return key("ok")

            key("ok")
            assert key("ok")["pages"] == 1
            assert visit()["screen"] == "shelf"
            assert key("ok")["shelfConfirm"]
            assert not key("back")["shelfConfirm"]
            path = card / ".pagepet/shelf.dat"
            assert not path.exists()
            key("ok")
            key("card-off")
            assert key("ok")["petBooks"] == 0
            key("card-on")
            for _ in range(2):
                assert key("ok")["shelfConfirm"]
                assert key("ok")["petBooks"] == 1
                assert path.stat().st_size == 136
            with path.open("ab") as file:
                file.write(b"torn")
            assert key("restart")["petBooks"] == 1
            for i in range(2, 8):
                book.write_text(f"New page{i}\n", encoding="utf-8")
                assert key("back")["screen"] == "reading"
                assert visit()["petBooks"] == i - 1
                key("ok")
                state = key("ok")
                assert state["petBooks"] == i and state["petPages"] == 0
                assert path.stat().st_size == 136 * i
                key("back")
                key("back")
            key("back")
            assert visit()["petBooks"] == 7
            assert key("down")["shelfFirst"] == 6
            assert key("up")["shelfFirst"] == 0
            key("back")
            key("back")
            assert key("back")["screen"] == "reading"
        finally:
            backend.close()


def main():
    binary = Path(".cache/simulator/pagepet-simulator").resolve()
    with tempfile.TemporaryDirectory(prefix="pagepet-simulator-") as folder:
        card = Path(folder)
        ensure_demo(card)
        # Version 2 settings contained size and language only.
        settings = card / ".pagepet/settings.dat"
        settings.parent.mkdir(exist_ok=True)
        legacy = struct.pack("<4I", 0x50504c31, 2, 0, 0)
        checksum = 2166136261
        for byte in legacy:
            checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
        settings.write_bytes(legacy + struct.pack("<I", checksum))
        backend = Backend(binary, card)
        try:
            state, _ = backend.ready()
            assert state["screen"] == "home" and state["selection"] == 1
            assert state["textSize"] == 0 and state["typeface"] == 0
            assert state["libraryCount"] == 0  # Home does not scan the card tree
            assert state["batteryKnown"] and state["battery"] == 82 and state["batteryReads"] == 1

            def key(command):
                backend.send(command)
                return backend.ready()

            state, _ = key("left")
            assert state["selection"] == 3
            assert key("ok")[0]["screen"] == "device-settings"
            assert key("ok")[0]["screen"] == "language"
            key("down")
            assert key("back")[0]["language"] == 0
            key("ok")
            key("down")
            key("card-off")
            state, _ = key("ok")
            assert state["language"] == 0 and state["screen"] == "language"
            key("card-on")
            state, _ = key("ok")
            assert state["language"] == 1 and state["screen"] == "device-settings"
            key("down")
            assert key("ok")[0]["screen"] == "settings"
            assert key("ok")[0]["textSize"] == 0
            key("ok")
            key("down")
            assert key("ok")[0]["textSize"] == 1
            key("down")
            assert key("ok")[0]["screen"] == "pet-clock"
            assert key("back")[0]["screen"] == "device-settings"
            _, settings_frame = key("ok")
            save_png(settings_frame, Path("/tmp/pagepet-device-clock.png"))
            for _ in range(4):
                assert key("ok")[0]["screen"] == "pet-clock"
            state, settings_frame = key("ok")
            assert state["screen"] == "device-settings"
            save_png(settings_frame, Path("/tmp/pagepet-device-settings.png"))
            assert key("back")[0]["screen"] == "home"
            key("right")
            state, _ = key("ok")
            assert state["screen"] == "library" and state["libraryCount"] == 3
            assert state["libraryRows"][0] == {"name": "Books", "folder": True}
            key("down")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["book"] == "/01-demo.epub"
            assert state["chapters"] == 2 and state["pages"] > 3
            assert state["batteryReads"] == 1
            builds, reads = state["builds"], state["sourceReads"]
            key("down")
            key("advance")
            state, reading = key("down")
            assert state["page"] == 2 and state["petPages"] == 1
            assert state["batteryReads"] == 2  # 30s elapsed; only the next render polls
            assert state["builds"] == builds and state["sourceReads"] == reads
            assert state["character"] > 0
            save_png(reading, Path("/tmp/pagepet-simulator-reading.png"))
            state, _ = key("left")
            assert state["page"] == 1
            state, _ = key("right")
            assert state["page"] == 2
            key("advance")
            assert key("left")[0]["petPages"] == 1
            assert key("right")[0]["petPages"] == 1
            state, low = key("battery 5 0")
            assert state["battery"] == 5 and not state["charging"]
            assert state["sourceReads"] == reads
            save_png(low, Path("/tmp/pagepet-chrome-low.png"))
            state, charged = key("battery 100 1")
            assert state["battery"] == 100 and state["charging"]
            assert low != charged
            save_png(charged, Path("/tmp/pagepet-chrome-charging.png"))
            state, _ = key("battery-fail")
            assert state["batteryKnown"] and state["battery"] == 100 and not state["charging"]
            state, _ = key("battery 150 0")
            assert state["battery"] == 100
            state, _ = key("battery 0 0")
            assert state["batteryKnown"] and state["battery"] == 0

            state_file = card / ".pagepet/state.dat"
            persisted = state_file.read_bytes()
            last_page, _ = key("down")
            assert last_page["screen"] == "reading" and last_page["page"] == 3
            assert last_page["petPages"] == 1
            assert state_file.read_bytes() == persisted  # latest turn is still in memory
            key("card-off")
            state, _ = key("down")
            assert state["screen"] == "error"
            for _ in range(2):
                state, _ = key("ok")
                assert state["screen"] == "error"
            key("card-on")
            state, _ = key("ok")
            assert state["screen"] == "reading"  # real retry/remount path
            for field in ("book", "chapter", "page", "character"):
                assert state[field] == last_page[field], (field, state[field], last_page[field])
            assert state_file.read_bytes() != persisted

            before = state["character"]
            builds = state["builds"]
            key("ok")
            key("down")
            key("ok")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["character"] == before and state["builds"] == builds
            key("ok")
            key("down")
            state, _ = key("ok")
            assert state["screen"] == "settings"
            key("left")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["textSize"] == 0
            assert 0 < state["character"] <= before
            pet_pages = state["petPages"]
            key("advance")
            state, _ = key("down")
            assert state["petPages"] == pet_pages + 1
            character = state["character"]
            state, _ = key("power")
            assert state["sleeping"]
            state, _ = key("power")  # exec/reset + actual state loading
            assert state["screen"] == "home" and not state["sleeping"]
            assert state["batteryKnown"] and state["battery"] == 0
            assert state["language"] == 1 and state["textSize"] == 0
            state, _ = key("back")
            assert state["screen"] == "reading" and state["character"] == character

            key("back")
            key("back")
            key("down")
            key("down")
            state, pet = key("ok")
            assert state["screen"] == "companion" and state["petPages"] == pet_pages + 1
            save_png(pet, Path("/tmp/pagepet-simulator-pet.png"))
            # The dragon now holds an open book in the reading pose.
            assert active_sprite(pet) != idle_sprite()
            key("back")
            key("up")
            state, _ = key("ok")
            assert state["screen"] == "library"
            key("down")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["book"] == "/02-demo.txt"
            state, _ = key("down")
            txt_character = state["character"]
            assert txt_character > 0
            key("back")
            # Simulate a power cut after moving an archived position to its backup.
            archive, = (card / ".pagepet/positions").glob("*.dat")
            archive.rename(archive.with_suffix(".dat.bak"))
            state, _ = key("restart")
            assert state["screen"] == "home"
            state, _ = key("back")
            assert state["screen"] == "reading" and state["book"] == "/02-demo.txt"
            assert state["character"] == txt_character
            key("back")
            key("up")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["book"] == "/01-demo.epub"
            assert state["character"] == character
            key("back")
            key("down")
            state, _ = key("ok")
            assert state["screen"] == "reading" and state["book"] == "/02-demo.txt"
            assert state["character"] == txt_character
            assert (card / ".pagepet/state.dat").is_file()
            assert (card / ".pagepet/settings.dat").is_file()
            assert (card / ".pagepet/pet.dat").is_file()
            key("back")
            key("up")
            assert key("ok")[0]["book"] == "/01-demo.epub"
            assert key("ok")[0]["screen"] == "reading-menu"
            state, sections = key("ok")
            assert state["screen"] == "contents"
            save_png(sections, Path("/tmp/pagepet-epub-sections.png"))
            key("down")
            state, reading = key("ok")
            assert (state["screen"], state["chapter"], state["page"]) == ("reading", 1, 0)
            save_png(reading, Path("/tmp/pagepet-epub-location.png"))
            key("restart")
            assert key("back")[0]["chapter"] == 1
            key("ok")
            key("ok")
            assert key("ok")[0]["chapter"] == 1
        finally:
            backend.close()

    with tempfile.TemporaryDirectory(prefix="pagepet-empty-card-") as folder:
        backend = Backend(binary, Path(folder), env=dict(os.environ, PAGEPET_SIM_BATTERY="unknown"))
        try:
            state, _ = backend.ready()
            assert state["screen"] == "home" and state["bookCount"] == 0
            assert not state["batteryKnown"]
            backend.send("battery 0 0")
            state, _ = backend.ready()
            assert state["batteryKnown"] and state["battery"] == 0
            backend.send("ok")
            state, _ = backend.ready()
            assert state["screen"] == "library" and state["libraryCount"] == 0
            backend.send("back")
            backend.ready()
            backend.send("down")
            backend.ready()
            backend.send("ok")
            state, _ = backend.ready()
            assert state["screen"] == "companion"  # empty library is navigable
        finally:
            backend.close()
    test_footnotes(binary)
    test_contents(binary)
    test_pet_calendar(binary)
    test_accessory_unlocks(binary)
    test_nook(binary)
    test_bookmark(binary)
    test_finished_shelf(binary)
    print("Simulator application checks passed: EPUB/TXT, buttons, battery, settings, resume, sleep, SD retry, PagePet calendar, streak, rewards, streak bookmarks and finished books.")


if __name__ == "__main__":
    main()

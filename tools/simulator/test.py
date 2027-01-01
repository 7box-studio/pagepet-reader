#!/usr/bin/env python3
"""End-to-end button tests against the native build of src/main.cpp."""
from pathlib import Path
import binascii
import re
import os
import struct
import subprocess
import sys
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


def test_missing_framebuffer(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-no-display-") as folder:
        card = Path(folder)
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_NO_FRAMEBUFFER="1"))
        try:
            backend.ready()
            for command in ("ok", "ok", "down", "back"):
                backend.send(command)
                state, _ = backend.ready()
                assert state["screen"] == "home" and state["refreshes"] == 0
                assert not (card / ".pagepet").exists()
            backend.send("power")
            assert backend.ready()[0]["sleeping"]
        finally:
            backend.close()


def test_position_writes(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-position-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A page of text. " * 1000, encoding="utf-8")
        record = card / ".pagepet/state.dat"
        backup = record.with_suffix(".dat.bak")
        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            key("ok")
            assert key("ok")["screen"] == "reading"
            initial = record.read_bytes()
            # Detect replacement even if the new file has identical contents.
            os.utime(record, (1000000000, 1000000000))
            stamp = record.stat().st_mtime_ns
            assert key("back")["screen"] == "library"
            assert key("ok")["screen"] == "reading"
            assert key("power")["sleeping"]
            key("power")
            assert key("back")["screen"] == "reading"
            assert record.stat().st_mtime_ns == stamp

            page = key("down")
            assert page["character"] > 0 and record.read_bytes() == initial
            assert key("power")["sleeping"]
            updated = record.read_bytes()
            assert updated != initial
            record.rename(backup)
            key("power")
            assert key("back")["character"] == page["character"]
            assert record.read_bytes() == updated

            # A short write must leave the old position intact and pending changes retryable.
            key("advance")
            key("fail-writes")
            later = key("down")
            assert later["character"] > page["character"] and record.read_bytes() == updated
            assert record.with_suffix(".dat.part").is_file()
            key("allow-writes")
            assert key("power")["sleeping"]
            key("power")
            assert key("back")["character"] == later["character"]

            # A valid v1 TXT record still needs migration on the first resume.
            key("power")
            legacy = struct.pack("<III128s", 0x50505431, 1, later["character"], b"/book.txt")
            checksum = 2166136261
            for byte in legacy:
                checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
            legacy += struct.pack("<I", checksum)
            record.write_bytes(legacy)
            key("power")
            assert key("power")["sleeping"]
            assert record.read_bytes() == legacy
            key("power")
            assert key("back")["character"] == later["character"]
            assert struct.unpack_from("<I", record.read_bytes(), 4)[0] == 2

            # A failed close must remain retryable after leaving the reading screen.
            for go_home in (False, True):
                before = record.read_bytes()
                pending = key("down")
                assert pending["character"] > struct.unpack_from("<I", before, 8)[0]
                key("fail-writes")
                assert key("back")["screen"] == "library"
                if go_home:
                    assert key("back")["screen"] == "home"
                key("allow-writes")
                assert record.read_bytes() == before
                assert key("power")["sleeping"]
                assert struct.unpack_from("<I", record.read_bytes(), 8)[0] == pending["character"]
                key("power")
                assert key("back")["character"] == pending["character"]

            # Removal during close also prevents the library from reopening.
            # On remount, only retry against the same on-card checkpoint.
            for replace_record in (False, True):
                pending = key("down")
                key("card-off")
                assert key("back")["screen"] == "error"
                assert key("ok")["screen"] == "error"
                if replace_record:
                    record.write_bytes(initial)
                key("card-on")
                assert key("ok")["screen"] == "library"
                assert key("power")["sleeping"]
                key("power")
                expected = 0 if replace_record else pending["character"]
                resumed = key("back")
                assert resumed["screen"] == "reading" and resumed["character"] == expected

            # If the first save after switching books fails, the previous
            # book is still the last successful checkpoint on the card.
            (card / "other.txt").write_text("Another book. " * 1000, encoding="utf-8")
            key("back")
            key("down")
            assert key("ok")["book"] == "/other.txt"
            other = key("down")
            assert other["character"] > 0
            key("back")
            key("up")
            key("fail-writes")
            assert key("ok")["book"] == "/book.txt"
            pending = key("down")
            assert pending["character"] > 0
            key("card-off")
            assert key("down")["screen"] == "error"
            key("allow-writes")
            key("card-on")
            resumed = key("ok")
            assert resumed["book"] == "/book.txt" and resumed["character"] == pending["character"]
            key("power")
            key("power")
            key("back")
            key("back")
            key("down")
            restored = key("ok")
            assert restored["book"] == "/other.txt" and restored["character"] == other["character"]
        finally:
            backend.close()


def test_card_change(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-card-change-") as folder:
        card = Path(folder)
        book = card / "book.txt"
        book.write_text("The dragon reads. " * 1500)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            # Retrying before the book returns must not discard the newer page
            # in RAM when the card still has our last successful checkpoint.
            page = press("up ok ok down ok back down ok ok down down")
            assert page["character"] > 0 and page["language"] == 1
            assert press("card-off down")["screen"] == "error"
            moved = book.rename(card / "moved.txt")
            assert press("card-on ok ok")["screen"] == "error"
            moved.rename(book)
            restored = press("ok")
            assert restored["screen"] == "reading" and restored["character"] == page["character"]
            assert press("power power back")["character"] == page["character"]

            # A different card can have a book at the very same path, but
            # no Continue record. Do not import the other card's position.
            assert press("down card-off down")["screen"] == "error"
            data = card / ".pagepet"
            data.rename(card / ".original")
            fresh = press("card-on ok")
            assert fresh["screen"] == "reading" and fresh["page"] == 0
            assert fresh["petPages"] == 0 and fresh["language"] == 0

            # Cancelling the error must also stop any pending writes to an
            # unverified card, including the implicit save on sleep.
            assert press("advance down down card-off down back")["screen"] == "home"
            data.rename(card / ".second")
            data.mkdir()
            assert press("card-on power")["sleeping"]
            assert not list(data.iterdir())
            assert press("power")["selection"] == 1

            # A reset must not silently reinsert the simulated card.
            assert not press("card-off power power")["card"]
            assert not press("restart")["card"]
            assert press("card-on ok ok")["screen"] == "library"
            assert press("ok down")["page"] == 1
            committed = press("power-loss back")
            assert committed["screen"] == "reading" and committed["page"] == 0
        finally:
            backend.close()


def test_page_index_recovery(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-index-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("".join(f"Paragraph {i}. A quiet morning.\n" for i in range(500)))
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, frame = backend.ready()
                return state, frame

            source, reference = press("ok ok down down")
            assert source["page"] == 2 and source["pages"] > 4
            press("back restart")
            record = card / ".pagepet/state.dat"
            saved = record.read_bytes()
            cache, = (card / ".pagepet/cache").glob("*/*.fibp")
            original = cache.read_bytes()
            # FIBP stores (blob offset, character) pairs before the anchors.
            index, count = struct.unpack_from("<II", original, len(original) - 24)
            assert count == source["pages"]

            def check_page(commands):
                state, frame = press(commands)
                assert state["screen"] == "reading" and state["character"] == source["character"]
                assert state["page"] == source["page"]
                assert frame == reference and record.read_bytes() == saved
                assert cache.read_bytes() == original

            for page, invalid in ((count - 1, 0xffffffff), (source["page"], 0)):
                damaged = bytearray(original)
                struct.pack_into("<I", damaged, index + 8 * page + 4, invalid)
                cache.write_bytes(damaged)
                # A failed rebuild must not replace Continue with another page.
                assert press("fail-writes back")[0]["screen"] == "error"
                assert record.read_bytes() == saved
                assert not list(cache.parent.glob("*.part"))
                check_page("allow-writes ok")
                check_page("restart back")
                press("back restart")

            # Both changes leave the index sorted. Moving the saved start
            # forward makes binary search select the intact preceding page.
            for shift in (-1, 1):
                damaged = bytearray(original)
                struct.pack_into("<I", damaged, index + 8 * source["page"] + 4, source["character"] + shift)
                cache.write_bytes(damaged)
                assert press("back")[0]["screen"] == "error"
                assert record.read_bytes() == saved
                check_page("ok")
                check_page("restart back")
                press("back restart")

            # A damaged run count can exhaust the page arena before the
            # decoder reaches the end of the blob. Retry must rebuild it.
            damaged = bytearray(original)
            blob, = struct.unpack_from("<I", original, index + 8 * source["page"])
            struct.pack_into("<H", damaged, blob + 4, 0xffff)
            cache.write_bytes(damaged)
            assert press("back")[0]["screen"] == "error"
            assert record.read_bytes() == saved
            check_page("ok")
            check_page("restart back")
            press("back restart")

            # A plausible but wrong next offset still disagrees with the page blob.
            damaged = bytearray(original)
            entry = index + 8 * (source["page"] + 1) + 4
            struct.pack_into("<I", damaged, entry, struct.unpack_from("<I", original, entry)[0] + 1)
            cache.write_bytes(damaged)
            assert press("back down")[0]["screen"] == "error"
            assert not cache.exists()
            check_page("ok")
            check_page("restart back")
        finally:
            backend.close()


def test_interrupted_recovery(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-recovery-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A page of text. " * 1000, encoding="utf-8")
        seed_pet(card, 251)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            # Save a non-default language, page and companion journal.
            assert press("up ok ok down ok back down ok ok")["screen"] == "reading"
            page = press("down")["character"]
            assert page > 0 and press("power")["sleeping"]
            position = card / ".pagepet/state.dat"
            backup = position.with_suffix(".dat.bak")
            records = (position, card / ".pagepet/settings.dat", card / ".pagepet/pet.dat")
            originals = {record: record.read_bytes() for record in records}
            for record, data in originals.items():
                record.with_suffix(".dat.bak").write_bytes(data)
                record.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
            state = press("power")
            assert state["language"] == 1 and state["petPages"] == 251
            assert press("fail-part-rename back")["character"] == page
            assert backup.read_bytes() == originals[position]
            assert press("advance down back back")["petPages"] == 252
            assert press("up ok ok down ok")["screen"] == "language"
            for record, data in originals.items():
                assert record.with_suffix(".dat.part").is_file()
                assert record.with_suffix(".dat.bak").read_bytes() == data

            # Wake from the last complete records, ignoring the uncommitted files.
            assert press("power")["sleeping"]
            state = press("power")
            assert state["language"] == 1 and state["petPages"] == 251
            assert press("back")["character"] == page
            assert position.read_bytes() == originals[position] and not backup.exists()

            # A good primary takes precedence over a stale backup on rollback.
            backup.write_bytes(b"stale")
            later = press("fail-part-rename advance down")["character"]
            assert later > page and position.read_bytes() == originals[position]
            assert press("allow-part-rename power")["sleeping"]
            assert press("power back")["character"] == later

            # An unreadable primary is not proof of corruption. Leave both
            # entries alone until the storage problem is resolved.
            position.rename(backup)
            position.mkdir()
            current = backup.read_bytes()
            last = press("advance down")["character"]
            assert last > later and position.is_dir() and backup.read_bytes() == current
            position.rmdir()
            assert press("power power back")["character"] == last

            # Repeat the failure for a per-book save during a warm switch.
            (card / "other.txt").write_text("Another book.")
            assert press("back down ok")["book"] == "/other.txt"
            archive, = (card / ".pagepet/positions").glob("*.dat")
            archived = archive.read_bytes()
            archive_backup = archive.with_suffix(".dat.bak")
            archive.rename(archive_backup)
            archive.write_bytes(b"truncated")
            assert press("back up ok")["character"] == last
            newest = press("down")["character"]
            assert newest > last
            assert press("back down fail-part-rename ok")["book"] == "/other.txt"
            assert archive_backup.read_bytes() == archived
            assert press("allow-part-rename power power back")["book"] == "/other.txt"
            assert press("back up ok")["character"] == newest
        finally:
            backend.close()


def test_settings_read_errors(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-settings-read-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long chapter about a dragon. " * 1500)
        settings = card / ".pagepet/settings.dat"
        backup = settings.with_suffix(".dat.bak")
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def style(state):
                return state["language"], state["textSize"], state["typeface"]

            # The backup has an older font. A failed read on remount must
            # leave the current font in use and both records untouched.
            assert style(press("up ok ok down ok")) == (1, 1, 0)
            old = settings.read_bytes()
            assert style(press("down ok up ok ok down down down ok")) == (1, 0, 1)
            current = settings.read_bytes()
            backup.write_bytes(old)
            page = press("back down ok ok down down")
            assert page["character"] > 0
            assert press("card-off down")["screen"] == "error"
            backend.send("fail-read .pagepet/settings.dat")
            backend.ready()
            resumed = press("card-on ok")
            assert resumed["screen"] == "reading" and style(resumed) == (1, 0, 1)
            assert resumed["character"] == page["character"]
            assert press("ok down ok back")["screen"] == "reading"
            assert press("back back up ok ok down ok")["screen"] == "device-settings"
            assert settings.read_bytes() == current and backup.read_bytes() == old
            assert not settings.with_suffix(".dat.part").exists()
            assert press("back")["screen"] == "home"
            assert press("ok allow-reads ok")["screen"] == "device-settings"
            assert style(press("ok down ok")) == (0, 0, 1)

            # Boot with only an inaccessible backup. Reading still works.
            # Retry in the book must restore the stored layout without
            # changing the settings file or giving credit for a page turn.
            press("power")
            settings.rename(backup)
            saved = backup.read_bytes()
            parked = backup.with_suffix(".saved")
            backup.rename(parked)
            backup.mkdir()
            before = press("power back advance down")
            assert before["screen"] == "reading" and style(before) == (0, 1, 0)
            paused = press("ok ok")
            assert paused["screen"] == "settings"
            backup.rmdir()
            parked.rename(backup)
            recovered = press("ok")
            assert recovered["screen"] == "settings" and style(recovered) == (0, 0, 1)
            assert recovered["refreshes"] == paused["refreshes"] + 1
            assert recovered["character"] == before["character"]
            reading = press("back")
            assert reading["screen"] == "reading" and reading["pages"] == page["pages"]
            assert 0 < reading["character"] <= before["character"]
            assert reading["petPages"] == before["petPages"]
            assert not settings.exists() and backup.read_bytes() == saved
            assert press("power power back")["character"] == reading["character"]

            # Reopening the book also retries settings without visiting the menu.
            assert press("card-off back")["screen"] == "error"
            backup.rename(settings)
            settings.write_bytes(old)
            backend.send("fail-size .pagepet/settings.dat")
            backend.ready()
            library = press("card-on ok")
            assert library["screen"] == "library" and style(library) == (0, 0, 1)
            reopened = press("allow-size ok")
            assert reopened["screen"] == "reading" and style(reopened) == (1, 1, 0)
            assert settings.read_bytes() == old
        finally:
            backend.close()


def test_position_read_errors(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-position-read-") as folder:
        card = Path(folder)
        for name in ("a", "b"):
            (card / f"{name}.txt").write_text(f"Book {name}. " * 2000, encoding="utf-8")
        record = card / ".pagepet/state.dat"
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def fail_read(path):
                backend.send(f"fail-read {path.relative_to(card)}")
                backend.ready()

            # An older backup must not replace an unreadable primary on Retry.
            press("ok ok")
            first = record.read_bytes()
            saved_page = press("down")["character"]
            press("back ok")
            checkpoint = record.read_bytes()
            backup = record.with_suffix(".dat.bak")
            backup.write_bytes(first)
            pending = press("down")["character"]
            assert pending > saved_page > 0
            assert press("card-off down")["screen"] == "error"
            fail_read(record)
            failed = press("card-on ok ok")
            assert failed["screen"] == "error" and "position" in failed["error"]
            assert record.read_bytes() == checkpoint and backup.read_bytes() == first
            assert press("allow-reads ok")["character"] == pending

            # At boot, an inaccessible Continue record leaves Home on Retry.
            # Only the backup is readable until the obstruction is removed.
            assert press("power")["sleeping"]
            record.rename(backup)
            record.mkdir()
            assert press("power ok back")["screen"] == "home"
            record.rmdir()
            assert press("ok")["selection"] == 0
            assert press("back")["character"] == pending
            assert record.is_file() and not backup.exists()

            # An unreadable archive must not start the selected book at page one.
            assert press("back down ok")["book"] == "/b.txt"
            other = press("down")["character"]
            press("back up")
            current = record.read_bytes()
            archive, = (card / ".pagepet/positions").glob("*.dat")
            archived = archive.read_bytes()
            for path in (archive, archive.with_suffix(".dat.bak")):
                if path != archive:
                    archive.rename(path)
                fail_read(path)
                failed = press("ok")
                assert failed["screen"] == "error" and "position" in failed["error"]
                assert press("ok")["screen"] == "error"
                assert record.read_bytes() == current and path.read_bytes() == archived
                if path == archive:
                    assert press("back back")["character"] == other
                    press("back up")
            resumed = press("allow-reads ok")
            assert resumed["book"] == "/a.txt" and resumed["character"] == pending
        finally:
            backend.close()


def test_position_archive_retry(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-archive-") as folder:
        card = Path(folder)
        for name in ("a", "b", "c"):
            (card / f"{name}.txt").write_text(f"Book {name}. " * 2000, encoding="utf-8")
        record = card / ".pagepet/state.dat"
        positions = card / ".pagepet/positions"
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def check_book(state, name, character):
                assert state["screen"] == "reading" and state["book"] == f"/{name}.txt"
                assert state["character"] == character

            check_book(press("ok ok"), "a", 0)
            a = press("down")["character"]
            press("back")
            checkpoint = record.read_bytes()
            # Only per-book saves fail. Continue and the book caches remain writable.
            positions.touch()
            check_book(press("down ok"), "b", 0)
            assert record.read_bytes() == checkpoint
            b = press("down down")["character"]
            assert b > a > 0
            press("back")
            assert record.read_bytes() == checkpoint

            # Both books can be reopened while their positions are held in RAM.
            check_book(press("up ok"), "a", a)
            check_book(press("back down ok"), "b", b)
            failed = press("back down ok")
            assert failed["screen"] == "error" and "position" in failed["error"]
            assert press("ok")["screen"] == "error"
            assert press("back")["screen"] == "home"
            check_book(press("back"), "b", b)
            assert press("back down ok")["screen"] == "error"
            assert record.read_bytes() == checkpoint
            positions.unlink()
            check_book(press("ok"), "c", 0)
            assert press("power")["sleeping"]
            check_book(press("power back"), "c", 0)
            for name, character in (("b", b), ("a", a)):
                check_book(press("back up ok"), name, character)

            # A failed close leaves a newer position than either file on SD.
            # Sleep from Library must commit both books in the correct order.
            newer_a = press("fail-writes down")["character"]
            assert newer_a > a
            check_book(press("back down ok"), "b", b)
            newer_b = press("down")["character"]
            assert newer_b > b
            assert press("back allow-writes power")["sleeping"]
            check_book(press("power back"), "b", newer_b)
            check_book(press("back up ok"), "a", newer_a)

            # Even the first Continue write can fail on a card with warm caches.
            # Retry must not discard both in-memory positions in that case.
            press("power")
            record.unlink()
            first = press("power fail-writes ok ok down")["character"]
            second = press("back down ok down")["character"]
            assert press("back down ok")["screen"] == "error"
            assert press("ok")["screen"] == "error"
            assert press("allow-writes ok")["book"] == "/c.txt"
            for name, character in (("b", second), ("a", first)):
                check_book(press("back up ok"), name, character)
        finally:
            backend.close()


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


def test_notes_at_book_edges(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-edge-notes-") as folder:
        card = Path(folder)
        with ZipFile(card / "edges.epub", "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr("mimetype", "application/epub+zip", compress_type=ZIP_STORED)
            archive.writestr("META-INF/container.xml",
                             '<container><rootfiles><rootfile full-path="book.opf"/></rootfiles></container>')
            archive.writestr("book.opf", '<package version="3.0"><metadata/><manifest>'
                             '<item id="front" href="front.xhtml" media-type="application/xhtml+xml"/>'
                             '<item id="text" href="text.xhtml" media-type="application/xhtml+xml"/>'
                             '<item id="end" href="end.xhtml" media-type="application/xhtml+xml"/>'
                             '</manifest><spine><itemref idref="front"/><itemref idref="text"/>'
                             '<itemref idref="end"/></spine></package>')
            for name in ("front", "end"):
                archive.writestr(f"{name}.xhtml", "<html><body/></html>")
            archive.writestr("text.xhtml", '<html><body><p>Text <a href="#note"><sup>1</sup></a></p>'
                             '<p id="note">Footnote.</p></body></html>')
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            source = press("ok ok")
            assert source["chapter"] == 1 and source["pages"] == 1
            # Cache the empty last chapter, then resume straight into the text.
            assert press("down power power back")["screen"] == "reading"
            for direction in ("up", "down"):
                before = press("advance")
                edge = press(f"{direction} {direction}")
                for field in ("chapter", "character", "page", "refreshes", "sourceReads",
                              "builds", "petPages", "progressPage"):
                    assert edge[field] == before[field], field
                assert press("ok ok")["screen"] == "note"
                assert press("card-off back")["screen"] == "error"
                assert press("ok")["screen"] == "error"
                restored = press("card-on ok")
                assert restored["screen"] == "reading" and restored["chapter"] == 1
                assert restored["character"] == source["character"] and restored["petPages"] == 0
        finally:
            backend.close()


def install_navigation_book(card):
    bundle = card / "benchmark.zip"
    generator = Path(__file__).resolve().parents[1] / "make_x3_benchmark_card.py"
    subprocess.run([sys.executable, str(generator), str(bundle)], check=True)
    with ZipFile(bundle) as archive:
        name = "07-contents-and-notes.epub"
        (card / name).write_bytes(archive.read("Books/Проверка X3/" + name))


def test_epub_cache_failures(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-epub-cache-") as folder:
        card = Path(folder)
        install_navigation_book(card)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            source = press("ok ok")
            assert source["chapter"] == 1 and source["page"] == 0
            assert press("ok ok")["screen"] == "note"
            press("back power power")
            record = card / ".pagepet/state.dat"
            saved = record.read_bytes()
            cache, = (card / ".pagepet/cache").iterdir()
            chapter, = cache.glob("s0001-*.fibp")
            note, = cache.glob("n*.fibp")

            # Bad anchor positions used to jump silently to the last page.
            for path, commands in ((note, "ok ok"), (chapter, "ok down down ok down ok")):
                original = path.read_bytes()
                damaged = bytearray(original)
                anchors, count = struct.unpack_from("<II", original, len(original) - 16)
                assert count > 0
                for index in range(count):
                    struct.pack_into("<I", damaged, anchors + 8 * index + 4, 0xffffffff)
                path.write_bytes(damaged)
                assert press("back")["screen"] == "reading"
                failed = press(commands)
                assert failed["screen"] == "error", (path.name, failed["screen"], failed["character"])
                assert not path.exists() and record.read_bytes() == saved
                restored = press("ok")
                assert restored["screen"] == "reading" and restored["character"] == source["character"]
                assert restored["petPages"] == source["petPages"]
                jumped = press(commands)
                assert jumped["screen"] == ("note" if path == note else "reading")
                assert path.read_bytes() == original
                if path == note:
                    press("back power power")
                else:
                    assert 0 < jumped["character"] < 0xffffffff
                    resumed = press("power-loss back")
                    assert resumed["screen"] == "reading"
                    for field in ("chapter", "page", "character"):
                        assert resumed[field] == jumped[field]

            # An I/O failure during a warm open should leave the cache alone.
            press("power power")
            for path in (chapter, cache / "catalog.fibc"):
                for fail, allow in (("fail-size", "allow-size"), ("fail-read", "allow-reads")):
                    os.utime(path, (1000000000, 1000000000))
                    stamp = path.stat().st_mtime_ns
                    backend.send(f"{fail} {path.relative_to(card)}")
                    backend.ready()
                    failed = press("back")
                    assert failed["screen"] == "error" and failed["builds"] == 0
                    restored = press(f"{allow} ok")
                    assert restored["screen"] == "reading" and restored["builds"] == 0
                    assert path.stat().st_mtime_ns == stamp
                    press("power power")

            # A table outside the catalog file is corruption, not a transient
            # SD read error. Rebuild it once instead of looping on Retry.
            catalog = cache / "catalog.fibc"
            original = catalog.read_bytes()
            damaged = bytearray(original)
            assert damaged[-4:] == b"FIBC"
            struct.pack_into("<I", damaged, len(damaged) - 84 + 11 * 4, len(damaged) + 1)  # spineRecordsOff
            catalog.write_bytes(damaged)
            rebuilt = press("back")
            assert rebuilt["screen"] == "reading" and rebuilt["builds"] == 1
            assert catalog.read_bytes() == original
        finally:
            backend.close()


def test_reflow_near_chapter_end(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-reflow-") as folder:
        card = Path(folder)
        install_navigation_book(card)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, frame = backend.ready()
                return state, frame

            first, _ = press("ok ok")
            assert first["chapter"] == 1 and first["pages"] > 1
            # Cross the empty spine item in both directions to land on the
            # final page without assuming how many paragraphs fit per page.
            following, _ = press("down " * first["pages"])
            assert following["chapter"] == 3
            source, _ = press("up")
            assert source["page"] == source["pages"] - 1 and source["character"] > 0
            assert press("ok down down ok")[0]["screen"] == "settings"
            before = set(card.glob(".pagepet/cache/*/*.fibp"))
            changed, reference = press("down down down ok")
            cache, = set(card.glob(".pagepet/cache/*/*.fibp")) - before
            assert changed["screen"] == "reading" and changed["typeface"] == 2
            assert changed["chapter"] == 1 and changed["character"] == source["character"]
            # The character is now inside a different page, not at its start.
            assert changed["page"] != source["page"]

            def check_return(commands):
                restored, frame = press(commands)
                for field in ("screen", "chapter", "character", "page", "typeface", "petPages", "petXP"):
                    assert restored[field] == changed[field], field
                assert frame == reference

            check_return("power power back")
            note, _ = press("ok ok")
            assert note["screen"] == "note" and note["pages"] > 1
            assert press("advance down")[0]["page"] == note["page"] + 1
            check_return("back")
            assert press("ok ok")[0]["screen"] == "note"
            check_return("restart back")

            # A neighbor that exceeds the decode budget must not block
            # resume inside this page. Retry repairs it on the actual turn.
            press("restart")
            original = cache.read_bytes()
            index, = struct.unpack_from("<I", original, len(original) - 24)
            blob, = struct.unpack_from("<I", original, index + 8 * (changed["page"] + 1))
            damaged = bytearray(original)
            struct.pack_into("<H", damaged, blob + 4, 0xffff)
            cache.write_bytes(damaged)
            check_return("back")
            assert cache.read_bytes() == damaged
            assert press("down")[0]["screen"] == "error"
            check_return("ok")
            assert cache.read_bytes() == original

            # Page turns expose the actual boundaries of the reflowed page.
            following, _ = press("down")
            start, frame = press("up")
            assert following["chapter"] == start["chapter"] == changed["chapter"]
            assert start["character"] < source["character"] < following["character"]
            assert frame == reference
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

        # Both pipe readers have finished. The missing target must not produce
        # a jump measurement, and menu redraws must not count as page turns.
        actions = []
        while not backend.logs.empty():
            line = backend.logs.get_nowait()
            if not line.startswith("[reader] chapter "):
                continue
            timing = re.search(r"render=(\d+)ms .* action=(\w+) total=(\d+)ms$", line)
            assert timing, line
            render, action, total = timing.groups()
            assert int(total) >= int(render), line
            actions.append(action)
        assert actions == ["open", "render", "contents", "next", "next", "previous", "previous",
                           "resume", "reflow", "reflow", "resume", "contents", "contents", "open", "open"], actions


def test_clock_readback(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-clock-") as folder:
        backend = Backend(binary, Path(folder), env=dict(os.environ, PAGEPET_SIM_CLOCK="2028-02-29T15:30"))
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, frame = backend.ready()
                return state, frame

            assert press("up ok up ok")[0]["screen"] == "pet-clock"
            # Change only the minute. A matching date is not enough to
            # confirm the edit, and a failed readback must preserve the draft.
            _, preview = press("ok ok ok ok up")
            failed, warning = press("ignore-clock-writes ok")
            assert failed["screen"] == "pet-clock" and warning != preview
            assert press("allow-clock-writes ok")[0]["screen"] == "device-settings"
            assert press("ok ok ok ok ok")[1] == preview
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
            assert state["petUnlocked"] == state["petFresh"] == 0
            assert key("down")[0]["petPreview"] == 1
            assert key("ok")[0]["screen"] == "accessories"
            key("back")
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
            assert (state["petAccessory"], state["petStreak"], state["petHistory"]) == (0, 2, "3")
            assert state["petOutfit"] == 0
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
            assert (state["petAccessory"], state["petStreak"], state["petHistory"]) == (0, 1, "13")
            assert state["petDailyGoal"] == 3
            assert state["petBestStreak"] == 2
            backup = record.with_suffix(".dat.bak")
            latest_journal = backup.read_bytes()
            for size, goal in [(90, 3), (62, 3), (58, 3), (50, 5)]:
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


def seed_pet(card, pages, *, legacy=False, seen=0, outfit=0, best=0):
    # The 94-byte journal predates the 250-page wardrobe. The current format
    # includes a separate word for old rewards, even when none were earned.
    raw = struct.pack("<2sBBIIIIiiHHHBB", b"CP", 1, 0, pages * 10, pages, 0, 0, -1, -1, 0, 0, 0, 7, 0)
    raw += struct.pack("<H", binascii.crc_hqx(raw, 0xffff))
    raw += struct.pack("<13I", 0, 0, 0x80000000 | outfit, 5 | (5 << 16), 0, best, 0, 0, 0, seen, 0, 0, 0)
    if not legacy:
        raw += struct.pack("<I", 0)
    checksum = 2166136261
    for byte in raw:
        checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
    record = card / ".pagepet/pet.dat"
    record.parent.mkdir(exist_ok=True)
    record.write_bytes(raw + struct.pack("<I", checksum))


def test_pet_progress(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-level-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A story about a dragon.\n" * 500)
        journal = card / ".pagepet/pet.dat"

        def press(sequence):
            for command in sequence.split():
                backend.send(command)
                state, frame = backend.ready()
            return state, frame

        def bar(frame):
            _, _, rows = gray_frame(frame)
            return rows[414][42:486]

        # The first level takes 280 XP. At the cap, the bar stays full.
        for pages, filled in ((0, 0), (14, 222), (27, 428), (28, 0), (10000, 444)):
            seed_pet(card, pages)
            original = journal.read_bytes()
            backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="unset"))
            try:
                backend.ready()
                state, frame = press("down ok")
                assert state["screen"] == "companion" and state["petXP"] == pages * 10
                assert bar(frame) == bytes(filled) + b"\xff" * (444 - filled)
                assert press("down up")[1] == frame
                assert journal.read_bytes() == original
            finally:
                backend.close()

        # The fifth page earns a streak bonus and carries 1 XP into level 2.
        seed_pet(card, 23)
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="2028-03-06T12:00"))
        try:
            backend.ready()
            state, met = press("ok ok " + "advance down " * 5 + "back back down ok")
            assert state["petXP"] == 281 and state["petDayPages"] == 5
            assert bar(met).count(0) == 1
            _, calendar = press("ok")
            state, extra = press("back back back advance down back back ok")
            assert state["screen"] == "companion" and state["petDayPages"] == 6
            assert state["petXP"] == 292 and bar(extra).count(0) == 15
            # Both labels must change even though the goal was already met.
            assert gray_frame(met)[2][340:370] != gray_frame(extra)[2][340:370]
            _, updated = press("ok")
            assert gray_frame(calendar)[2][580:610] != gray_frame(updated)[2][580:610]
            assert press("power power down down ok ok")[1] == updated
        finally:
            backend.close()


def test_pet_card_retry(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-pet-retry-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long story about a dragon. " * 1500)
        seed_pet(card, 245)
        journal = card / ".pagepet/pet.dat"
        original = journal.read_bytes()
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="2028-04-05T12:00"))
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def progress(state):
                return tuple(state[field] for field in (
                    "petPages", "petXP", "petDayPages", "petStreak", "petBestStreak",
                    "petHistory", "petBookmark", "petUnlocked", "petFresh"))

            # A single page earns a reward and completes the day just as writes fail.
            assert press("ok ok")["screen"] == "reading"
            for _ in range(4):
                press("advance down")
            earned = press("fail-writes advance down")
            assert progress(earned) == (250, 2501, 5, 1, 1, "1", 1, 1, 1)
            assert journal.read_bytes() == original
            assert press("card-off back ok ok")["screen"] == "error"
            recovered = press("card-on ok")
            assert recovered["screen"] == "library" and progress(recovered) == progress(earned)
            assert journal.read_bytes() == original
            assert progress(press("allow-writes power power")) == progress(earned)

            # A matching backup is also a valid checkpoint. Retry the pending
            # save immediately, without counting the restored page again.
            pending = press("back advance down")
            assert pending["petPages"] == 251
            assert press("card-off down")["screen"] == "error"
            journal.rename(journal.with_suffix(".dat.bak"))
            restored = press("card-on ok")
            assert restored["screen"] == "reading" and progress(restored) == progress(pending)
            assert struct.unpack_from("<I", journal.read_bytes(), 8)[0] == 251
            assert press("down")["petPages"] == 251
            assert press("advance down card-off down")["screen"] == "error"
            assert press("card-on ok")["petPages"] == 252
            assert struct.unpack_from("<I", journal.read_bytes(), 8)[0] == 252

            # A changed journal wins even when the book and Continue record match.
            assert press("advance down")["petPages"] == 253
            assert press("card-off back")["screen"] == "error"
            seed_pet(card, 730, best=14)
            replacement = journal.read_bytes()
            other = press("card-on ok")
            assert other["petPages"] == 730 and other["petBestStreak"] == 14
            assert journal.read_bytes() == replacement

            # An empty replacement card must not inherit a pending journal.
            assert press("ok advance down")["petPages"] == 731
            assert press("card-off back")["screen"] == "error"
            journal.parent.rename(card / ".old")
            empty = press("card-on ok")
            assert empty["screen"] == "library" and empty["petPages"] == 0
            assert not journal.exists()
        finally:
            backend.close()


def test_pet_read_errors(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-journal-read-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long story about a dragon. " * 1500)
        journal = card / ".pagepet/pet.dat"
        backup = journal.with_suffix(".dat.bak")
        seed_pet(card, 10)
        journal.rename(backup)
        old = backup.read_bytes()
        seed_pet(card, 249, best=7)
        original = journal.read_bytes()
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def fail_read(path):
                backend.send(f"fail-read {path.relative_to(card)}")
                backend.ready()

            # A stale backup must not replace a pending reward on remount.
            earned = press("ok ok advance down")
            assert earned["petPages"] == 250 and earned["petFresh"] == 1
            assert press("card-off down")["screen"] == "error"
            fail_read(journal)
            retry = press("card-on ok")
            assert retry["screen"] == "reading" and retry["petPages"] == 250
            later = press("advance down")
            assert later["character"] > earned["character"] and later["petPages"] == 250
            assert press("back back")["screen"] == "home"
            assert journal.read_bytes() == original and backup.read_bytes() == old
            position = card / ".pagepet/state.dat"
            assert struct.unpack_from("<I", position.read_bytes(), 8)[0] == later["character"]

            # Retry from PagePet without resetting the device or crediting skipped turns.
            paused = press("down down ok")
            assert paused["screen"] == "companion" and not paused["petReady"]
            assert not press("ok")["petReady"]
            assert press("back")["screen"] == "home"
            assert not press("ok")["petReady"]
            restored = press("allow-reads ok")
            assert restored["screen"] == "companion" and restored["petReady"]
            assert restored["petPages"] == 250 and restored["petBestStreak"] == 7
            assert struct.unpack_from("<I", journal.read_bytes(), 8)[0] == 250
            assert not backup.exists()
            assert press("back back")["character"] == later["character"]

            # The only remaining copy can also be temporarily unreadable.
            assert press("advance down card-off back")["screen"] == "error"
            journal.rename(backup)
            saved = backup.read_bytes()
            fail_read(backup)
            assert press("card-on ok")["screen"] == "library"
            assert press("ok advance down back")["petPages"] == 251
            assert not journal.exists() and backup.read_bytes() == saved
            assert press("allow-reads power power")["petPages"] == 251

            # On a cold boot, leave the obstructed journal and backup alone.
            press("power")
            journal.rename(backup)
            journal.mkdir()
            assert not press("power")["petReady"]
            assert press("back advance down")["screen"] == "reading"
            assert press("power")["sleeping"]
            assert journal.is_dir() and backup.is_file()
            journal.rmdir()
            assert press("power")["petPages"] == 251

            # A different journal may appear while the pending reward is frozen.
            assert press("back advance down")["petPages"] == 252
            assert press("card-off back")["screen"] == "error"
            fail_read(backup)
            assert not press("card-on ok back down down ok")["petReady"]
            seed_pet(card, 810, best=21)
            replacement = journal.read_bytes()
            changed = press("allow-reads ok")
            assert changed["petReady"] and changed["petPages"] == 810
            assert changed["petBestStreak"] == 21 and journal.read_bytes() == replacement
        finally:
            backend.close()


def test_accessory_unlocks(binary):
    order = [0, 1, 12, 4, 3, 9, 2, 13, 7, 5, 10, 6, 8, 11, 14]
    seen = 0
    for rank, item in enumerate(order[1:], 1):
        with tempfile.TemporaryDirectory(prefix="pagepet-unlocks-") as folder:
            card = Path(folder)
            (card / "book.txt").write_text("A little dragon.\n" * 200)
            seed_pet(card, rank * 250 - 1, seen=seen, best=7)
            backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="unset"))
            try:
                def key(command):
                    backend.send(command)
                    return backend.ready()[0]

                state, _ = backend.ready()
                assert (state["petUnlocked"], state["petNextReward"], state["petFresh"]) == (rank - 1, item, 0)
                key("ok")
                key("ok")
                key("advance")
                state = key("down")
                assert (state["petPages"], state["petUnlocked"], state["petFresh"]) == (rank * 250, rank, item)
                assert state["petNextReward"] == order[(rank + 1) % len(order)]
                key("back")
                key("back")
                key("down")
                assert key("ok")["screen"] == "companion"
                key("down")
                preview = key("ok")
                assert preview["petPreview"] == item and preview["petOutfit"] == 0
                assert key("ok")["petOutfit"] == 1 << item
                restored = key("restart")
                assert restored["petOutfit"] == 1 << item and restored["petFresh"] == 0
                assert restored["petUnlocked"] == rank
                seen |= 1 << item
            finally:
                backend.close()


def test_outfit(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-outfit-") as folder:
        card = Path(folder)
        seed_pet(card, 3500, seen=0x7ffe)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()[0]

            def wear(item):
                state = key("ok")
                assert state["screen"] == "accessories"
                for _ in range(15):
                    if state["petPreview"] == item:
                        break
                    state = key("down")
                assert state["petPreview"] == item
                return key("ok")["petOutfit"]

            key("down")
            key("ok")
            key("down")
            outfit = 0
            for item in (12, 3, 13, 14):
                outfit |= 1 << item
                assert wear(item) == outfit
            assert key("restart")["petOutfit"] == outfit
            key("down")
            key("ok")
            key("down")
            assert wear(13) == outfit ^ (1 << 13)
            assert wear(0) == 0
            assert key("restart")["petOutfit"] == 0
        finally:
            backend.close()


def test_old_wardrobe(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-upgrade-") as folder:
        card = Path(folder)
        outfit = (1 << 3) | (1 << 4) | (1 << 9) | (1 << 10)
        seed_pet(card, 65, legacy=True, outfit=outfit, best=3, seen=0x7fe)
        backend = Backend(binary, card)
        try:
            def key(command):
                backend.send(command)
                return backend.ready()[0]

            state, _ = backend.ready()
            assert state["petOutfit"] == outfit and state["petUnlocked"] == 8
            assert state["petNextReward"] == 12 and state["petFresh"] == 11
            key("down")
            key("ok")
            key("down")
            assert key("ok")["petPreview"] == 11  # Unworn crown earned by level.
            assert key("down")["petPreview"] == 14
            assert key("ok")["screen"] == "accessories"  # New hat is still locked.
            assert key("up")["petOutfit"] == outfit
            new_outfit = (outfit ^ (1 << 4)) | (1 << 11)
            assert key("ok")["petOutfit"] == new_outfit
            assert (card / ".pagepet/pet.dat").stat().st_size == 98
            state = key("restart")
            assert state["petOutfit"] == new_outfit and state["petUnlocked"] == 8
            assert state["petFresh"] == 0 and state["petNextReward"] == 12
        finally:
            backend.close()


def test_nook(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-nook-") as folder:
        card = Path(folder)

        def scene(pages, legacy=False):
            seed_pet(card, pages, legacy=legacy, seen=0x7ffe)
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
                return (b"".join(row[35:154] for row in rows[80:315]),
                        b"".join(row[370:490] for row in rows[80:315]))
            finally:
                backend.close()

        scenes = {p: scene(p) for p in (299, 300, 599, 600, 899, 900)}
        assert scenes[299][0] != scenes[300][0] and scenes[299][1] == scenes[300][1]
        assert scenes[300] == scenes[599] and scenes[600] == scenes[899]
        assert scenes[599][1] != scenes[600][1] and scenes[899][1] != scenes[900][1]
        assert scenes[300][0] == scenes[900][0]
        for old, current in [(150, 300), (300, 600), (500, 900)]:
            assert scene(old, legacy=True) == scenes[current]


def test_reactions(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-reactions-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("Another little dragon.\n" * 200)
        seed_pet(card, 4, legacy=True)
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="2028-02-27T12:00"))
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()

            def pose(timestamp):
                key("clock " + timestamp)
                key("down")
                return active_sprite(key("up")[1])

            for command in ("ok", "ok", "advance", "down", "back", "back", "down", "ok"):
                state, frame = key(command)
            assert state["screen"] == "companion" and state["petPages"] == 5
            day = active_sprite(frame)
            assert day != idle_sprite()
            assert pose("2028-02-27T21:59") == day
            night = pose("2028-02-27T22:00")
            assert night != day and pose("2028-02-27T04:59") == night
            assert pose("2028-02-27T05:00") == day
            assert pose("2028-02-28T12:00") == idle_sprite()
            assert pose("2028-02-29T12:00") not in (day, night, idle_sprite())
            # After migration page five must not trigger the old lantern rule.
            assert key("restart")[0]["petUnlocked"] == 0
        finally:
            backend.close()


def test_achievements(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-achievements-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long story about a dragon.\n" * 4000)
        backend = Backend(binary, card, env=dict(os.environ, PAGEPET_SIM_CLOCK="unset"))
        try:
            backend.ready()

            def key(command):
                backend.send(command)
                return backend.ready()

            def press(sequence):
                for command in sequence.split():
                    state, frame = key(command)
                return state, frame

            def visit(home):
                assert home["screen"] == "home"
                return press("down " * ((2 - home["selection"]) % 4) + "ok down down ok")

            state, unset = press("down ok down down ok")
            assert state["screen"] == "achievements" and state["petAchievements"] == 0
            assert key("ok")[0]["screen"] == "pet-clock"
            assert key("back")[1] == unset
            state, configured = press("ok ok ok ok ok ok")
            assert state["screen"] == "achievements" and configured != unset
            assert key("ok")[0]["refreshes"] == state["refreshes"]
            assert press("back ok")[1] == configured  # Keep focus on Achievements.
            assert press("back back up ok ok")[0]["screen"] == "reading"

            key("clock 2028-03-03T21:59")  # Friday
            assert press("advance down")[0]["petAchievements"] == 0
            key("clock 2028-03-03T22:00")
            assert key("down")[0]["petAchievements"] == 0  # Too fast.
            assert press("advance down")[0]["petAchievements"] == 1
            key("clock 2028-03-04T12:00")  # Saturday
            assert press("advance down")[0]["petAchievements"] == 5
            state, partial = visit(press("back back")[0])
            assert state["screen"] == "achievements" and state["petSessionPages"] == 3
            assert state["petAchievements"] == 5 and partial != configured
            state, no_clock = key("clock unset")
            assert no_clock == partial  # Both clock-based awards are permanent.
            assert key("ok")[0]["refreshes"] == state["refreshes"]

            # A new session starts at zero. The marathon also works without a clock.
            assert press("back back back")[0]["petSessionPages"] == 0
            state, _ = press("advance down " * 99)
            assert state["petSessionPages"] == 99 and state["petAchievements"] == 5
            # Changing the font size keeps the session but starts a new page timer.
            reflow, _ = press("advance ok up ok")
            assert reflow["screen"] == "reading" and reflow["textSize"] != state["textSize"]
            assert reflow["petSessionPages"] == 99 and reflow["petXP"] == state["petXP"]
            assert key("down")[0]["petSessionPages"] == 99
            assert press("advance down")[0]["petAchievements"] == 7
            state, complete = visit(press("back back")[0])
            assert state["screen"] == "achievements" and complete != partial
            _, _, rows = gray_frame(complete)
            for y in (215, 405, 595):
                assert rows[y + 13][161] == 0  # Checkmark inside each box.
            journal = card / ".pagepet/pet.dat"
            record = journal.read_bytes()
            assert len(record) == 98
            assert visit(press("power power")[0])[1] == complete
            assert journal.read_bytes() == record
            journal.write_bytes(record[:38])  # Original PagePet record, before reader extensions.
            state, frame = visit(key("restart")[0])
            assert state["petAchievements"] == 7 and frame == complete
        finally:
            backend.close()


def test_bookmark(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-bookmark-") as folder:
        card = Path(folder)
        (card / "book.txt").write_text("A long story about a dragon.\n" * 5000, encoding="utf-8")
        seed_pet(card, 215)  # Seven daily goals bring the reader to the first reward.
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
            # An inaccessible shelf is not an empty one. Keep the journal intact
            # while browsing or trying to add the last book again.
            journal = card / ".pagepet/pet.dat"
            saved = journal.read_bytes()
            contents = path.read_bytes()
            key("back")
            other = path.with_suffix(".saved")
            path.rename(other)
            path.mkdir()
            assert key("ok")["petBooks"] == 7
            assert key("ok")["shelfConfirm"]
            assert key("ok")["petBooks"] == 7
            assert journal.read_bytes() == saved
            path.rmdir()
            other.rename(path)
            key("back")
            key("fail-size .pagepet/shelf.dat")
            assert key("ok")["petBooks"] == 7
            assert key("ok")["shelfConfirm"]
            assert key("ok")["petBooks"] == 7
            assert path.read_bytes() == contents and journal.read_bytes() == saved
            key("allow-size")
            key("back")
            assert key("ok")["petBooks"] == 7
            assert key("down")["shelfFirst"] == 6
            key("back")
            key("back")
            assert key("back")["screen"] == "reading"
        finally:
            backend.close()


def main():
    binary = Path(os.environ.get("PAGEPET_SIM_BINARY", ".cache/simulator/pagepet-simulator")).resolve()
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
            for field in ("book", "chapter", "page", "character", "petPages", "petXP", "petDayPages"):
                assert state[field] == last_page[field], (field, state[field], last_page[field])
            assert state_file.read_bytes() != persisted
            assert struct.unpack_from("<I", (card / ".pagepet/pet.dat").read_bytes(), 8)[0] == 1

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
    test_missing_framebuffer(binary)
    test_position_writes(binary)
    test_card_change(binary)
    test_page_index_recovery(binary)
    test_interrupted_recovery(binary)
    test_settings_read_errors(binary)
    test_position_read_errors(binary)
    test_position_archive_retry(binary)
    test_footnotes(binary)
    test_notes_at_book_edges(binary)
    test_epub_cache_failures(binary)
    test_reflow_near_chapter_end(binary)
    test_contents(binary)
    test_clock_readback(binary)
    test_pet_calendar(binary)
    test_pet_progress(binary)
    test_pet_card_retry(binary)
    test_pet_read_errors(binary)
    test_accessory_unlocks(binary)
    test_outfit(binary)
    test_old_wardrobe(binary)
    test_nook(binary)
    test_reactions(binary)
    test_achievements(binary)
    test_bookmark(binary)
    test_finished_shelf(binary)
    print("Simulator application checks passed: EPUB/TXT, buttons, battery, settings, resume, sleep, SD retry, PagePet calendar, streak, rewards, streak bookmarks and finished books.")


if __name__ == "__main__":
    main()

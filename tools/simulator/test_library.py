#!/usr/bin/env python3
"""Folder navigation and bounded list paging through the real firmware UI."""
from pathlib import Path
import os
import shutil
import tempfile

from client import Backend, gray_frame, save_png
from demo import ensure_demo


def test_focus_retry(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-focus-") as folder:
        card = Path(folder)
        books = card / "Проза"
        books.mkdir()
        for i in range(9):
            (card / f"Folder-{i}").mkdir()
        for i in range(15):
            (books / f"T{i:02}.txt").write_text("Other book.")
        book = books / "Январь.txt"
        book.write_text("Пробная книга. " * 300)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(sequence):
                for command in sequence.split():
                    backend.send(command)
                    state, _ = backend.ready()
                return state

            def check_focus(state, path, name, index):
                assert state["screen"] == "library" and state["libraryPath"] == path
                assert state["librarySelection"] == index and state["libraryFirst"] == index // 8 * 8
                assert state["libraryRows"][index % 8]["name"] == name

            assert press("ok up ok up ok")["book"] == "/Проза/Январь.txt"
            assert press("card-off back ok ok")["screen"] == "error"
            # The card can remount while the containing folder is still unavailable.
            moved = books.rename(card / "Moved")
            assert press("card-on ok")["screen"] == "error"
            moved.rename(books)
            # An added book shifts the selection to the next page during the outage.
            (books / "Earlier.txt").write_text("New book.")
            restored = press("ok")
            check_focus(restored, "/Проза", book.name, 16)
            assert press("ok")["book"] == "/Проза/Январь.txt"
            returned = press("back")
            check_focus(returned, "/Проза", book.name, 16)
            assert returned["directoryPasses"] - restored["directoryPasses"] == 2

            # The same recovery applies to the folder just exited.
            assert press("card-off back ok")["screen"] == "error"
            (card / "Another").mkdir()
            for i in range(12):
                (card / f"Book-{i:02}.txt").write_text("Root book.")
            parent = press("card-on ok")
            check_focus(parent, "/", books.name, 10)
            assert parent["directoryPasses"] - returned["directoryPasses"] == 2
            assert parent["libraryCount"] == 23
            assert [entry["name"] for entry in parent["libraryRows"]] == [
                "Folder-7", "Folder-8", "Проза", "Book-00.txt", "Book-01.txt",
                "Book-02.txt", "Book-03.txt", "Book-04.txt"]

            # With no match, show the first page, not the last window scanned.
            assert press("ok up ok card-off back")["screen"] == "error"
            book.unlink()
            check_focus(press("card-on ok"), "/Проза", "Earlier.txt", 0)

            # Cancelling a failed return must also cancel its pending selection.
            assert press("card-off back back")["screen"] == "home"
            # Home asks for a remount before allowing access to a new card.
            assert press("card-on ok")["screen"] == "home"
            check_focus(press("ok"), "/", "Another", 0)
        finally:
            backend.close()


def test_resume_folder(binary):
    with tempfile.TemporaryDirectory(prefix="pagepet-resume-") as folder:
        card = Path(folder)
        for suffix in ("А", "Б"):
            parent = card / ("Библиотека" * 5 + suffix)
            parent.mkdir()
            (parent / "book.txt").write_text("Reading. " * 500)
        backend = Backend(binary, card)
        try:
            backend.ready()

            def press(commands):
                for command in commands.split():
                    backend.send(command)
                    state, frame = backend.ready()
                assert state["screen"] == "home"
                return gray_frame(frame)[2]

            first = press("ok ok ok power power")
            second = press("down ok down ok ok power power")
            assert first[176:202] == second[176:202]
            assert first[204:232] != second[204:232]
            warning = press("ok fail-writes down back back back")
            assert warning[204:232] != second[204:232]
            assert any(0 in row[48:480] for row in warning[204:232])
        finally:
            backend.close()


def main():
    binary = Path(os.environ.get("PAGEPET_SIM_BINARY", ".cache/simulator/pagepet-simulator")).resolve()
    test_focus_retry(binary)
    test_resume_folder(binary)
    with tempfile.TemporaryDirectory(prefix="pagepet-folders-") as folder:
        card = Path(folder)
        nested = card / "A/Проза"
        nested.mkdir(parents=True)
        (card / "Empty").mkdir()
        (card / ".hidden").mkdir()
        (card / "ignored.pdf").write_text("not a supported book")
        (card / ".secret.txt").write_text("hidden")
        text = "Пробная книга для проверки папок и восстановления позиции.\n\n" * 120
        (nested / "книга один.TXT").write_text(text)
        for i in range(31):
            (card / f"T{i:02}.txt").write_text(text)
        backend = Backend(binary, card)
        state, _ = backend.ready()

        def key(command):
            nonlocal state
            backend.send(command)
            state, pbm = backend.ready()
            return pbm

        def selected():
            index = state["librarySelection"] - state["libraryFirst"]
            return state["libraryRows"][index]

        def enter(name):
            assert state["screen"] == "library"
            for _ in range(state["libraryCount"] + 1):
                if selected()["name"] == name:
                    return key("ok")
                key("down")
            raise AssertionError(f"Entry missing: {name}")

        try:
            assert state["screen"] == "home" and state["selection"] == 1
            assert state["libraryRows"] == []  # no recursive indexing at boot
            key("ok")
            assert state["screen"] == "library" and state["libraryPath"] == "/"
            assert state["libraryCount"] == 33
            assert len(state["libraryRows"]) == 8
            assert [e["name"] for e in state["libraryRows"][:2]] == ["A", "Empty"]
            key("up")  # wrap straight to the last page
            assert state["librarySelection"] == 32 and state["libraryFirst"] == 32
            assert len(state["libraryRows"]) == 1 and selected()["name"] == "T30.txt"
            save_png(key("snapshot"), Path("/tmp/pagepet-library-last.png"))
            key("ok")
            assert state["screen"] == "reading" and state["book"] == "/T30.txt"
            key("back")
            assert state["screen"] == "library" and state["librarySelection"] == 32

            enter("A")
            assert state["libraryPath"] == "/A"
            enter("Проза")
            assert state["libraryPath"] == "/A/Проза"
            save_png(key("snapshot"), Path("/tmp/pagepet-library-folder.png"))
            enter("книга один.TXT")
            assert state["screen"] == "reading" and state["book"] == "/A/Проза/книга один.TXT"
            key("down")
            position = state["character"]
            assert position > 0
            key("power")
            assert state["sleeping"]
            key("power")
            assert state["screen"] == "home" and state["selection"] == 0
            key("ok")
            assert state["screen"] == "reading" and state["character"] == position
            key("power")
            key("power")
            # The file can disappear after Home has offered Continue.
            book = nested / "книга один.TXT"
            moved = book.rename(nested / "moved.TXT")
            key("ok")
            assert state["screen"] == "error"
            key("back")
            assert state["screen"] == "home" and state["selection"] == 1
            key("ok")
            assert state["screen"] == "library"
            key("back")
            key("back")  # Retry the unavailable book from Home.
            assert state["screen"] == "error"
            key("ok")
            assert state["screen"] == "error"
            moved.rename(book)
            key("ok")
            assert state["screen"] == "reading" and state["character"] == position
            assert state["book"] == "/A/Проза/книга один.TXT"
            key("back")
            assert state["libraryPath"] == "/A/Проза" and selected()["name"] == "книга один.TXT"
            key("back")
            assert state["libraryPath"] == "/A" and selected()["name"] == "Проза"
            key("back")
            assert state["libraryPath"] == "/" and selected()["name"] == "A"
            enter("Empty")
            assert state["libraryCount"] == 0
            key("ok")  # empty folder's Confirm is harmless
            assert state["screen"] == "library"
            key("back")
            assert state["libraryPath"] == "/" and selected()["name"] == "Empty"

            # Offline directory traversal fails at a page boundary, then retries
            # that same folder after the card is returned.
            key("up")  # A, row 0
            key("card-off")
            for _ in range(8):
                key("down")
            assert state["screen"] == "error"
            key("ok")
            assert state["screen"] == "error"
            key("card-on")
            key("ok")
            assert state["screen"] == "library" and state["libraryPath"] == "/"
            assert state["librarySelection"] == 8 and state["libraryFirst"] == 8

            # Selecting a folder that disappeared must offer an exit to Home;
            # reopening Library afterwards must not be trapped in that path.
            for _ in range(state["libraryCount"]):
                if selected()["name"] == "A":
                    break
                key("down")
            shutil.rmtree(card / "A")
            key("ok")
            assert state["screen"] == "error"
            key("back")
            assert state["screen"] == "home"
            while state["selection"] != 1:
                key("down")
            key("ok")
            assert state["screen"] == "library" and state["libraryPath"] == "/"
            assert state["libraryCount"] == 32

            # Reject an overlong nested path explicitly; never open a
            # truncated sibling or write a truncated saved position.
            long_name = "a" * 100
            (card / long_name / ("b" * 40)).mkdir(parents=True)
            key("back")
            key("ok")
            enter(long_name)
            assert state["libraryPath"] == "/" + long_name
            enter("b" * 40)
            assert state["screen"] == "error" and "long" in state["error"]
            key("back")
            assert state["screen"] == "home"
            key("ok")
            assert state["screen"] == "library" and state["libraryPath"] == "/" + long_name
            key("back")
            assert state["libraryPath"] == "/" and selected()["name"] == long_name

            # A valid card filename can be longer than a saved book path.
            # Keep the row visible and truncate at a UTF-8 character boundary.
            prefix = "я" * 63
            (card / (prefix + "€-long.txt")).write_text(text, encoding="utf-8")
            key("back")
            key("ok")
            enter(prefix)
            assert state["screen"] == "error" and "long" in state["error"]
        finally:
            backend.close()
    with tempfile.TemporaryDirectory(prefix="pagepet-folder-epub-") as folder:
        card = Path(folder)
        ensure_demo(card)
        backend = Backend(binary, card)
        try:
            state, _ = backend.ready()

            def press(command):
                backend.send(command)
                return backend.ready()

            press("ok")  # Library
            press("ok")  # Books
            press("down")  # Проза (folders first, card order in this fixture)
            state, _ = press("ok")
            assert state["libraryPath"] == "/Books/Проза"
            state, _ = press("ok")
            assert state["screen"] == "reading" and state["book"] == "/Books/Проза/01-demo.epub"
            state, _ = press("down")
            character = state["character"]
            press("power")
            press("power")
            state, _ = press("ok")
            assert state["book"] == "/Books/Проза/01-demo.epub" and state["character"] == character
            state, _ = press("back")
            assert state["screen"] == "library" and state["libraryPath"] == "/Books/Проза"
            press("back")  # Books
            press("back")  # /
            press("down")  # root 01-demo.epub, same name as nested book
            state, _ = press("ok")
            assert state["book"] == "/01-demo.epub"
            assert len(list((card / ".pagepet/cache").iterdir())) == 2  # independent full-path identities
        finally:
            backend.close()
    print("Library checks passed: 33 entries, eight-row paging, nested UTF-8 paths, resume, parent selection, empty folders, nested EPUB, separate cache identities, SD errors and path limits.")


if __name__ == "__main__":
    main()

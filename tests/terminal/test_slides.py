"""Slides as a person sees them: a real process in a pseudo-terminal."""

import struct
import zipfile
import zlib

from term import Term

DECK = """# Report

Dornix

Note:
Say hello

---

## List

- one
- two

---

## Table

| City | Sum |
|:-----|----:|
| Rome |  10 |
"""


def png(width, height, color):
    def part(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + bytes(color) * width) * height
    return (b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b""))


def deck(tmp_path, text=DECK):
    (tmp_path / "talk.md").write_text(text, encoding="utf-8")
    return str(tmp_path / "talk.md")


def test_write_and_save(tmp_path):
    with Term(tmp_path, "slides") as t:
        t.keys(*"Plan", "Enter", *"- one", "Enter", *"two", "Enter", "Enter", *"end").has("- two", "Plan")
        t.keys("F9", *"Next", "Tab", *"text", "Tab", *"a note").has("2 Next", "Slide 2 of 2")
        t.keys("F2", *"talk", "Enter").settle(0.7)
        t.has("talk.pptx")
    with zipfile.ZipFile(tmp_path / "talk.pptx") as z:
        assert b"Plan" in z.read("ppt/slides/slide1.xml") and b"a note" in z.read("ppt/notesSlides/notesSlide2.xml")
    with Term(tmp_path, "talk.pptx") as t:
        t.has("- one", "- two", "end").keys("Down").has("a note", "Heading: Next")


def test_undo_goes_through_everything(tmp_path):
    with Term(tmp_path, "slides", deck(tmp_path)) as t:
        t.keys("F8").has("The slide is deleted", "1 of 2").keys("C-z").has("1 of 3")
        t.keys("M-Down").has("1 List", "2■Report").keys("C-z").has("1■Report")
        t.keys("Enter", *" big").has("Report big").keys("C-z").lacks("Report big").keys("C-y").has("Report big")


def test_show(tmp_path):
    with Term(tmp_path, "slides", deck(tmp_path)) as t:
        t.keys("F5").has("Report", "━━━", "1/3").lacks("Heading")
        t.keys("s").has("Say hello").keys("Right").has("• one", "2/3", "No notes")
        t.keys("3", "Enter").has("│ Rome │  10 │", "3/3").keys("Home").has("1/3")
        t.keys("End", "Space").has("End of the show").keys("Left").has("3/3")
        t.keys("b").settle(0.3)
        t.lacks("Rome").keys("b").has("Rome").keys("F1").has("Keys of the show").keys("Esc", "Esc")
        t.has("Heading: Table", "Slide 3 of 3")


def test_hidden_slide_is_not_shown(tmp_path):
    with Term(tmp_path, "slides", deck(tmp_path)) as t:
        t.keys("C-PgDn", "F10", "Right", "Right", *"h").has("2×List")
        t.keys("S-F5").has("1/2").keys("Right").has("Rome", "2/2")


def test_format_and_lists(tmp_path):
    with Term(tmp_path, "slides") as t:
        t.keys("Tab", *"word", "S-Home", "C-b").has("**word**").keys("S-Home", "C-b").lacks("**")
        t.keys("End", "Enter", *"next", "F10", "Right", "Right", "Right", "Right", *"l").has("- next")
        t.keys("M-Right").has("   - next").keys("M-Left").has("│ - next")


def test_picture(tmp_path):
    (tmp_path / "red.png").write_bytes(png(40, 20, (255, 0, 0)))
    with Term(tmp_path, "slides", cols=150, rows=30) as t:
        t.keys(*"Photo", "F10", "Right", "Right", "Right", *"p").has("PNG, JPEG, GIF")
        t.keys(*"red.png", "Enter").has("![red](red.png)", "▀▀▀▀").settle(0.4)
        row = next(i for i, line in enumerate(t.text().split("\n")) if "▀▀▀▀" in line)
        col = t.text().split("\n")[row].index("▀")
        cell = t.screen.buffer[row][col]
        assert (cell.fg, cell.bg) == ("ff0000", "ff0000")
        t.keys("F2", *"p.pptx", "Enter").settle(0.7)
    with zipfile.ZipFile(tmp_path / "p.pptx") as z:
        assert any(n.startswith("ppt/media/") for n in z.namelist())


def test_find_copy_and_text(tmp_path):
    with Term(tmp_path, "slides", deck(tmp_path)) as t:
        t.keys("F7", *"rome", "Enter").has("Slide 3 of 3").keys("S-F7", "S-F7")
        t.keys("F7", *"zebra", "Enter").has("Not found: ").keys("Esc")
        t.keys("Esc", "Esc", "Home", "C-c").has("The slide is copied").keys("End", "C-v").has("4■Report")
        t.keys("S-F4").has("# Report", "The presentation as Markdown")


def test_colors_and_export(tmp_path):
    with Term(tmp_path, "slides", deck(tmp_path), lang="ru") as t:
        t.keys("S-F9", "Down", "Enter").settle(0.3)
        t.has("Слайд 1 из 3").lacks("Светлая")

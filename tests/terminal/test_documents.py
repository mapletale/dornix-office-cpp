"""Documents of Word and LibreOffice in the editor, as a person sees them."""

import zipfile

import pytest

from term import Term

LIST = "Name,City,Sum\nAnna,Paris,31\nБорис,Москва,40\n"


def part(path, name="word/document.xml"):
    with zipfile.ZipFile(path) as z:
        return z.read(name).decode("utf-8")


def pick(t, text):
    """Choose a mark from the list by typing a part of its name."""
    t.keys("S-F4").wait_for("Headings, lists, tables").keys(*text, "Enter").settle(0.1)


def test_new_docx(tmp_path):
    with Term(tmp_path, "letter.docx") as t:
        t.wait_for("New file: letter.docx").has("DOCX").keys(*"Report")
        pick(t, "Heading 1")
        t.has("# Report").keys("Enter", "Enter", *"some ")
        pick(t, "Bold")
        t.keys(*"strong", "Right", "Right", *" words").has("some **strong** words")
        t.keys("F2").wait_for("Saved: letter.docx")
    xml = part(tmp_path / "letter.docx")
    assert 'w:val="Heading1"' in xml and "<w:b/>" in xml and "strong" in xml and "**" not in xml
    with Term(tmp_path, "letter.docx") as t:
        t.wait_for("# Report").has("some **strong** words", "S-F4").lacks("*letter.docx")


def test_marks_of_lines(tmp_path):
    (tmp_path / "a.md").write_text("one\ntwo\n\nthree\n", encoding="utf-8")
    with Term(tmp_path, "a.md") as t:
        t.wait_for("three").keys("C-a")
        pick(t, "Numbered")
        t.has("1. one", "2. two", "3. three").keys("C-a")
        pick(t, "Numbered")
        t.lacks("1. one").has("one").keys("C-Home")
        pick(t, "In the center")
        t.has("-> one <-")
        pick(t, "To the right")
        t.has("-> one").lacks("<-")
        pick(t, "Heading 2")
        t.has("## one").lacks("->")
        pick(t, "Table of c")
        t.has("- one")


def test_table_and_link(tmp_path):
    with Term(tmp_path, "a.odt") as t:
        t.wait_for("ODT")
        t.keys("S-F4", *"Table...", "Enter").has("Columns:").keys(*"2", "Tab", *"1", "Enter")
        t.has("|            |            |", "|------------|------------|")
        t.keys("C-End", "Enter", "S-F4", *"Link", "Enter").keys(*"site", "Tab", *"example.org", "Enter")
        t.has("[site](https://example.org)").keys("F2").wait_for("Saved: a.odt")
    xml = part(tmp_path / "a.odt", "content.xml")
    assert "table:table-row" in xml and "https://example.org" in xml


def test_what_is_lost_is_told(tmp_path):
    (tmp_path / "a.rtf").write_text(r"{\rtf1\ansi One {\b two}{\pict\pngblip 89504e47}\par}", encoding="ascii")
    with Term(tmp_path, "a.rtf") as t:
        t.wait_for("One **two**").keys("End", *"!", "F2").has("does not know", "pictures", "Save anyway?")
        t.keys("Esc").has("Not saved").keys("F2", "Left", "Enter").wait_for("Saved: a.rtf")
        t.keys(*"?", "F2").wait_for("Saved: a.rtf").lacks("Save anyway?")
    assert "two" in (tmp_path / "a.rtf").read_text()


def test_only_for_reading(tmp_path):
    (tmp_path / "a.mht").write_text("MIME-Version: 1.0\nContent-Type: text/html\n\n<h1>Title</h1><p>text", encoding="ascii")
    with Term(tmp_path, "a.mht") as t:
        t.wait_for("# Title").keys("C-End", *" more", "F2").has("only be opened, not saved").keys("Enter")
        t.has("a.docx").keys("Enter").wait_for("Saved: a.docx")
    assert "text more" in part(tmp_path / "a.docx")


def test_from_text_to_document_and_back(tmp_path):
    with Term(tmp_path, "a.txt") as t:
        t.wait_for("a.txt").keys(*"# Hi", "S-F2").has("Save as").keys(*["Backspace"] * 5, *"b.docx", "Enter").wait_for("Saved: b.docx").has("DOCX")
        t.keys("S-F2", *["Backspace"] * 6, *"c.txt", "Enter").wait_for("Saved: c.txt").has("LF")
    assert "Heading1" in part(tmp_path / "b.docx")
    assert (tmp_path / "c.txt").read_text() == "# Hi"


def test_damaged(tmp_path):
    (tmp_path / "a.docx").write_bytes(b"PK\3\4 nothing good")
    with Term(tmp_path, "a.docx") as t:
        t.wait_for("Cannot open file").keys("Enter").lacks("Cannot open")


def test_letters(tmp_path):
    (tmp_path / "list.csv").write_text(LIST, encoding="utf-8")
    (tmp_path / "a.md").write_text("Dear {{Name}}, {{ city }}\n{{Sum}}\n{{Other}}\nend", encoding="utf-8")
    with Term(tmp_path, "a.md") as t:
        t.wait_for("Dear").keys("M-t", "g").has("Where are the names").keys("End", "Enter").has("list.csv")
        t.keys(*"list.csv", "Enter").has("no such fields", "Other").keys("Left", "Enter").has("All in one new text").keys("Enter")
        t.has("Dear Anna, Paris", "31", "\\newpage", "Dear Борис, Москва").lacks("{{")
        t.keys("F6", "C-End", "Enter", "M-t", "d").has("Field: list.csv", "City   Paris").keys(*"City", "Enter").has("{{City}}")


def test_letters_in_files(tmp_path):
    (tmp_path / "list.csv").write_text(LIST, encoding="utf-8")
    (tmp_path / "a.md").write_text("Dear {{Name}}", encoding="utf-8")
    with Term(tmp_path, "a.md") as t:
        t.wait_for("Dear").keys("M-t", "g").keys("End", "Enter").settle(0.2)
        t.keys(*"list.csv", "Enter").has("All in one").keys("Down", "Enter").has("Folder").keys("Enter")
        t.has("DOCX").keys("Enter").wait_for("Written: 2")
    assert "Dear Борис" in part(tmp_path / "letters" / "002 Борис.docx")


def test_export(tmp_path):
    (tmp_path / "a.md").write_text("# Title\n\n- one\n- **two**\n", encoding="utf-8")
    with Term(tmp_path, "a.md") as t:
        t.wait_for("Title").keys("M-f", "g").has("Word (DOCX)").keys("Down", "Down", "Down", "Enter").has("a.html")
        t.keys("Enter").wait_for("Exported")
    html = (tmp_path / "a.html").read_text()
    assert "<h1>Title</h1>" in html and "two</" in html


@pytest.mark.parametrize(
    "program, name, text, menu, down",
    [
        ("text", "a.md", "# One", "g", 4),
        ("sheets", "b.csv", "One,2\n", "h", 1),
        ("base", "d.csv", "One,2\nx,3\n", "t", 4),
        ("slides", "c.md", "# One\n", "e", 1),
    ],
)
def test_pdf(tmp_path, program, name, text, menu, down):
    (tmp_path / name).write_text(text, encoding="utf-8")
    with Term(tmp_path, program, name) as t:
        t.wait_for("One").keys("M-f", menu).has("PDF").keys(*["Down"] * down, "Enter").has(name[0] + ".pdf")
        t.keys("Enter").wait_for("Exported")
    data = (tmp_path / (name[0] + ".pdf")).read_bytes()
    assert data.startswith(b"%PDF-") and b"/FontFile2" in data

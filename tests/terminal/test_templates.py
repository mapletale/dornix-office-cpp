"""Templates, help and conversion from the command line."""

import re
import subprocess
import zipfile

import pytest

from term import BINARY, Term


def make(t, down):
    t.keys("F9").settle(0.2)
    t.keys(*["Down"] * down, "Enter").settle(0.4)
    return t


@pytest.mark.parametrize("first", [0, 7])
def test_every_template_opens_and_saves(tmp_path, first):
    with Term(tmp_path, cols=110, rows=40) as t:
        for i in range(first, min(first + 7, 13)):
            title = re.search(r"New document: (.*?)(?: {3}|$)", make(t, i).text(), re.M)[1]
            t.keys("F2", *["Backspace"] * (len(title) if i > 4 else 0), *"t%d" % i, "Enter").settle(0.4)
            t.keys("M-q")
    for name in [n for n in ("t5.xlsx", "t11.xlsx", "t12.pptx") if first <= int(re.sub(r"\D", "", n)) < first + 7]:
        assert zipfile.ZipFile(tmp_path / name).testzip() is None
    assert len(list(tmp_path.glob("t*"))) >= min(7, 13 - first)


def test_letter_has_the_date_and_formatting(tmp_path):
    with Term(tmp_path, lang="ru") as t:
        make(t, 0).has("-> Кому", "**ПИСЬМО**", "Новый документ: Деловое письмо")


def test_invoice_counts(tmp_path):
    with Term(tmp_path, cols=120, rows=30) as t:
        make(t, 6).has("Invoice No. 1", "1,200.00").keys("Down", "Down").has("Bank details")


def test_database_template(tmp_path):
    with Term(tmp_path) as t:
        make(t, 14).has("New document: Library", "Author")


@pytest.mark.parametrize("program", ["", "writer", "sheets", "base", "slides", "calendar", "contacts"])
def test_help(tmp_path, program):
    with Term(tmp_path, *[program] if program else [], cols=60) as t:
        t.keys(*["Enter"] if program == "base" else [], "F1").has("Help - keys").keys(*["PgDn"] * 9)
        text = "\n".join(line.strip("│ ") for line in t.text().split("\n"))
        assert ("AES" in text or program == "writer"), text


def convert(tmp_path, source, target):
    done = subprocess.run([BINARY, str(source), "-c", str(tmp_path / target)], capture_output=True, text=True, timeout=30,
                          env={"HOME": str(tmp_path), "PATH": "/usr/bin:/bin", "LANG": "C.UTF-8"})
    return done.returncode, done.stdout + done.stderr


def test_convert(tmp_path):
    (tmp_path / "a.csv").write_text("name;price\nTea;2,5\nCoffee;4\n", encoding="utf-8")
    (tmp_path / "a.md").write_text("# One\n\ntwo **three**\n", encoding="utf-8")
    for source, target in [("a.csv", "a.xlsx"), ("a.xlsx", "a.ods"), ("a.ods", "a.html"), ("a.html", "a.dxdb"), ("a.dxdb", "b.csv"),
                           ("a.md", "a.docx"), ("a.docx", "a.odt"), ("a.odt", "a.rtf"), ("a.rtf", "b.md"), ("a.md", "a.pptx"), ("a.pptx", "c.md")]:
        code, words = convert(tmp_path, tmp_path / source, target)
        assert code == 0 and "Written" in words, (source, target, words)
    assert "Coffee" in (tmp_path / "b.csv").read_text(encoding="utf-8")
    assert (tmp_path / "b.md").read_text(encoding="utf-8") == "# One\n\ntwo **three**\n"
    assert "One" in (tmp_path / "c.md").read_text(encoding="utf-8")


def test_convert_refuses(tmp_path):
    (tmp_path / "a.md").write_text("x")
    (tmp_path / "bad.xlsx").write_text("not a workbook at all")
    for source, target, words in [("a.md", "a.md", "exists already"), ("a.md", "b.xyz", "Cannot convert .md to .xyz"), ("no.md", "b.html", "no.md"),
                                  ("a.md", "b", "a file without extension")]:
        code, said = convert(tmp_path, tmp_path / source, target)
        assert code == 1 and words in said, said

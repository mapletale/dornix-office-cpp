"""The database as a person sees it: a real process in a pseudo-terminal."""

import json

from term import Term

PEOPLE = "Name,City,Age,Note\nAnna,Paris,31,first\nБорис,Москва,40,длинный текст\nVera,Paris,5,x\n"


def records(path):
    return json.loads(path.read_text(encoding="utf-8"))["records"]


def people(tmp_path):
    (tmp_path / "p.csv").write_text(PEOPLE, encoding="utf-8")
    return tmp_path


def test_library(tmp_path):
    with Term(tmp_path, "base") as t:
        t.has("New database").keys("Down", "Down", "Enter").has("Author")
        t.keys("Ins", *"Dune", "Tab", *"Herbert", "Tab", *"1965", "Enter")
        t.keys("Ins", *"Emma", "Tab", *"Austen", "Enter").has("Dune", "Herbert", "Emma")
        t.keys("F4").has("Author", "Austen").keys("F4")
        t.keys("F2", "b", "Enter").wait_for("Saved: Libraryb.dxdb")
    got = records(tmp_path / "Libraryb.dxdb")
    got = [list(r.values()) if isinstance(r, dict) else r for r in got]
    assert [r[0] for r in got] == ["Dune", "Emma"] and got[0][2] == 1965


def test_filter_order_and_find(tmp_path):
    with Term(people(tmp_path), "base", "p.csv") as t:
        t.wait_for("Борис").keys("Right", "S-F5").has("FILTER", "1/2", "Vera").lacks("Борис")
        t.keys("C-z").has("Борис", "1/3").lacks("FILTER")
        t.keys("Right", "F6", "Down", "Space", "Enter").has("Age ▼")
        assert "Борис" in t.line(2) and "Vera" in t.line(4)
        t.keys("F7", *"vera", "Enter").has("3/3")
        t.keys("F5", *"40", "Enter").has("Found:")


def test_formula_field_and_report(tmp_path):
    with Term(people(tmp_path), "base", "p.csv", rows=34, cols=100) as t:
        t.wait_for("Anna").keys("End", "M-d", "n").has("New field")
        t.keys(*"Twice", "Tab", "Left").has("◄ calculated")
        t.keys("Tab", "Tab", *"[Age]*2", "Enter")
        t.has("Twice", "62", "80", "10")
        t.keys("F9", "Tab", "Right", "Right", "Enter").has("Report 1", "Paris", "Москва")
        t.keys("Esc").has("Print").keys("Esc")
        t.keys("M-p", "t").has("152").keys("Esc")


def test_wrong_value_is_not_lost(tmp_path):
    with Term(people(tmp_path), "base", "p.csv") as t:
        t.wait_for("Anna").keys("Right", "Right", *"many", "Enter").has("This is not a number: many")
        t.keys("Esc").has("31")
        t.keys("F8").has("deleted").lacks("Anna").keys("C-z").has("Anna")


def test_export_and_import(tmp_path):
    with Term(people(tmp_path), "base", "p.csv") as t:
        t.wait_for("Anna").keys("M-f", "t", "Down", "Enter").settle(0.3)
        t.has("Export")


def test_russian(tmp_path):
    with Term(tmp_path, "base", lang="ru") as t:
        t.has("Новая база данных").keys("Down", "Enter").has("Вещь", "Записей пока нет")

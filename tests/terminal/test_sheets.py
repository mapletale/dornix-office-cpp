"""The spreadsheet as a person sees it: a real process in a pseudo-terminal."""

import signal
import time

import openpyxl
import pytest

from term import Term


def sheet(path):
    return openpyxl.load_workbook(str(path)).active


def test_typing_sum_and_undo(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys("1", "0", "Enter", "2", "0", "Enter", "F9", "Enter").has("30")
        t.keys("Up", "F4").has("=SUM(A1:A2)")
        t.keys("Esc", "Right", "=", "Left", "*", "2", "Enter").has("60")
        t.keys("C-z").lacks("60")
        t.keys("C-y").has("60")
        t.keys("F2", "a", "Enter").wait_for("Saved: a.xlsx")
    ws = sheet(tmp_path / "a.xlsx")
    assert ws["A3"].value == "=SUM(A1:A2)" and ws["B3"].value == "=A3*2"
    assert openpyxl.load_workbook(str(tmp_path / "a.xlsx"), data_only=True).active["B3"].value == 60


def test_function_name_and_chart(tmp_path):
    (tmp_path / "s.csv").write_text("Month,Sum\nJan,10\nFeb,20\nMar,5\n")
    with Term(tmp_path, "s.csv", cols=100) as t:
        t.keys("Right", "Down", "S-F9", "Enter").settle(0.3)
        t.has("Jan", "Feb", "Mar", "Chart 1/1").keys("Esc")
        t.keys("C-End", "Down", "=", "A", "V", "E").has("AVERAGE").keys("Tab").has("Functions")
        t.keys("Down", "Enter").has("=AVERAGE(")


def test_russian(tmp_path):
    with Term(tmp_path, "sheets", lang="ru") as t:
        t.keys("2", "Enter", "3", "Enter", *"=СУММ(A1:A2)*1,5", "Enter").has("7,5", "Лист1", "Таблицы")
        t.keys("M-ф").has("Сохранить как")
        t.keys("Esc", "Esc", "M-q").has("Программы", "Таблицы")


def test_a_mistake_in_a_formula_keeps_it(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys(*"=1+*2", "Enter").has("The formula has a mistake here", "=1+*2")
        t.keys("Esc").lacks("=1+*2")
        t.keys(*"=A1", "Enter").has("The formula depends on itself", "#CIRC!")


def test_find_replace_and_go_to(tmp_path):
    (tmp_path / "s.csv").write_text("Name,City\nAnn,Paris\nBob,Rome\nEve,Paris\n")
    with Term(tmp_path, "s.csv") as t:
        t.keys("F7", *"par", "Enter").has(" B2 ")
        t.keys("S-F7").has(" B4 ").keys("S-F7").has(" B2 ")
        t.keys("C-r", *"Paris", "Tab", *"Oslo", "Enter").has("Cells changed: 2", "Oslo")
        t.keys("C-g", *"c7", "Enter").has(" C7")
        t.keys("C-g", *"nowhere", "Enter").has("There is no such place")


def test_sort_filter_and_pivot(tmp_path):
    (tmp_path / "s.csv").write_text("City,Sum\nRome,3\nParis,1\nRome,5\nOslo,2\n")
    with Term(tmp_path, "s.csv") as t:
        t.keys("Right", "M-d", "s", "Enter").has("Sorted: 4 rows")
        assert "Paris" in t.line(4)
        t.keys("Home", "M-d", "f", *"Rome", "Enter").has("Rows shown: 2 of 4", "SHOWN: 2 of 4").lacks("Paris")
        t.keys("M-d", "a").has("Paris")
        t.keys("M-d", "p", "Enter").has("Total", "11", "The pivot table is on a new sheet")


def test_copy_cut_and_paste(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys("5", "Enter", *"=A1*2", "Enter", "Up", "C-c", "Right", "C-v").has("=B1*2")
        t.keys("Left", "Up", "C-x", "Down", "Down", "Down", "C-v").keys("C-g", *"a2", "Enter").has("=A4*2", "10")


def test_sheets_of_a_book(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys("7", "Enter", "M-w", "a", "Enter").has("Sheet2")
        t.keys("=", "C-PgUp", "Up", "Enter").wait_for("Sheet1").has("7")
        t.keys("Up").has("=Sheet1!A1")


@pytest.mark.parametrize("sign", [signal.SIGKILL, signal.SIGHUP])
def test_work_survives_the_end(tmp_path, sign):
    with Term(tmp_path, "sheets") as t:
        t.keys("8", "8", "8", "Enter")
        folder = tmp_path / "state" / "dornix-office" / "autosave"
        end = time.time() + 25
        while sign == signal.SIGKILL and time.time() < end and not list(folder.glob("*.txt")):
            t.pump(0.3)
        t.kill(sign)
    with Term(tmp_path) as t:
        t.wait_for("Unsaved documents were found").settle(0.7)  # keys typed too soon are not an answer
        t.keys("Enter").wait_for("888")


def test_password(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys(*"secret", "Enter", "M-f", "y").wait_for("assword")
        t.keys(*"horse battery", "Tab", *"horse battery", "Enter").settle(0.5)
        if "Save as" not in t.text():
            t.keys("F2")
        t.keys("p", "Enter").wait_for("Saved with a password", 60)
    name = next(p.name for p in tmp_path.iterdir() if p.name.startswith("p"))
    assert b"secret" not in (tmp_path / name).read_bytes()
    with Term(tmp_path, name) as t:
        t.wait_for("assword").keys(*"horse battery", "Enter").wait_for("secret", 60)


def test_changed_outside(tmp_path):
    f = tmp_path / "o.csv"
    f.write_text("a,b\n1,2\n")
    with Term(tmp_path, "o.csv") as t:
        t.has("1")
        time.sleep(1.1)
        f.write_text("a,b\n77,2\n")
        t.wait_for("77")


def test_mouse(tmp_path):
    with Term(tmp_path, "sheets") as t:
        t.keys(*"123", "Enter")
        t.click(3, 8).has(" A1 ").click(1, 30).has("Enter - ready").keys("Esc")
        t.click(22, 1).click(21, 11).has("New sheet").keys("Enter").has("Sheet2")
        t.click(21, 3).has("123")

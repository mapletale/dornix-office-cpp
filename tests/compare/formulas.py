"""Compares formulas, formats and typed values with the Python version of the office.

    python formulas.py path/to/dnx_testtool [number of random formulas] [seed]

Needs the package dornix-office 0.2.
"""
import math
import random
import subprocess
import sys

from ded.i18n import set_language
from dornix_office import functions, numfmt, tr  # noqa: F401 - tr adds the translations
from dornix_office.formula import Arr, FormulaError, XlError, shift
from dornix_office.sheet import Workbook

CELLS = """A1 5|A2 7.5|A3 -3|A4 0|A5 12|A6 100|B1 apple|B2 Banana|B3 pear|B4 12|B5|B6 apple|C1 =A1*2|C2 =A2+A3
C3 =1/0|C4 TRUE|C5 =NA()|C6 =B1&"x"|D1 25.12.2025|D2 1.1.2026|D3 31.01.2026|D4 12:30|D5 15%|D6 1 234,50|E1 =SUM(A1:A6)
E2 =IF(A1>3;"big";"small")|E3 =E1/2|E4 'text|E5 =B5|E6 =D1-D2|G1 name|H1 age|I1 pay|G2 Ann|H2 30|I2 1000|G3 Bob|H3 41|I3 2000
G4 Ann|H4 25|I4 1500|G5 Cid|H5 41|I5 900|K1 name|L1 age|K2 Ann|L3 >40"""

ATOMS = ["A1", "A2", "A3", "A4", "A5", "A6", "B1", "B2", "B4", "B5", "C1", "C3", "C4", "C5", "D1", "D2", "D4", "E1",
         "1", "2", "3", "0", "-1", "0.5", "10", "100", "1.5", "12", "0.05", "45000", "46000", "\"a\"", "\"apple\"", "\"12\"",
         "\"\"", "\">3\"", "\"a*\"", "TRUE", "FALSE", "A1:A6", "B1:B6", "A1:C3", "A1:A3", "C1:C6", "A1:B6", "E1:E6",
         "G1:I5", "K1:L3", "{1,2;3,4}", "{1,2,3}", "\"abc def\"", "\"25.12.2025\"", "\"3+4i\"", "\"m\"", "\"km\"", "\"FF\"",
         "\"101\"", "G1:G5", "H1:H5", "H2:H5", "I2:I5", "\"0.00\"", "\"age\"", "#N/A", "1/3", "4", "0.9", "7"]
SKIP = {"RAND", "RANDBETWEEN", "NOW", "TODAY", "INFO", "CELL", "RANDARRAY"}
FORMATS = ["0", "0.00", "#,##0", "#,##0.00", "0%", "0.00%", "0.00E+00", "# ?/?", "# ??/??", "dd.mm.yyyy", "d mmmm yyyy",
           "ddd, d mmm yy", "hh:mm", "hh:mm:ss", "[h]:mm", "h:mm AM/PM", "#,##0.00 \"₽\"", "[Red]-0.0;0.0;\"zero\"", "0.0,",
           "0000", "@", "\"n: \"0", "#.##", "0.0#", "mm:ss", "yyyy-mm-dd", "General", "$#,##0.00;[Red]($#,##0.00)", "???.??",
           "", "00-00", "[>100]0.0;[<0]\"minus\";0", "#", "0,0.0"]
INPUTS = ["12", "1,5", "1.5", "1 234,56", "1,234.56", "12%", "1.2.2026", "25/12/2025", "2026-01-02", "12:30", "7:05:09", "TRUE",
          "ИСТИНА", "$12", "12 ₽", "€5", "1e5", "007", "+7", "-3", "(5)", "abc", "12 abc", "1.5.", "31.02.2026", "jan 5", "5 янв 2026",
          "25.12.2025 14:30", "24:00", "", " 5 ", "'5", "1/2", "0x10", "inf", "nan", "1,2,3", "1 2", "½", "50 %", "-1,5%", "1.13.2026"]


def quoted(s):
    return s.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")


def show(v):
    if v is None:
        return "none"
    if isinstance(v, bool):
        return "bool %d" % v
    if isinstance(v, (int, float)):
        try:
            return "number %.17g" % v
        except OverflowError:
            return "number inf"
    if isinstance(v, XlError):
        return "error " + v.code
    if isinstance(v, str):
        return "text " + quoted(v)
    if isinstance(v, Arr):
        return "array" + "".join("|" + "".join("\t" + show(x) for x in row) for row in v.rows)
    return repr(v)


def close(a, b):
    if a == b:
        return True
    if a.startswith("array") and b.startswith("array"):
        p, q = a.replace("|", "\t|\t").split("\t"), b.replace("|", "\t|\t").split("\t")
        return len(p) == len(q) and all(close(x, y) for x, y in zip(p, q))
    if a.startswith("number ") and b.startswith("number "):
        x, y = float(a[7:]), float(b[7:])
        return x == y or math.isclose(x, y, rel_tol=1e-9, abs_tol=1e-9)
    return False


class Tool:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")

    def ask(self, *parts):
        self.p.stdin.write("\t".join(quoted(str(p)) for p in parts) + "\n")
        self.p.stdin.flush()
        out = self.p.stdout.readline()
        if not out:
            raise SystemExit("The program has stopped: %r" % (parts,))
        return out.rstrip("\n")


def main():
    tr.install()
    tool = Tool(sys.argv[1])
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 20000
    set_language("ru")
    tool.ask("language", "ru")
    book = Workbook()
    bad = total = 0
    errors = [0]

    def check(what, old, new):
        nonlocal bad, total
        total += 1
        if old.startswith("error") and new.startswith("error") and old != new:
            errors[0] += 1          # which of two wrong arguments is reported first
        elif not close(old, new):
            bad += 1
            if bad < 400:
                print("%s\n    was %s\n    now %s" % (what, old[:300], new[:300]))
    s = book.sheet
    s.name = "Лист1"
    with book.edit():
        for line in CELLS.replace("\n", "|").split("|"):
            place, _s, text = line.partition(" ")
            from dornix_office.formula import parse_cell
            r, c = parse_cell(place)[:2]
            book.type_in(s, r, c, text)
            tool.ask("type", "Лист1", place, text)
    for r in range(6):
        for c in range(12):
            place = "%s%d" % ("ABCDEFGHIJKL"[c], r + 1)
            check(place, show(book.value(r, c)), tool.ask("value", "Лист1", place))
    for f in FORMATS:
        for v in (0, 1, -1, 0.5, 1234.567, -1234.567, 46000.52, 1e10, 0.000123, 99.995, 1e-10, 12345678901234, -0.004, 59.9999):
            text, color = numfmt.show(v, f)
            check("show %r %r" % (f, v), quoted(text) + "\t" + (color or ""), tool.ask("show", f, repr(v)))
    for lang in ("ru", "en", "fr"):
        set_language(lang)
        tool.ask("language", lang)
        for t in INPUTS:
            v, fmt = numfmt.parse_input(t)
            old, new = show(v) + "\t" + (fmt or ""), tool.ask("input", t)
            check("input %s %r" % (lang, t), old, new)
    set_language("ru")
    tool.ask("language", "ru")
    rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 7)
    names = sorted(n for n in functions.FUNCS if n not in SKIP)

    def expression(depth):
        k = rnd.random()
        if depth <= 0 or k < 0.45:
            return rnd.choice(ATOMS)
        if k < 0.65:
            return "%s%s%s" % (expression(depth - 1), rnd.choice(["+", "-", "*", "/", "^", "&", "=", "<", ">=", "<>"]), expression(depth - 1))
        if k < 0.7:
            return "-" + expression(depth - 1)
        if k < 0.73:
            return "(" + expression(depth - 1) + ")"
        return call(rnd.choice(names), depth - 1)

    def call(name, depth):
        f = functions.FUNCS[name]
        low, high = f.low, f.high
        n = rnd.randint(low, min(max(low, high if high is not None else low + 2), low + 4))
        return "%s(%s)" % (name, ",".join(expression(depth) if rnd.random() > 0.03 else "" for _i in range(n)))
    for i in range(count):
        f = "=" + (call(names[i % len(names)], 0 if i % 3 else 1) if i % 4 else expression(3))
        try:
            old = show(book.engine.evaluate(f, s, 100, 50))
        except FormulaError as e:
            old = "exception " + quoted(str(e))
        except (RecursionError, TypeError, MemoryError):       # its own errors
            continue
        new = tool.ask("eval", f)
        if old.startswith("exception") and new.startswith("exception"):
            continue
        check(f, old, new)
        if i % 5 == 0 and not old.startswith("exception"):
            dr, dc = rnd.randint(-3, 5), rnd.randint(-3, 5)
            check("shift " + f, shift(f, dr, dc), tool.ask("shift", f, dr, dc))
            from dornix_office.functions import FROM_LOCAL, TO_LOCAL
            from dornix_office.formula import localize
            local = localize(f, TO_LOCAL["ru"], True)
            check("local " + f, quoted(local), tool.ask("local", f))
            check("english " + local, quoted(f), tool.ask("english", local))
    print("%d compared, %d differ, %d have another error" % (total, bad, errors[0]))
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())

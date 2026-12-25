"""What the Python version of the office sees in a file with tables, in the lines of "book" of dnx_testtool."""
import resource
import sys
import warnings
import logging


def quoted(s):
    return str(s).replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")


def show(v):
    from dornix_office.formula import XlError
    if v is None:
        return "none"
    if isinstance(v, bool):
        return "bool %d" % v
    if isinstance(v, (int, float)):
        return "number %.17g" % v
    if isinstance(v, XlError):
        return "error " + v.code
    return "text " + quoted(v)


def describe(book):
    from dornix_office.formula import cell_name, range_name
    side = {"l": "left", "c": "center", "r": "right", None: ""}
    for s in book.sheets:
        yield "sheet\t" + quoted(s.name)
        for p in sorted(s.cells):
            c = s.cells[p]
            k = c.style
            flags = "".join(n for n, on in zip("biuwo", (k.bold, k.italic, k.underline, k.wrap, k.border)) if on)
            yield "\t".join(("cell", cell_name(*p), show(c.v), quoted(k.fmt or ""), flags, side[k.align], k.color or "", k.fill or ""))
            known = s.known.get(p) if s.known else None
            if known:
                yield "known\t%s\t%s" % (cell_name(*p), show(known[1]))
        for c, w in sorted(s.widths.items()):
            yield "width\t%d\t%d" % (c, w)
        for r in sorted(s.hidden_rows):
            yield "row\t%d" % r
        for c in sorted(s.hidden_cols):
            yield "col\t%d" % c
        for m in sorted(s.merges):
            yield "merge\t" + range_name(*m)
        yield "freeze\t%d\t%d" % tuple(s.freeze)
        for p, t in sorted(s.notes.items()):
            yield "note\t%s\t%s" % (cell_name(*p), quoted(t))
        for c in s.charts:
            yield "\t".join(["chart", c.kind, quoted(c.title)] + ["%s|%s|%s" % (quoted(q.name), q.cats, q.vals) for q in c.series])
        if s.filter:
            yield "\t".join(["filter", range_name(*s.filter[0])] + ["%d %s" % (c, show(v)) for c, v in s.filter[1]])
    for name, target in sorted(book.names.items()):
        yield "name\t%s\t%s" % (quoted(name), quoted(target))
    yield "active\t%d" % book.active
    yield "lossy\t" + quoted(book.lossy or "")


if __name__ == "__main__":      # describe.py <office of Python> <file> <text file>
    warnings.simplefilter("ignore")
    logging.disable(50)
    resource.setrlimit(resource.RLIMIT_AS, (3 << 30, 3 << 30))
    sys.path[:0] = [sys.argv[1]]
    from dornix_office.base import ext_of
    from dornix_office.sheet import Workbook
    book = Workbook(sys.argv[2])
    with open(sys.argv[2], "rb") as f:
        data = f.read()
    try:
        book.load(data, ext_of(sys.argv[2]))
        lines = list(describe(book))
    except Exception as e:
        lines = ["exception " + quoted(e)]
    with open(sys.argv[3], "w", encoding="utf-8", errors="replace") as f:
        f.write("\n".join(lines) + "\n")

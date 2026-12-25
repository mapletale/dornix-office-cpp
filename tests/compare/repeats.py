#!/usr/bin/env python3
"""Random repeated events: both versions of the office must find the same days.

    repeats.py <the program dnx_testtool> <folder of the Python version> [how many] [seed]
"""

import datetime
import random
import subprocess
import sys


def rule(rnd):
    freq = rnd.choice(["DAILY", "WEEKLY", "MONTHLY", "YEARLY"])
    parts = ["FREQ=" + freq]
    days = "MO TU WE TH FR SA SU".split()
    if rnd.random() < .5:
        parts.append("INTERVAL=%d" % rnd.randint(1, 5))
    if rnd.random() < .5:
        some = rnd.sample(days, rnd.randint(1, 3))
        if freq in ("MONTHLY", "YEARLY") and rnd.random() < .7:
            some = [rnd.choice(["1", "2", "-1", "+3", "5", "-5"]) + d for d in some]
        parts.append("BYDAY=" + ",".join(some))
    if freq != "WEEKLY" and rnd.random() < .3:
        parts.append("BYMONTHDAY=" + ",".join(str(rnd.choice([1, 15, 29, 30, 31] + ([-1, -2] if freq != "DAILY" else []))) for _i in range(2)))
    if rnd.random() < .3:
        parts.append("BYMONTH=" + ",".join(str(rnd.randint(1, 12)) for _i in range(rnd.randint(1, 4))))
    if rnd.random() < .2:
        parts.append("BYSETPOS=" + rnd.choice(["1", "-1", "2", "-2"]))
    if rnd.random() < .3:
        parts.append("COUNT=%d" % rnd.randint(1, 30))
    elif rnd.random() < .4:
        parts.append("UNTIL=2026%02d%02d" % (rnd.randint(1, 12), rnd.randint(1, 28)))
    if rnd.random() < .2:
        parts.append("WKST=" + rnd.choice(days))
    rnd.shuffle(parts)
    return ";".join(parts)


def main():
    tool, python = sys.argv[1:3]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 5000
    rnd = random.Random(int(sys.argv[4]) if len(sys.argv) > 4 else 1)
    sys.path.insert(0, python)
    from dornix_office.agenda import DAY, Item, occurrences, show_when
    questions, answers = [], []
    for _i in range(count):
        start = datetime.date(2024, 1, 1) + DAY * rnd.randint(0, 800)
        end = start + DAY * rnd.randint(1, 4)
        if rnd.random() < .5:
            start = datetime.datetime.combine(start, datetime.time(rnd.randint(0, 23), 30))
            end = start + datetime.timedelta(minutes=rnd.choice([0, 30, 90, 1500, 5000]))
        lo = datetime.date(2025, 6, 1) + DAY * rnd.randint(0, 500)
        hi = lo + DAY * rnd.choice([1, 7, 42, 366])
        r = rule(rnd) if rnd.random() < .95 else ""
        questions.append("\t".join(["repeat", show_when(start), show_when(end), r, show_when(lo), show_when(hi)]))
        answers.append(" ".join(show_when(w) for w in occurrences(Item(start=start, end=end, rule=r), lo, hi)))
    got = subprocess.run([tool], input="\n".join(questions) + "\n", capture_output=True, text=True, check=True).stdout.split("\n")
    bad = 0
    for q, a, b in zip(questions, answers, got):
        if a.strip() != b.strip():
            bad += 1
            if bad <= 10:
                print("%s\n  Python: %s\n  C++:    %s" % (q, a, b))
    print("%d questions, %d differ" % (count, bad))
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())

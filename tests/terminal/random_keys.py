#!/usr/bin/env python3
"""Random keys and clicks: the program must not end by itself nor show an internal error.

    random_keys.py [--seconds N] [--seed N] [--rows N --cols N] program [files]

Every file is copied, nothing is written outside of a temporary folder.
"""

import argparse
import os
import pathlib
import random
import select
import shutil
import sys
import tempfile
import time

from term import KEYS, Term, seq

TYPED = list("abz159 =+-*/(),;:.\"'#[]{}_Яж日é") + ["=SUM(", "A1:B3", "12:30", "1.5.2026", "https://a.b"]
CONTROL = ["C-" + ch for ch in "abcdefghiklnoprtuvxyz"]
ALT = ["M-" + ch for ch in "abcdefhiknoprtuvwyz0123=-"]
MOVES = ["Up", "Down", "Left", "Right", "Home", "End", "PgUp", "PgDn", "S-Down", "S-Right", "C-End", "C-Home", "Tab"]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--seconds", type=float, default=30)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--rows", type=int, default=24)
    p.add_argument("--cols", type=int, default=80)
    p.add_argument("--lang", default="en")
    p.add_argument("what", nargs="+")
    a = p.parse_args()
    rnd = random.Random(a.seed)
    folder = pathlib.Path(tempfile.mkdtemp(prefix="keys"))
    args = [a.what[0]]
    for f in a.what[1:]:
        shutil.copy(f, folder)
        args.append(os.path.basename(f))
    end = time.time() + a.seconds
    done, runs = 0, 0
    while time.time() < end:
        runs += 1
        with Term(folder, *args, rows=a.rows, cols=a.cols, lang=a.lang) as t:
            last = []
            while time.time() < end:
                keys = []
                for _i in range(rnd.choice([1, 3, 10])):
                    kind = rnd.random()
                    keys.append(rnd.choice(TYPED) if kind < .35 else rnd.choice(MOVES) if kind < .6 else
                                rnd.choice(list(KEYS)) if kind < .8 else rnd.choice(CONTROL) if kind < .9 else
                                rnd.choice(ALT) if kind < .96 else "click")
                for k in keys:
                    data = seq(k).encode()
                    if k == "click":
                        y, x = rnd.randrange(a.rows), rnd.randrange(a.cols)
                        data = b"\x1b[<0;%d;%dM\x1b[<0;%d;%dm" % (x + 1, y + 1, x + 1, y + 1)
                    while t.exited is None and not select.select([], [t.fd], [], 0)[1]:
                        t.pump(0.05)    # it cannot read more keys before its screen is taken
                    try:
                        os.write(t.fd, data)
                    except OSError:
                        break
                last = (last + keys)[-60:]
                done += len(keys)
                t.pump(0.01)
                text = t.text()
                if "Error:" in text or t.exited not in (None, 0):
                    t.settle()
                    print("seed %d, after %r\nexit %r\n%s" % (a.seed, last, t.exited, t.text()))
                    return 1
                if t.exited is not None:
                    break
            else:
                begin = time.time()
                while t.exited is None and time.time() - begin < 10:   # is it still alive?
                    before = t.text()
                    os.write(t.fd, b"\x1b\x1b[B")
                    t.pump(0.3)
                    if t.text() != before or t.exited is not None or time.time() - begin > 1:
                        break
    print("%s: %d keys, %d starts, no errors" % (args[0], done, runs))
    shutil.rmtree(folder, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

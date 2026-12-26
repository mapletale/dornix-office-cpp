"""The program in a real console of Windows (ConPTY). tests/terminal has the detailed tests for other systems."""

import os
import subprocess
import threading
import time
import zipfile

import pytest

pyte = pytest.importorskip("pyte")
winpty = pytest.importorskip("winpty")

BINARY = os.environ["DORNIX"]
ROWS, COLS = 30, 100
F2, ENTER = "\x1bOQ", "\r"


def folders(tmp_path):
    env = dict(os.environ, USERPROFILE=str(tmp_path), APPDATA=str(tmp_path / "roaming"), LOCALAPPDATA=str(tmp_path / "local"))
    for name in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"):
        env.pop(name, None)
    return env


class Console:
    def __init__(self, tmp_path, *args):
        self.screen = pyte.Screen(COLS, ROWS)
        self.stream = pyte.Stream(self.screen)
        self.lock = threading.Lock()
        self.process = winpty.PtyProcess.spawn([BINARY, *args], cwd=str(tmp_path), env=folders(tmp_path), dimensions=(ROWS, COLS))
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        while True:
            try:
                data = self.process.read(65536)
            except (EOFError, OSError):
                return
            with self.lock:
                self.stream.feed(data)

    def text(self):
        with self.lock:
            return "\n".join(self.screen.display)

    def has(self, *needles):
        end = time.time() + 20
        while time.time() < end and not all(n in self.text() for n in needles):
            time.sleep(0.1)
        for n in needles:
            assert n in self.text(), "%r is not on the screen:\n%s" % (n, self.text())
        return self

    def keys(self, *keys):
        for k in keys:
            self.process.write(k)
            time.sleep(0.15)
        return self

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.process.close(force=True)


def test_home_screen_and_sheets(tmp_path):
    with Console(tmp_path) as c:
        c.has("Dornix Office", "Sheets", "Calendar")
        c.keys("2").has("Sheets", "A1")
        c.keys(*"12", ENTER, *"30", ENTER, *"=A1+A2", ENTER).has("42")
        c.keys(F2).has("Save as").keys(*"sum", ENTER).has("sum.xlsx")
    with zipfile.ZipFile(tmp_path / "sum.xlsx") as z:
        assert b"A1+A2" in z.read("xl/worksheets/sheet1.xml")


@pytest.mark.parametrize("program, title", [("writer", "Ln 1/1"), ("slides", "Slide 1 of 1"), ("calendar", "1 Month"), ("contacts", "Contacts")])
def test_programs_start(tmp_path, program, title):
    with Console(tmp_path, program) as c:
        c.has(title)


def test_conversion(tmp_path):
    (tmp_path / "a.csv").write_text("name;price\nЧай;2,5\n", encoding="utf-8")
    for source, target in [("a.csv", "таблица.xlsx"), ("таблица.xlsx", "b.html")]:
        done = subprocess.run([BINARY, source, "-c", target], cwd=tmp_path, env=folders(tmp_path), capture_output=True, timeout=60)
        assert done.returncode == 0, done.stdout + done.stderr
    assert "Чай" in (tmp_path / "b.html").read_text(encoding="utf-8")

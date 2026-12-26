"""Makes the fonts of fonts/ that go into PDF files: Latin, Greek, Cyrillic and symbols, without hints.

pip install fonttools; the sources are Liberation 2 and DejaVu Sans, as Debian and Ubuntu have them.
"""

import gzip
import os
import sys

from fontTools import subset
from fontTools.ttLib import TTFont

LIBERATION = "/usr/share/fonts/truetype/liberation/Liberation%s.ttf"
DEJAVU = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
LETTERS = [*range(0x20, 0x250), *range(0x2B0, 0x600), *range(0x1E00, 0x2700), 0xFB01, 0xFB02, 0xFFFD]
SYMBOLS = [*range(0x250, 0x2B0), *range(0x300, 0x370), *range(0x480, 0x590), *range(0x10A0, 0x1100), *range(0x1D00, 0x1DC0),
           *range(0x1E00, 0x2800), *range(0x27C0, 0x2C60), *range(0x1D400, 0x1D800), 0xFFFD]
UNUSED = "GPOS GSUB GDEF kern FFTM post name DSIG gasp meta OS/2 MATH BASE".split()


def make(source, target, characters):
    options = subset.Options()
    options.hinting = False
    options.layout_features = []
    options.notdef_outline = True
    options.glyph_names = False
    options.drop_tables += UNUSED
    font = TTFont(source)
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=characters)
    subsetter.subset(font)
    font.save(target)
    with open(target, "rb") as f:
        data = f.read()
    os.remove(target)
    with open(target + ".gz", "wb") as f:
        f.write(gzip.compress(data, 9, mtime=0))


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else "fonts"
    for style, name in [("Sans-Regular", "sans"), ("Sans-Bold", "sans-bold"), ("Sans-Italic", "sans-italic"),
                        ("Sans-BoldItalic", "sans-bold-italic"), ("Mono-Regular", "mono"), ("Mono-Bold", "mono-bold")]:
        make(LIBERATION % style, os.path.join(folder, name + ".ttf"), LETTERS)
    make(DEJAVU, os.path.join(folder, "symbols.ttf"), SYMBOLS)


if __name__ == "__main__":
    main()

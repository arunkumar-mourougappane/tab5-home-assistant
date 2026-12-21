#!/usr/bin/env python3
"""Bake tabular digits into the Inter TTFs and write them to a build directory.

lv_font_conv and LVGL do not apply OpenType features, so the digit codepoints are
pointed at Inter's tabular ('.tf') glyphs here. Needs fontTools:
    python3 -m venv .venv && .venv/bin/pip install fonttools

    bake_fonts.py <inter-dir> <out-dir>

<inter-dir> is the 'extras/ttf' folder of the Inter 4.x release zip (SIL OFL 1.1).
"""
import sys
from pathlib import Path
from fontTools.ttLib import TTFont

DIGITS = ['zero', 'one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine']
FACES = ['Inter-Medium', 'Inter-Bold', 'InterDisplay-Medium', 'InterDisplay-Bold']


def bake(src: Path, dst: Path) -> None:
    f = TTFont(src)
    for table in f['cmap'].tables:
        for i, name in enumerate(DIGITS):
            if 0x30 + i in table.cmap:
                assert name + '.tf' in f.getGlyphOrder(), name
                table.cmap[0x30 + i] = name + '.tf'
    f.save(dst)


def main() -> None:
    src_dir, out_dir = Path(sys.argv[1]), Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)
    for face in FACES:
        bake(src_dir / f'{face}.ttf', out_dir / f'{face}-tnum.ttf')
        print('baked', face)


if __name__ == '__main__':
    main()

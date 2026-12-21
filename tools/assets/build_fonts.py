#!/usr/bin/env python3
"""Generate LVGL bitmap fonts (C sources) from the baked Inter TTFs.

    build_fonts.py <baked-dir> <out-dir>

Sizes and weights follow docs/design/04-fonts.md: five text sizes in two weights,
an ambient-clock face, and Inter Display variants of the large sizes for comparison.
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CONV = HERE / 'node_modules' / '.bin' / 'lv_font_conv'

# ASCII, Latin-1, Latin Extended-A, typographic punctuation, arrows, minus, check mark.
TEXT = ('0x20-0x7E,0xA0-0xFF,0x100-0x17F,0x2013-0x2014,0x2018-0x201D,0x2022,0x2026,'
        '0x20AC,0x2190-0x2193,0x2212,0x2713')
CLOCK = '0x20,0x30-0x3A,0x41,0x4D,0x50'          # space, digits, ':', 'A', 'M', 'P'

JOBS = []
for size in (22, 26, 32, 40, 56):
    JOBS.append((f'tab5_inter_m_{size}', 'Inter-Medium', size, TEXT))
    JOBS.append((f'tab5_inter_b_{size}', 'Inter-Bold', size, TEXT))
for size in (40, 56):                              # Display optical size, for comparison on device
    JOBS.append((f'tab5_disp_b_{size}', 'InterDisplay-Bold', size, TEXT))
JOBS.append(('tab5_clock_m_210', 'Inter-Medium', 210, CLOCK))
JOBS.append(('tab5_clock_disp_210', 'InterDisplay-Medium', 210, CLOCK))


def main() -> None:
    baked, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    total = 0
    for name, face, size, rng in JOBS:
        dst = out / f'{name}.c'
        subprocess.run([str(CONV), '--bpp', '4', '--size', str(size), '--no-compress',
                        '--font', str(baked / f'{face}-tnum.ttf'), '-r', rng,
                        '--format', 'lvgl', '--lv-font-name', name, '--lv-include', 'lvgl.h',
                        '-o', str(dst)], check=True)
        total += dst.stat().st_size
        print(f'{name:24s} {dst.stat().st_size // 1024:5d} KB source')
    print('total C source', total // 1024, 'KB')


if __name__ == '__main__':
    main()

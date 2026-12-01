"""Export the schematic for reading outside KiCad: `cryocooler-schematic.pdf`
(every sheet, vector) and one PNG per sheet in `schematic/`, numbered in page
order. Run after `gen_schematic.py`.

Usage: python3 export_schematic.py [dpi]      (default 200)
Needs kicad-cli (KiCad 10) and Ghostscript (`gs`).
"""

import subprocess
import sys
from pathlib import Path

import gen_schematic

KICAD_DIR = Path(__file__).resolve().parent.parent
KICAD_CLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
PDF = KICAD_DIR / 'cryocooler-schematic.pdf'
IMAGES = KICAD_DIR / 'schematic'


def main(dpi=200):
    subprocess.run(
        [KICAD_CLI, 'sch', 'export', 'pdf', '-o', str(PDF), 'cryocooler.kicad_sch'],
        cwd=KICAD_DIR, check=True, capture_output=True,
    )
    # kicad-cli leaves a project lock behind
    (KICAD_DIR / '~cryocooler.kicad_pro.lck').unlink(missing_ok=True)
    IMAGES.mkdir(exist_ok=True)
    for old in IMAGES.glob('*.png'):
        old.unlink()
    # pages follow the root's sheet blocks, which are added in SHEETS order
    stems = ['cryocooler'] + [stem for _title, stem, _builder, _paper in gen_schematic.SHEETS]
    for page, stem in enumerate(stems, start=1):
        subprocess.run(
            ['gs', '-q', '-dNOPAUSE', '-dBATCH', '-sDEVICE=png16m', f'-r{dpi}',
             '-dTextAlphaBits=4', '-dGraphicsAlphaBits=4',
             f'-dFirstPage={page}', f'-dLastPage={page}',
             f'-sOutputFile={IMAGES / f"{page:02d}-{stem}.png"}', str(PDF)],
            check=True,
        )
    print(f'wrote {PDF.name} and {len(stems)} PNGs at {dpi} dpi in {IMAGES.name}/')


if __name__ == '__main__':
    main(*(int(argument) for argument in sys.argv[1:2]))

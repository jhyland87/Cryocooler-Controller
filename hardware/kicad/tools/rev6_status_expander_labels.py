"""One-off (rev 6): moves the silk labels that the status expander swap displaced.
Run once with KiCad's Python from hardware/kicad, after rev6_status_expander_board.py.
"""
import pcbnew

MM = pcbnew.FromMM
# label text -> (x, y, back side)
MOVES = {
    'U25': (88.6, 17.6, True),
    'C35': (85.62, 17.7, True),
    'JP1 SG 3V3': (93.05, 12.05, True),
    'C48': (47.37, 29.58, False),
    'R94': (58.08, 47.98, False),
}


def main():
    board = pcbnew.LoadBoard('cryocooler.kicad_pcb')
    for label in board.GetDrawings():
        if label.Type() != pcbnew.PCB_TEXT_T or label.GetText() not in MOVES:
            continue
        x, y, bottom = MOVES[label.GetText()]
        label.SetLayer(pcbnew.B_SilkS if bottom else pcbnew.F_SilkS)
        label.SetMirrored(bottom)
        label.SetPosition(pcbnew.VECTOR2I(MM(x), MM(y)))
        if label.GetText() == 'JP1 SG 3V3':  # narrower, to fit between the chip and R1's label
            label.SetTextSize(pcbnew.VECTOR2I(MM(0.6), MM(0.8)))
    board.Save('cryocooler.kicad_pcb')


if __name__ == '__main__':
    main()

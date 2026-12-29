"""Silk labels for the rev 6 USB PD parts and the indicator column, in the board's
label style (0.8 mm, 0.1 mm stroke). Removes the labels the moved LEDs left behind
and hides the new parts' reference fields. One-off: do not re-run.

Usage: rev6_pd_labels.py board.kicad_pcb (edits in place)
"""
import sys

import pcbnew

MM = pcbnew.FromMM
X0 = 181.5  # LED column
# reference (left of the row, right-aligned), name (right of the row, left-aligned), y
ROWS = (('D13', 'STATE', 5.0), ('D7', 'STATUS', 8.0), ('D11', '+15V', 10.4), ('D12', '-15V', 12.8),
        ('D2', 'AMP', 15.2), ('D3', 'RELAY', 17.6), ('D122', '3V3', 20.0), ('D6', 'ALERT', 22.4),
        ('D121', 'PD 12V', 24.8))
REF_X, NAME_X = X0 - 3.6, X0 + 4.6
# (text, layer, x, y) of labels left where a moved part used to be
STALE = (('R61', 'F.Silkscreen', 78.14, 67.62), ('D13 STATE', 'F.Silkscreen', 118.77, 11.55),
         ('R83', 'F.Silkscreen', 169.61, 20.35), ('R84', 'F.Silkscreen', 170.1, 15.13),
         ('D12 -15V', 'F.Silkscreen', 170.85, 11.78), ('R403', 'F.Silkscreen', 171.35, 26.08),
         ('D11 +15V', 'F.Silkscreen', 172.57, 23.15), ('R60', 'F.Silkscreen', 201.53, 25.4),
         ('D3 COMP', 'F.Silkscreen', 71.94, 66.92), ('R401', 'B.Silkscreen', 23.72, 66.69),
         ('R85', 'B.Silkscreen', 113.75, 11.94), ('R405', 'B.Silkscreen', 170.85, 23.42))
# text -> (x, y, bottom side)
LABELS = {
    'U125 USB PD': (108.5, 54.3, False),
    'U126': (100.65, 72.0, True),
    'Q105': (98.25, 65.9, True),
    'D119': (49.4, 51.8, True),
    'D120': (58.0, 46.6, True),
}
HIDE = ('U125', 'U126', 'Q105', 'D119', 'D120', 'D121', 'D122') + tuple(
    f'C{n}' for n in range(455, 463)) + tuple(f'R{n}' for n in range(696, 712))


def add_label(board, keep, text, x, y, bottom=False, align=None):
    label = pcbnew.PCB_TEXT(board)
    label.SetText(text)
    label.SetLayer(pcbnew.B_SilkS if bottom else pcbnew.F_SilkS)
    label.SetPosition(pcbnew.VECTOR2I(MM(x), MM(y)))
    label.SetTextSize(pcbnew.VECTOR2I(MM(0.7), MM(0.8)))
    label.SetTextThickness(MM(0.1))
    label.SetMirrored(bottom)
    if align is not None:
        label.SetHorizJustify(align)
    board.Add(label)
    keep.append(label)


def main():
    path = sys.argv[1]
    board = pcbnew.LoadBoard(path)
    keep = []
    for item in list(board.GetDrawings()):
        if item.Type() != pcbnew.PCB_TEXT_T:
            continue
        where = item.GetPosition()
        for text, layer, x, y in STALE:
            if (item.GetText() == text and board.GetLayerName(item.GetLayer()) == layer
                    and abs(where.x / 1e6 - x) < 0.05 and abs(where.y / 1e6 - y) < 0.05):
                keep.append(item)
                board.Remove(item)
    for item in board.GetDrawings():  # J1's label moves clear of C462
        if item.Type() == pcbnew.PCB_TEXT_T and item.GetText() == 'J1 USB':
            item.SetPosition(pcbnew.VECTOR2I(item.GetPosition().x, MM(66.6)))
    shifts = {'I/O CHANNELS': 1.3}  # clear of U125's group
    for item in list(board.GetDrawings()):
        if item.Type() != pcbnew.PCB_TEXT_T:
            continue
        if item.GetText() in ('R23', 'R24'):
            keep.append(item)
            board.Remove(item)
        elif item.GetText() in shifts and item.GetLayer() == pcbnew.F_SilkS:
            where = item.GetPosition()
            item.SetPosition(pcbnew.VECTOR2I(where.x + MM(shifts[item.GetText()]), where.y))
    for ref in HIDE:
        board.FindFootprintByReference(ref).Reference().SetVisible(False)
    for ref, name, y in ROWS:
        add_label(board, keep, ref, REF_X, y, align=pcbnew.GR_TEXT_H_ALIGN_RIGHT)
        add_label(board, keep, name, NAME_X, y, align=pcbnew.GR_TEXT_H_ALIGN_LEFT)
    for text, (x, y, bottom) in LABELS.items():
        add_label(board, keep, text, x, y, bottom)
    board.Save(path)


if __name__ == '__main__':
    main()

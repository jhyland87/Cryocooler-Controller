"""One-off (rev 6): CYPD3177 FAULT to a red LED in the indicator column and to
expander GP7. Run once with KiCad's Python from hardware/kicad, then
`gen_pcb.py link`, route the open nets and DRC.
"""
import pcbnew

import pcbmodels
import pcbnetlist
from rev6_pd_labels import add_label
from spi_expander_board import KEEP, add_part, clear_copper_under, net_of

X0 = 181.5
# ref -> (x, y, rotation, bottom side)
NEW_PARTS = {
    'D123': (X0, 27.2, 0, False),
    'R714': (X0 + 2.2, 27.2, 180, False),
    'R712': (92.25, 24.5, 90, True),
    'R713': (93.75, 23.5, 0, True),
}
REPIN = (('U125', '9'), ('U25', '16'))


def main():
    parts, nets = pcbnetlist.load_netlist()
    pin_net = {(ref, pin): name for name, nodes in nets.items() for ref, pin in nodes}
    board = pcbnew.LoadBoard('cryocooler.kicad_pcb')
    for ref, spot in NEW_PARTS.items():
        footprint = add_part(board, ref, parts[ref], spot)
        pcbmodels.attach_missing_models(footprint)
        footprint.Reference().SetVisible(False)
        for pad in footprint.Pads():
            pad.SetNet(net_of(board, pin_net[(ref, pad.GetNumber())]))
        print(ref, 'cleared', sorted(clear_copper_under(board, footprint)))
    for ref, pin in REPIN:
        for pad in board.FindFootprintByReference(ref).Pads():
            if pad.GetNumber() == pin:
                pad.SetNet(net_of(board, pin_net[(ref, pin)]))
    # the user's vendor model replaces the stock QFN body on U125
    pcbmodels.attach_missing_models(board.FindFootprintByReference('U125'))
    add_label(board, KEEP, 'D123', X0 - 1.17, 27.2, align=pcbnew.GR_TEXT_H_ALIGN_RIGHT)  # R96's outline is in the way further left
    add_label(board, KEEP, 'NO PD', X0 + 4.6, 27.2, align=pcbnew.GR_TEXT_H_ALIGN_LEFT)
    for text in board.GetDrawings():  # narrower, to fit between R96's outline and the LED
        if text.Type() == pcbnew.PCB_TEXT_T and text.GetText() == 'D123':
            text.SetTextSize(pcbnew.VECTOR2I(pcbnew.FromMM(0.6), pcbnew.FromMM(0.8)))
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save('cryocooler.kicad_pcb')


if __name__ == '__main__':
    main()

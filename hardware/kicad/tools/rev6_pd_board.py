"""Brings the rev 6 USB PD change to the routed board. One-off: do not re-run.

    rev6_pd_board.py sync  board.kicad_pcb   nets, values, R23/R24 out
    rev6_pd_board.py place board.kicad_pcb   new parts in (then route and DRC)

`sync` splits the old VBUS net at the jack (raw `USB_VBUS` stays on J1 and C63, the
rest becomes `USB_5V`) and cuts the +12V feed to the 5 V buck, whose input island
becomes `+5V_BUCK_IN`. Run `gen_pcb.py link` and DRC after `place`.
"""
import sys

import pcbnew

import pcbmodels
import pcbnetlist
from spi_expander_board import KEEP, add_part, clear_copper_under, net_of

MM = pcbnew.FromMM
COPPER = (pcbnew.F_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu, pcbnew.B_Cu)
GONE = ('R23', 'R24')
RIP_NETS = ('Net-(J1-CC1)', 'Net-(J1-CC2)')
# (net, layer, start, end) of the segments that are cut out
CUTS = (
    ('/USB_VBUS', 'B.Cu', (108.469, 70.497), (108.469, 71.777)),
    ('/USB_VBUS', 'In2.Cu', (109.072, 72.205), (109.072, 71.84)),
    ('/USB_VBUS', 'In2.Cu', (109.072, 71.84), (109.396, 71.515)),
    ('/USB_VBUS', 'In2.Cu', (109.396, 71.515), (108.348, 70.467)),
    ('+12V', 'B.Cu', (47.9, 48.15), (50.2, 50.45)),
    ('+12V', 'B.Cu', (50.2, 50.45), (50.2, 50.5)),
    ('+12V', 'B.Cu', (50.2, 50.5), (51.0, 51.3)),
)
# copper reached from this pad takes the pad's new net
FLOODS = (('U28', '6'), ('U2', '5'), ('U15', '2'))
# U2's B.Cu stub joins the In2 run to the mux through one new via
JOIN_VIA = ('/USB_5V', (108.469, 70.497))
JOIN_TRACK = ('/USB_5V', 'In2.Cu', (108.348, 70.467), (108.469, 70.497), 0.3)

# ref -> (x, y, rotation, bottom side)
NEW_PARTS = {
    'C455': (110.6, 52.6, 0, False),
    'C456': (112.8, 49.2, 0, False),
    'C457': (106.4, 42.2, 0, False),
    'C458': (108.4, 42.2, 0, False),
    'C459': (112.8, 47.6, 0, False),
    'C460': (105.0, 61.8, 0, True),
    'C461': (103.75, 72.75, 180, True),
    'C462': (107.0, 69.0, 0, False),
    'D119': (49.4, 49.7, 0, True),
    'D120': (58.0, 44.5, 0, True),
    'D121': (137, 12.8, 0, False),
    'D122': (137, 10.4, 0, False),
    'Q105': (98.25, 68.75, 180, True),
    'R696': (110.22, 45.0, 0, False),
    'R697': (112.18, 45.0, 0, False),
    'R698': (108.42, 43.6, 0, False),
    'R699': (110.38, 43.6, 0, False),
    'R700': (105.32, 45.0, 0, False),
    'R701': (107.28, 45.0, 0, False),
    'R702': (105.2, 48.3, 270, False),
    'R703': (105.2, 50.4, 90, False),
    'R704': (106.3, 52.6, 0, False),
    'R705': (106.4, 43.6, 180, False),
    'R706': (103.5, 66.5, 180, True),
    'R707': (101.0, 65.0, 180, True),
    'R708': (139.2, 12.8, 0, False),
    'R709': (101.75, 69.0, 270, False),
    'R710': (105.25, 69.75, 0, True),
    'R711': (139.2, 10.4, 0, False),
    'U125': (108.5, 49.0, 270, False),
    'U126': (102.75, 69.0, 180, True),
}


def near(point, xy):
    return abs(point.x - MM(xy[0])) < 2000 and abs(point.y - MM(xy[1])) < 2000


def flood(board, pad, net):
    """Renames the tracks and vias connected to a pad (by shared end points)."""
    tracks = [t for t in board.GetTracks() if t.GetNetCode() != net.GetNetCode()]
    old = pad.GetNetCode()
    seen = []
    count, grew = 0, True
    box = pad.GetBoundingBox()
    while grew:
        grew = False
        for item in tracks:
            if item.GetNetCode() != old:
                continue
            via = item.Type() == pcbnew.PCB_VIA_T
            ends = [item.GetPosition()] if via else [item.GetStart(), item.GetEnd()]
            layers = None if via else item.GetLayer()

            def touches(p):
                on_pad = box.Contains(p) and (via or pad.IsOnLayer(layers))
                return on_pad or any(abs(p.x - x) < 2000 and abs(p.y - y) < 2000
                                     and (via or layer == layers) for x, y, layer in seen)

            if not any(touches(p) for p in ends):
                continue
            item.SetNet(net)
            count += 1
            grew = True
            for p in ends:
                for layer in (COPPER if via else [layers]):
                    seen.append((p.x, p.y, layer))
    return count


def sync(board, parts, pin_net):
    for ref in GONE:
        footprint = board.FindFootprintByReference(ref)
        KEEP.append(footprint)
        board.Remove(footprint)
    for item in list(board.GetTracks()):
        if item.GetNetname() in RIP_NETS:
            KEEP.append(item)
            board.Remove(item)
    for net, layer, start, end in CUTS:
        found = [t for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T
                 and t.GetNetname() == net and board.GetLayerName(t.GetLayer()) == layer
                 and ((near(t.GetStart(), start) and near(t.GetEnd(), end))
                      or (near(t.GetStart(), end) and near(t.GetEnd(), start)))]
        assert len(found) == 1, (net, layer, start, end, len(found))
        KEEP.append(found[0])
        board.Remove(found[0])
    for footprint in board.GetFootprints():
        ref = footprint.GetReference()
        if ref in parts and footprint.GetValue() != parts[ref]['value']:
            print('value', ref, footprint.GetValue(), '->', parts[ref]['value'])
            footprint.SetValue(parts[ref]['value'])
        for pad in footprint.Pads():
            name = pin_net.get((ref, pad.GetNumber()))
            if name is None or name == pad.GetNetname():
                continue
            net = net_of(board, name)
            reached = flood(board, pad, net) if (ref, pad.GetNumber()) in FLOODS else 0
            print('net', ref, pad.GetNumber(), pad.GetNetname(), '->', name, 'copper', reached)
            pad.SetNet(net)
    name, (x, y) = JOIN_VIA
    via = pcbnew.PCB_VIA(board)
    via.SetPosition(pcbnew.VECTOR2I(MM(x), MM(y)))
    via.SetWidth(MM(0.45))
    via.SetDrill(MM(0.2))
    via.SetNet(net_of(board, name))
    board.Add(via)
    KEEP.append(via)
    name, layer, start, end, width = JOIN_TRACK
    track = pcbnew.PCB_TRACK(board)
    track.SetStart(pcbnew.VECTOR2I(MM(start[0]), MM(start[1])))
    track.SetEnd(pcbnew.VECTOR2I(MM(end[0]), MM(end[1])))
    track.SetWidth(MM(width))
    track.SetLayer(board.GetLayerID(layer))
    track.SetNet(net_of(board, name))
    board.Add(track)
    KEEP.append(track)


def place(board, parts, pin_net):
    new = [add_part(board, ref, parts[ref], spot) for ref, spot in NEW_PARTS.items()]
    cleared = set()
    for footprint in new:
        pcbmodels.attach_missing_models(footprint)
        for pad in footprint.Pads():
            name = pin_net.get((footprint.GetReference(), pad.GetNumber()))
            if name:
                pad.SetNet(net_of(board, name))
        cleared |= clear_copper_under(board, footprint)
    print('tracks cleared on nets:', sorted(cleared))


def main():
    mode, path = sys.argv[1], sys.argv[2]
    parts, nets = pcbnetlist.load_netlist()
    pin_net = {(ref, pin): name for name, nodes in nets.items() for ref, pin in nodes}
    board = pcbnew.LoadBoard(path)
    {'sync': sync, 'place': place}[mode](board, parts, pin_net)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save(path)


if __name__ == '__main__':
    main()

"""One-off (rev 6): U25 becomes an MCP23S17 status expander on the back at
(86.5, 12), turned so each side faces the nets it reads, with its capacitor,
the PD_FAULT resistors and the three new pull-ups. The local copper is drawn
here by hand; the four long new nets are left for the router. Run once with
KiCad's Python from hardware/kicad (PYTHONPATH=tools), then `gen_pcb.py link`,
route the open nets and DRC.
"""
import math

import pcbnew

import pcbmodels
import pcbnetlist
from spi_expander_board import KEEP, MM, add_part, net_of, place, replace_part

CHIP = (86.5, 12.0, 90, True)
# ref -> (x, y, bottom side, rotations to try, net of the pad that faces the anchor, anchor)
PASSIVES = {
    'C35': (85.62, 16.2, True, (0, 180), '+3V3', (85.85, 14.84)),
    # one row: the antenna keep-out ends 1.6 mm above the chip
    'R712': (89.6, 7.48, True, (0, 180), '/PD_FAULT', (88.45, 7.48)),
    'R713': (92.0, 7.48, True, (0, 180), '/PD_FAULT', (90.0, 7.48)),
    'R715': (83.5, 7.6, True, (0, 180), '/~{USB_5V_FLT}', (85.85, 9.16)),
    'R716': (50.49, 33.25, False, (90,), None, None),
    'R717': (56.73, 44.25, False, (180,), None, None),
}
REPIN = (('U126', '3'), ('U28', '8'), ('U16', '8'))

B, F = pcbnew.B_Cu, pcbnew.F_Cu
ALERT, READY, EXP_INT = '/~{INA239_ALERT}', '/~{IO_ADC_DRDY}', '/~{IO_EXP_INT}'
CT, INT, SELECT, FLT = '/~{AMBIENT_CT}', '/~{AMBIENT_INT}', '/~{EXPANDER_CS}', '/~{USB_5V_FLT}'
# the old chip's pad stubs, its supply and ground links, and the +3V3 link that
# crossed the new east fan-out: (net, layer, start, end)
RIP = (
    ('+3V3', B, (90.4, 15.05), (90.8, 15.05)), ('+3V3', B, (90.8, 15.05), (94.0, 11.85)),
    ('+3V3', F, (86.75, 18.5), (90.2, 15.05)), ('+3V3', F, (90.2, 15.05), (90.4, 15.05)),
    ('+3V3', B, (90.0, 21.95), (90.0, 22.75)), ('+3V3', B, (86.95, 19.85), (87.2, 19.6)),
    ('+3V3', B, (87.2, 19.6), (87.5, 19.6)), ('+3V3', B, (87.5, 19.6), (87.55, 19.55)),
    ('+3V3', B, (87.55, 19.55), (88.0, 19.55)), ('+3V3', B, (88.0, 19.55), (88.05, 19.5)),
    ('+3V3', B, (88.05, 19.5), (87.25, 19.5)),
    ('GND', B, (88.05, 20.0), (88.55, 20.0)), ('GND', B, (88.05, 20.5), (88.55, 20.0)),
    ('GND', B, (88.55, 20.0), (90.0, 20.0)), ('GND', B, (90.5, 20.5), (90.0, 20.0)),
    ('GND', B, (90.5, 21.95), (90.5, 20.5)), ('GND', F, (90.96, 20.96), (90.0, 20.0)),
    ('GND', F, (90.96, 21.95), (90.96, 20.96)),
    ('/PGP_15V', B, (90.96, 17.25), (90.5, 17.71)), ('/PGP_15V', B, (90.5, 17.71), (90.5, 18.05)),
    ('/PGP_15V', B, (94.86, 17.25), (90.96, 17.25)),
    ('/PGN_15V', B, (94.82, 17.93), (91.12, 17.93)), ('/PGN_15V', B, (91.12, 17.93), (91.0, 18.05)),
    (INT, B, (91.95, 19.0), (103.87, 19.0)),
    (CT, B, (92.79, 19.32), (92.6, 19.5)), (CT, B, (92.6, 19.5), (91.95, 19.5)),
    (CT, B, (103.52, 19.32), (92.79, 19.32)),
    (EXP_INT, B, (91.95, 20.0), (93.52, 20.0)), (READY, B, (91.95, 20.5), (93.04, 20.5)),
    (ALERT, B, (91.95, 21.81), (91.95, 21.0)), (ALERT, B, (90.55, 23.21), (91.95, 21.81)),
    (SELECT, B, (87.53, 19.0), (87.28, 18.75)), (SELECT, B, (88.05, 19.0), (87.53, 19.0)),
    ('SPI_MISO', B, (87.44, 21.67), (88.05, 21.06)), ('SPI_MISO', B, (88.05, 21.06), (88.05, 21.0)),
    ('SPI_MISO', B, (80.94, 28.17), (87.44, 21.67)),
    ('SPI_MOSI', B, (88.67, 21.62), (88.37, 21.62)), ('SPI_MOSI', B, (89.0, 21.95), (88.67, 21.62)),
    ('SPI_MOSI', B, (89.0, 21.95), (88.25, 21.95)),
    ('SPI_SCK', B, (88.59, 22.59), (89.19, 22.59)), ('SPI_SCK', B, (89.19, 22.59), (89.5, 22.28)),
    ('SPI_SCK', B, (89.5, 22.28), (89.5, 21.95)),
)
RIP_VIAS = (('+3V3', (90.4, 15.05)), ('GND', (90.0, 20.0)))
# new copper: (net, layer, width, points)
PATHS = (
    # east side: the seven existing inputs come up as one bundle, the most
    # southerly arrival on the inside column
    (ALERT, B, 0.15, ((90.55, 23.21), (91.56, 22.2), (91.95, 21.81))),
    (ALERT, B, 0.15, ((91.56, 22.2), (90.3, 22.2), (90.1, 22.0), (90.1, 14.15), (89.9, 13.95), (89.34, 13.95))),
    (READY, B, 0.15, ((93.04, 20.5), (90.6, 20.5), (90.4, 20.3), (90.4, 13.5), (90.2, 13.3), (89.34, 13.3))),
    (EXP_INT, B, 0.15, ((93.52, 20.0), (90.9, 20.0), (90.7, 19.8), (90.7, 12.85), (90.5, 12.65), (89.34, 12.65))),
    (CT, B, 0.15, ((103.52, 19.32), (91.2, 19.32), (91.0, 19.12), (91.0, 12.2), (90.8, 12.0), (89.34, 12.0))),
    (INT, B, 0.15, ((103.87, 19.0), (91.5, 19.0), (91.3, 18.8), (91.3, 11.55), (91.1, 11.35), (89.34, 11.35))),
    ('/PGN_15V', B, 0.15, ((94.82, 17.93), (91.8, 17.93), (91.6, 17.73), (91.6, 10.9), (91.4, 10.7), (89.34, 10.7))),
    ('/PGP_15V', B, 0.15, ((94.86, 17.25), (92.1, 17.25), (91.9, 17.05), (91.9, 10.25), (91.7, 10.05), (89.34, 10.05))),
    # south side: chip select, supply and decoupling
    (SELECT, B, 0.15, ((87.28, 18.75), (84.9, 18.75), (84.55, 18.4), (84.55, 14.84))),
    ('+3V3', B, 0.2, ((85.85, 14.84), (85.85, 15.95), (86.1, 16.2))),
    ('+3V3', B, 0.3, ((88.75, 16.75), (86.65, 16.75), (86.1, 16.2))),
    ('+3V3', F, 0.3, ((86.75, 18.5), (88.5, 16.75), (88.75, 16.75))),
    ('GND', B, 0.2, ((85.2, 13.9), (85.2, 16.14), (85.14, 16.2))),
    # west side: SPI down to the bus, address pins to the ground pad, RESET high
    ('SPI_SCK', B, 0.15, ((83.66, 13.95), (83.1, 13.95), (82.9, 14.15), (82.9, 20.65), (83.1, 20.85),
                          (88.95, 20.85), (89.15, 21.05), (89.15, 22.03), (88.59, 22.59))),
    ('SPI_MOSI', B, 0.15, ((83.66, 13.3), (82.8, 13.3), (82.6, 13.5), (82.6, 21.0), (82.8, 21.2),
                           (87.95, 21.2), (88.37, 21.62), (88.37, 21.83), (88.25, 21.95))),
    ('SPI_MISO', B, 0.15, ((83.66, 12.65), (82.5, 12.65), (82.3, 12.85), (82.3, 26.81))),
    ('SPI_MISO', B, 0.15, ((80.94, 28.17), (82.3, 26.81), (87.44, 21.67))),
    ('GND', B, 0.2, ((83.66, 12.0), (84.6, 12.0))),
    ('GND', B, 0.2, ((83.66, 11.35), (84.6, 11.35))),
    ('GND', B, 0.2, ((83.66, 10.7), (84.6, 10.7))),
    ('+3V3', B, 0.2, ((83.66, 10.05), (82.6, 10.05), (82.6, 8.02), (83.02, 7.6))),
    # north side: the guard fault with its pull-up, PD_FAULT with its two resistors
    (FLT, B, 0.15, ((85.85, 9.16), (85.85, 7.95), (85.5, 7.6), (84.01, 7.6), (84.01, 8.8))),
    ('/PD_FAULT', B, 0.15, ((88.45, 9.16), (88.45, 7.48), (89.09, 7.48))),
    ('/PD_FAULT', B, 0.15, ((88.45, 8.3), (91.49, 8.3), (91.49, 7.48))),
    ('/USB Power Input/PD_FAULT_OUT', B, 0.15, ((90.11, 7.48), (90.62, 7.48), (90.8, 7.3))),
    ('GND', B, 0.2, ((92.41, 7.48), (92.89, 7.0), (93.0, 7.0))),
)
# the two ground vias sit in the chip's centre pad, as the old chip's did
VIAS = (('+3V3', (88.75, 16.75)), ('+3V3', (82.6, 8.8)), ('GND', (85.6, 12.4)), ('GND', (87.4, 12.4)),
        ('/USB Power Input/PD_FAULT_OUT', (90.8, 7.3)), ('GND', (93.0, 7.0)),
        (FLT, (84.01, 8.8)))


def same(a, b):
    return abs(a[0] - b[0]) < 0.02 and abs(a[1] - b[1]) < 0.02


def ends(track):
    return ((track.GetStart().x / 1e6, track.GetStart().y / 1e6),
            (track.GetEnd().x / 1e6, track.GetEnd().y / 1e6))


def rip(board):
    for track in list(board.GetTracks()):
        net = track.GetNetname()
        if track.Type() == pcbnew.PCB_VIA_T:
            spot = (track.GetPosition().x / 1e6, track.GetPosition().y / 1e6)
            hit = any(net == name and same(spot, at) for name, at in RIP_VIAS)
        else:
            a, b = ends(track)
            hit = any(net == name and track.GetLayer() == layer
                      and ((same(a, p) and same(b, q)) or (same(a, q) and same(b, p)))
                      for name, layer, p, q in RIP)
        if hit:
            KEEP.append(track)
            board.Remove(track)


def draw(board):
    template = next(t for t in board.GetTracks()
                    if t.Type() == pcbnew.PCB_VIA_T and t.GetNetname() == '+3V3'
                    and abs(t.GetWidth(F) - MM(0.45)) < 10)
    for name, layer, width, points in PATHS:
        for start, end in zip(points, points[1:]):
            track = pcbnew.PCB_TRACK(board)
            track.SetStart(pcbnew.VECTOR2I(MM(start[0]), MM(start[1])))
            track.SetEnd(pcbnew.VECTOR2I(MM(end[0]), MM(end[1])))
            track.SetWidth(MM(width))
            track.SetLayer(layer)
            track.SetNet(net_of(board, name))
            board.Add(track)
            KEEP.append(track)
    for name, spot in VIAS:
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(pcbnew.VECTOR2I(MM(spot[0]), MM(spot[1])))
        via.SetWidth(F, template.GetWidth(F))
        via.SetDrill(template.GetDrill())
        via.SetLayerPair(F, B)
        via.SetNet(net_of(board, name))
        board.Add(via)
        KEEP.append(via)


def facing(footprint, x, y, bottom, rotations, pin_net, net, anchor):
    """Places the part at the rotation that puts its pad on `net` nearest the anchor."""
    best = None
    for rotation in rotations:
        place(footprint, x, y, rotation, bottom)
        if net is None:
            return
        pad = next(p for p in footprint.Pads()
                   if pin_net[(footprint.GetReference(), p.GetNumber())] == net)
        gap = math.hypot(pad.GetPosition().x / 1e6 - anchor[0], pad.GetPosition().y / 1e6 - anchor[1])
        if best is None or gap < best[0]:
            best = (gap, rotation)
    place(footprint, x, y, best[1], bottom)


def main():
    parts, nets = pcbnetlist.load_netlist()
    pin_net = {(ref, pin): name for name, nodes in nets.items() for ref, pin in nodes}
    board = pcbnew.LoadBoard('cryocooler.kicad_pcb')
    changed = [replace_part(board, 'U25', parts['U25'], CHIP)]
    for ref, (x, y, bottom, rotations, net, anchor) in PASSIVES.items():
        footprint = board.FindFootprintByReference(ref)
        if footprint is None:
            footprint = add_part(board, ref, parts[ref], (x, y, rotations[0], bottom))
        facing(footprint, x, y, bottom, rotations, pin_net, net, anchor)
        changed.append(footprint)
    for footprint in changed:
        ref = footprint.GetReference()
        pcbmodels.attach_missing_models(footprint)
        footprint.Reference().SetVisible(False)
        for pad in footprint.Pads():
            name = pin_net.get((ref, pad.GetNumber()))
            pad.SetNet(net_of(board, name) if name else None)
    for ref, pin in REPIN:
        for pad in board.FindFootprintByReference(ref).Pads():
            if pad.GetNumber() == pin:
                pad.SetNet(net_of(board, pin_net[(ref, pin)]))
    rip(board)
    draw(board)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save('cryocooler.kicad_pcb')


if __name__ == '__main__':
    main()

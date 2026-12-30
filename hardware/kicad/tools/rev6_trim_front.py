"""One-off (rev 6): move the U5A gain trim R92 (1206 / Bourns 3313J) and R35 to the front.

Run once with KiCad's Python from hardware/kicad. Re-routes the three nets on F.Cu.
"""
import pcbnew
from rev6_pd_labels import add_label

MM, mm = pcbnew.FromMM, pcbnew.ToMM
OUT, MID, INV = 'Net-(C85-Pad2)', 'Net-(R35-Pad2)', 'Net-(U5A--)'
PLACE = {'R92': (181.9, 33.4, 0), 'R35': (176.0, 37.6, 90)}
# (net, layer, end, end) of tracks that go away
RIP = [(OUT, 'F.Cu', (178.085, 38.13), (175.65, 35.695)), (OUT, 'F.Cu', (179.35, 38.13), (178.085, 38.13)),
       (OUT, 'B.Cu', (180.65, 36.58), (180.65, 38.13)), (OUT, 'B.Cu', (179.3, 35.23), (180.65, 36.58)),
       (MID, 'B.Cu', (176.55, 38.13), (175.35, 39.33)), (MID, 'B.Cu', (177.95, 38.13), (176.55, 38.13)),
       (INV, 'B.Cu', (175.35, 40.35), (176.35, 41.35))]
ROUTES = [(OUT, [(181.803, 36.3), (181.803, 38.13)]),
          (OUT, [(183.25, 33.4), (183.25, 34.95), (181.9, 36.3)]),          # joins the two pad 2 lands
          (OUT, [(182.9, 33.4), (182.9, 31.4), (182.5, 31.0), (177.5, 31.0), (176.7, 31.8), (176.7, 35.1),
                 (176.105, 35.695), (175.65, 35.695)]),
          (MID, [(176.0, 37.09), (179.69, 33.4), (180.55, 33.4)]),
          (INV, [(176.0, 38.11), (176.0, 38.6), (176.55, 39.15)])]


def near(p, q):
    return abs(mm(p.x) - q[0]) < 0.003 and abs(mm(p.y) - q[1]) < 0.003


def main():
    board = pcbnew.LoadBoard('cryocooler.kicad_pcb')
    keep = []
    for ref, (x, y, rot) in PLACE.items():
        fp = board.FindFootprintByReference(ref)
        if fp.IsFlipped():
            fp.Flip(fp.GetPosition(), False)
        fp.SetPosition(pcbnew.VECTOR2I(MM(x), MM(y)))
        fp.SetOrientationDegrees(rot)
    for net, layer, a, b in RIP:
        hit = [t for t in board.GetTracks() if t.Type() != pcbnew.PCB_VIA_T and t.GetNetname() == net
               and board.GetLayerName(t.GetLayer()) == layer
               and ((near(t.GetStart(), a) and near(t.GetEnd(), b)) or (near(t.GetStart(), b) and near(t.GetEnd(), a)))]
        if len(hit) != 1:
            raise SystemExit(f'expected one track {net} {a} {b}, found {len(hit)}')
        board.Remove(hit[0]); keep.append(hit[0])
    for net, pts in ROUTES:
        for a, b in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(pcbnew.VECTOR2I(MM(a[0]), MM(a[1]))); t.SetEnd(pcbnew.VECTOR2I(MM(b[0]), MM(b[1])))
            t.SetWidth(MM(0.15)); t.SetLayer(pcbnew.F_Cu); t.SetNet(board.FindNet(net))
            board.Add(t); keep.append(t)
    for d in list(board.GetDrawings()):
        if d.Type() == pcbnew.PCB_TEXT_T and d.GetText() in ('R35', 'R92', 'R36', 'U5 OUT') and 172 < mm(d.GetPosition().x) < 184:
            board.Remove(d); keep.append(d)
    left = pcbnew.GR_TEXT_H_ALIGN_LEFT
    add_label(board, keep, 'R35', 176.75, 36.55, align=left)
    add_label(board, keep, 'R36', 177.55, 37.8)
    add_label(board, keep, 'U5 OUT', 180.5, 39.0, align=left)
    add_label(board, keep, 'R92 GAIN', 184.6, 33.6, align=left)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save('cryocooler.kicad_pcb')


if __name__ == '__main__':
    main()

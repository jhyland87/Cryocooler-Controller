"""Tidies routed copper without changing what it connects.

Splits tracks at T-joints, drops pieces hidden under other same-net copper, turns
a track end that only overlaps another track into a T-joint, gives a signal track
that changes width mid-run one width, removes dead ends, loops and vias that join
nothing on signal nets, then refits each run between two anchors (pad, via,
junction, width change) with no bend over 90 degrees and the fewest 0 / 45 / 90
degree pieces that clear other copper. Pads, parts, layers and kept vias stay put,
and no power track gets narrower. Every change goes into a journal so it can be
put back. Run the DRC afterwards.

Usage: tidy_tracks.py board.kicad_pcb --report | --check   (read only)
       tidy_tracks.py board.kicad_pcb --plot DIR [--journal J]   (SVG per layer)
       tidy_tracks.py board.kicad_pcb --journal J [--layers F.Cu,..] [--nets A,..]
                      [--box x0,y0,x1,y1]   (edits in place, refills zones)
       tidy_tracks.py board.kicad_pcb --journal J --revert ID,ID,...
       tidy_tracks.py board.kicad_pcb --journal J --revert-near drc.json [--baseline base.json]
A reverted change is added to tidy_keep.json beside this script and never made again.
"""
import collections
import colorsys
import json
import math
import os
import re
import sys
from pathlib import Path

import pcbnew

MM = 1_000_000
CLEAR = 150_000  # every net class
FINE_VIA_CLEAR = 150_000  # the dru's 0.1 mm is for a 0.2 mm via against a pad only
EDGE_CLEAR = 500_000  # DRC allows 0.3 mm; a refit keeps new copper further in
ZONE_CLEAR = 500_000  # used when a zone's own clearance can't be read
HOLE_CLEAR_INNER, HOLE_CLEAR_OUTER, NPTH_CLEAR = 300_000, 200_000, 250_000
MASK_TEXT_CLEAR = 100_000
MAX_CLEAR = 510_000
BUCKET = MM
TOL = 2
OVERLAP = 5000  # copper has to overlap by this much to count as a joint by itself
PLANE_NETS = ('GND', '+3V3')  # pours that reshape around tracks
POUR_NETS = PLANE_NETS + ('ISO_GND',)  # their track ends and vias tie pours
FROZEN_CLASSES = ('Usb',)
LOOP_CLASSES = ('Default', 'Analog', 'Control', 'SPI')
SHORT = 300_000
MAX_SPAN = 40
PASSES = 6
ROUNDS = 25  # most a clean-up step repeats inside one pass
KEEP_FILE = Path(__file__).with_name('tidy_keep.json')  # changes that were put back
KEEP = []  # removed items, held so SWIG doesn't free them before the save
DIRS = {(1, 0): 0, (1, 1): 1, (0, 1): 2, (-1, 1): 3, (-1, 0): 4, (-1, -1): 5, (0, -1): 6, (1, -1): 7}


def xy(point):
    return (point.x, point.y)


def sign(value):
    return (value > 0) - (value < 0)


def point_segment(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    length2 = dx * dx + dy * dy
    if length2 == 0:
        return math.dist(p, a)
    t = max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / length2))
    return math.dist(p, (a[0] + t * dx, a[1] + t * dy))


def segments_cross(a, b, c, d):
    def side(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])

    return side(a, b, c) * side(a, b, d) < 0 and side(c, d, a) * side(c, d, b) < 0


def segment_segment(a, b, c, d):
    if segments_cross(a, b, c, d):
        return 0.0
    return min(point_segment(a, c, d), point_segment(b, c, d),
               point_segment(c, a, b), point_segment(d, a, b))


def inside_polygon(p, polygon):
    hit = False
    for (x0, y0), (x1, y1) in zip(polygon, polygon[1:] + polygon[:1]):
        if (y0 > p[1]) != (y1 > p[1]) and p[0] < x0 + (p[1] - y0) * (x1 - x0) / (y1 - y0):
            hit = not hit
    return hit


def segment_polygon(a, b, polygon):
    if inside_polygon(a, polygon) or inside_polygon(b, polygon):
        return 0.0
    return min(segment_segment(a, b, c, d) for c, d in zip(polygon, polygon[1:] + polygon[:1]))


def direction(a, b):
    """0-7 for a 0 / 45 / 90 degree leg, 8 for any other angle."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    if dx == 0 or dy == 0 or abs(dx) == abs(dy):
        return DIRS[(sign(dx), sign(dy))]
    return 8


def turn_angle(first, second):
    """Degrees between the directions of two legs."""
    ux, uy = first[1][0] - first[0][0], first[1][1] - first[0][1]
    vx, vy = second[1][0] - second[0][0], second[1][1] - second[0][1]
    return math.degrees(math.atan2(abs(ux * vy - uy * vx), ux * vx + uy * vy))


def step_cost(previous, leg, both_original):
    """(off-angle, bends over 90 degrees, pieces, 90 degree bends, length) a leg adds
    after `previous`, or None for a bend over 90 degrees the board doesn't already
    have. Compared in that order: a kept sharp bend costs more than an extra piece."""
    length = math.dist(*leg)
    off = int(direction(*leg) == 8)
    if previous is None:
        return (off, 0, 1, 0, length)
    angle = turn_angle(previous, leg)
    if angle < 0.01:
        return (0, 0, 0, 0, length)
    if angle > 91 and not both_original:
        return None
    return (off, int(angle > 91), 1, int(46 < angle <= 91), length)


def via_width(via):
    try:
        return via.GetWidth(pcbnew.F_Cu)
    except TypeError:
        return via.GetWidth()


def in_class(item, names):
    return any(name in names for name in item.GetNetClassName().split(','))


def chain_points(chain):
    return [xy(chain.CPoint(index)) for index in range(chain.PointCount())]


def polygons(poly_set):
    """Outlines and holes of a SHAPE_POLY_SET as point lists."""
    result = []
    for index in range(poly_set.OutlineCount()):
        result.append(chain_points(poly_set.Outline(index)))
        for hole in range(poly_set.HoleCount(index)):
            result.append(chain_points(poly_set.Hole(index, hole)))
    return result


def box_polygon(box):
    return [(box.GetLeft(), box.GetTop()), (box.GetRight(), box.GetTop()),
            (box.GetRight(), box.GetBottom()), (box.GetLeft(), box.GetBottom())]


class Index:
    """Copper and keep-out shapes of every net, bucketed by place, per layer."""

    def __init__(self):
        self.cells = collections.defaultdict(list)
        self.by_track = {}

    def add(self, layer, net, a, b, radius, clear, polygon=None, track=None):
        item = [net, a, b, radius, clear, polygon, True]
        points = polygon or (a, b)
        x0, x1 = min(p[0] for p in points) - radius, max(p[0] for p in points) + radius
        y0, y1 = min(p[1] for p in points) - radius, max(p[1] for p in points) + radius
        for cx in range(x0 // BUCKET, x1 // BUCKET + 1):
            for cy in range(y0 // BUCKET, y1 // BUCKET + 1):
                self.cells[(layer, cx, cy)].append(item)
        if track is not None:
            self.by_track.setdefault(track.m_Uuid.AsString(), []).append(item)

    def add_outline(self, layer, net, polygon, clear):
        for a, b in zip(polygon, polygon[1:] + polygon[:1]):
            self.add(layer, net, a, b, 0, clear)

    def remove(self, track):
        for item in self.by_track.pop(track.m_Uuid.AsString()):
            item[6] = False

    def item_of(self, track):
        return self.by_track[track.m_Uuid.AsString()][0]

    def clear(self, layer, net, a, b, half, own=()):
        """True if a leg of `net` keeps its distance from everything else, and its
        middle doesn't lie on other copper of its own net (`own` is the copper the
        leg replaces). Near its ends it may: that is where it joins."""
        length, trim, middle = math.dist(a, b), 6 * half, None
        if length > 2 * trim:
            ux, uy = (b[0] - a[0]) / length, (b[1] - a[1]) / length
            middle = ((a[0] + ux * trim, a[1] + uy * trim), (b[0] - ux * trim, b[1] - uy * trim))
        reach = int((half + MAX_CLEAR) // BUCKET) + 1
        steps = int(math.dist(a, b) // (BUCKET // 2)) + 1
        cells = set()
        for step in range(steps + 1):
            cx = (a[0] + (b[0] - a[0]) * step // steps) // BUCKET
            cy = (a[1] + (b[1] - a[1]) * step // steps) // BUCKET
            for ox in range(-reach, reach + 1):
                for oy in range(-reach, reach + 1):
                    cells.add((layer, cx + ox, cy + oy))
        seen = set()
        for cell in cells:
            for item in self.cells.get(cell, ()):
                if not item[6] or id(item) in seen:
                    continue
                seen.add(id(item))
                if item[0] == net:
                    if (middle and item[5] is None and not any(item is one for one in own)
                            and segment_segment(*middle, item[1], item[2]) < half + item[3] - TOL):
                        return False
                    continue
                polygon = item[5]
                gap = (segment_segment(a, b, item[1], item[2]) if polygon is None
                       else segment_polygon(a, b, polygon))
                if gap < half + item[3] + item[4] - TOL:
                    return False
        return True


class Piece:
    __slots__ = ('track', 'net', 'layer', 'a', 'b', 'width', 'pinned')

    def __init__(self, track):
        self.track = track
        self.net, self.layer, self.width = track.GetNetCode(), track.GetLayer(), track.GetWidth()
        self.a, self.b = xy(track.GetStart()), xy(track.GetEnd())
        self.pinned = track.IsLocked()  # pinned pieces are never changed

    def other(self, point):
        return self.b if point == self.a else self.a

    def spec(self):
        return [*self.a, *self.b, self.width]


class Run:
    def __init__(self, net, layer, points, pieces):
        self.net, self.layer, self.points, self.pieces = net, layer, points, pieces
        self.width = pieces[0].width
        self.length = sum(math.dist(p.a, p.b) for p in pieces)


class Journal:
    def __init__(self, path):
        self.path = path
        self.changes = []
        if path and os.path.exists(path):
            self.changes = json.load(open(path))['changes']
        self.first_new = len(self.changes)
        self.kept = json.loads(KEEP_FILE.read_text())['changes'] if KEEP_FILE.exists() else []

    @staticmethod
    def signature(kind, net, layer, removed, vias):
        return (kind, net, layer, frozenset(tuple(sorted((tuple(s[:2]), tuple(s[2:4])))) for s in removed),
                frozenset(tuple(via[:2]) for via in vias))

    def put_back(self, kind, net, layer, removed, vias):
        """True if this same change was made before and reverted (see KEEP_FILE)."""
        wanted = self.signature(kind, net, layer, removed, vias)
        return any(wanted == self.signature(change['kind'], change['net'], change['layer'],
                                            change['removed'], change['vias'])
                   for change in self.kept)

    def keep(self, changes):
        """Adds reverted changes to KEEP_FILE, so no later run makes them again."""
        self.kept += [{key: change[key] for key in ('kind', 'net', 'layer', 'removed', 'vias')}
                      for change in changes if change['removed'] or change['vias']]
        KEEP_FILE.write_text(json.dumps({'changes': self.kept}, indent=1) + '\n')

    def record(self, kind, net, layer, removed=(), added=(), vias=()):
        self.changes.append({'id': len(self.changes), 'kind': kind, 'net': net, 'layer': layer,
                             'removed': list(removed), 'added': list(added), 'vias': list(vias)})

    def save(self):
        if self.path:
            json.dump({'changes': self.changes}, open(self.path, 'w'))


class Tidy:
    def __init__(self, board, journal, layers=None, nets=None, box=None):
        self.board, self.journal = board, journal
        self.only_layers, self.only_nets, self.box = layers, nets, box
        self.cu = [layer for layer in (pcbnew.F_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu, pcbnew.B_Cu)
                   if board.IsLayerEnabled(layer)]
        self.pads = collections.defaultdict(list)
        for pad in board.GetPads():
            self.pads[pad.GetNetCode()].append((pad, xy(pad.GetPosition())))
        zones = list(board.Zones())
        for footprint in board.GetFootprints():
            zones.extend(footprint.Zones())
        self.keepouts = [z for z in zones if z.GetIsRuleArea() and z.GetDoNotAllowTracks()]
        self.zones = collections.defaultdict(list)
        for zone in zones:
            if not zone.GetIsRuleArea():
                self.zones[zone.GetNetCode()].append(zone)
        self.pour_codes = {board.FindNet(name).GetNetCode() for name in POUR_NETS
                           if board.FindNet(name) is not None}
        self.pad_hits, self.pad_shapes, self.welded = {}, {}, set()
        self.index = Index()
        self.build_index(zones)

    # ── obstacles ──────────────────────────────────────────────────────────
    def build_index(self, zones):
        board, index = self.board, self.index
        for track in board.GetTracks():
            net = track.GetNetCode()
            if track.Type() == pcbnew.PCB_VIA_T:
                fine = track.GetDrillValue() <= 200_000
                for layer in self.cu:
                    index.add(layer, net, xy(track.GetPosition()), xy(track.GetPosition()),
                              via_width(track) // 2, FINE_VIA_CLEAR if fine else CLEAR, track=track)
            elif track.Type() == pcbnew.PCB_ARC_T:
                index.add(track.GetLayer(), net, None, None, 0, CLEAR,
                          box_polygon(track.GetBoundingBox()))
            else:
                index.add(track.GetLayer(), net, xy(track.GetStart()), xy(track.GetEnd()),
                          track.GetWidth() // 2, CLEAR, track=track)
        for pad in board.GetPads():
            net, where = pad.GetNetCode(), xy(pad.GetPosition())
            drill = max(pad.GetDrillSizeX(), pad.GetDrillSizeY())
            plated = pad.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH
            for layer in self.cu:
                if pad.IsOnLayer(layer):
                    shape = pcbnew.SHAPE_POLY_SET()
                    pad.TransformShapeToPolygon(shape, layer, 0, 5000, pcbnew.ERROR_OUTSIDE)
                    for polygon in polygons(shape):
                        index.add(layer, net, None, None, 0, CLEAR, polygon)
                if drill:
                    inner = layer not in (pcbnew.F_Cu, pcbnew.B_Cu)
                    gap = NPTH_CLEAR if not plated else HOLE_CLEAR_INNER if inner else HOLE_CLEAR_OUTER
                    index.add(layer, net if plated else -1, where, where, drill // 2, gap)
        outline = pcbnew.SHAPE_POLY_SET()
        board.GetBoardPolygonOutlines(outline, False)
        for polygon in polygons(outline):
            for layer in self.cu:
                index.add_outline(layer, -1, polygon, EDGE_CLEAR)
        for zone in zones:
            keep_out = zone.GetIsRuleArea()
            if keep_out and not zone.GetDoNotAllowTracks():
                continue
            if not keep_out and zone.GetNetname() in PLANE_NETS:
                continue
            try:
                gap = 0 if keep_out else int(zone.GetLocalClearance().value())
            except (AttributeError, TypeError, ValueError):
                gap = 0 if keep_out else ZONE_CLEAR
            for layer in self.cu:
                if zone.IsOnLayer(layer):
                    for polygon in polygons(zone.Outline()):
                        index.add_outline(layer, -1 if keep_out else zone.GetNetCode(), polygon, gap)
        drawings = list(board.GetDrawings())
        for footprint in board.GetFootprints():
            drawings.extend(footprint.GraphicalItems())
            drawings.extend(footprint.GetFields())
        mask_layer = {pcbnew.F_Mask: pcbnew.F_Cu, pcbnew.B_Mask: pcbnew.B_Cu}
        for item in drawings:
            layer = item.GetLayer()
            is_text = 'TEXT' in item.GetClass() or 'FIELD' in item.GetClass()
            if is_text and not item.IsVisible():
                continue
            if layer in self.cu:
                index.add(layer, -1, None, None, 0, CLEAR, box_polygon(item.GetBoundingBox()))
            elif layer in mask_layer and is_text:
                # mask text sits on solid pour; keep other nets' tracks from under it
                index.add(mask_layer[layer], -1, None, None, 0, MASK_TEXT_CLEAR,
                          box_polygon(item.GetBoundingBox()))

    # ── board edits ────────────────────────────────────────────────────────
    def add_track(self, net, layer, a, b, width):
        track = pcbnew.PCB_TRACK(self.board)
        track.SetStart(pcbnew.VECTOR2I(*a))
        track.SetEnd(pcbnew.VECTOR2I(*b))
        track.SetWidth(width)
        track.SetLayer(layer)
        track.SetNetCode(net)
        self.board.Add(track)
        self.index.add(layer, net, a, b, width // 2, CLEAR, track=track)
        return track

    def change(self, kind, net, layer, removed, legs, width=0, vias=()):
        """Replaces pieces with legs on the board and writes it to the journal.
        Returns False, doing nothing, for a change that was reverted before."""
        names = self.board.FindNet(net).GetNetname(), self.board.GetLayerName(layer)
        via_specs = [[*xy(via.GetPosition()), via_width(via), via.GetDrillValue()] for via in vias]
        if (removed or vias) and self.journal.put_back(kind, *names, [p.spec() for p in removed], via_specs):
            return False
        for piece in removed:
            self.index.remove(piece.track)
            KEEP.append(piece.track)
            self.board.Remove(piece.track)
        for a, b in legs:
            self.add_track(net, layer, a, b, width)
        for via in vias:
            self.index.remove(via)
            KEEP.append(via)
            self.board.Remove(via)
        self.journal.record(kind, *names, [piece.spec() for piece in removed],
                            [[*a, *b, width] for a, b in legs], via_specs)
        return True

    def selected(self, net, layer, points):
        if self.only_layers and self.board.GetLayerName(layer) not in self.only_layers:
            return False
        if self.only_nets and self.board.FindNet(net).GetNetname() not in self.only_nets:
            return False
        if self.box:
            x0, y0, x1, y1 = self.box
            return all(x0 <= x <= x1 and y0 <= y <= y1 for x, y in points)
        return True

    # ── the board as nodes, anchors and runs ───────────────────────────────
    def pad_at(self, net, layer, point):
        key = (net, layer, point)
        if key not in self.pad_hits:
            where = pcbnew.VECTOR2I(*point)
            self.pad_hits[key] = next(
                ((pad, position) for pad, position in self.pads.get(net, ())
                 if pad.IsOnLayer(layer) and pad.HitTest(where)), None)
        return self.pad_hits[key]

    def via_at(self, net, point):
        for position, radius, via in self.vias.get(net, ()):
            if math.dist(point, position) <= radius:
                return position, radius, via
        return None

    def in_fill(self, net, layer, point):
        where = pcbnew.VECTOR2I(*point)
        return any(zone.IsOnLayer(layer) and zone.HitTestFilledArea(layer, where)
                   for zone in self.zones.get(net, ()))

    def model(self):
        """Reads the tracks again and works out nodes, touches, anchors and runs."""
        self.pieces, self.vias, self.arc_ends = [], collections.defaultdict(list), set()
        for track in self.board.GetTracks():
            if track.Type() == pcbnew.PCB_VIA_T:
                self.vias[track.GetNetCode()].append(
                    (xy(track.GetPosition()), via_width(track) // 2, track))
            elif track.Type() == pcbnew.PCB_ARC_T:
                for point in (track.GetStart(), track.GetEnd()):
                    self.arc_ends.add((track.GetNetCode(), track.GetLayer(), xy(point)))
            else:
                self.pieces.append(Piece(track))
        self.groups = collections.defaultdict(list)
        self.ends = collections.defaultdict(list)
        for piece in self.pieces:
            self.groups[(piece.net, piece.layer)].append(piece)
            self.ends[(piece.net, piece.layer, piece.a)].append(piece)
            if piece.b != piece.a:
                self.ends[(piece.net, piece.layer, piece.b)].append(piece)
        self.links = self.static_links()

    def holder_ids(self, net, layer, point):
        """Ids of the vias and the pad a point lies inside."""
        found = [id(via) for position, radius, via in self.vias.get(net, ())
                 if abs(point[0] - position[0]) <= radius and math.dist(point, position) <= radius]
        pad = self.pad_at(net, layer, point)
        return found + [id(pad[0])] if pad else found

    def pad_gap(self, pad, layer, a, b):
        """Distance from a segment to a pad's copper on a layer."""
        key = (id(pad), layer)
        if key not in self.pad_shapes:
            shape = pcbnew.SHAPE_POLY_SET()
            pad.TransformShapeToPolygon(shape, layer, 0, 5000, pcbnew.ERROR_INSIDE)
            self.pad_shapes[key] = polygons(shape)
        return min((segment_polygon(a, b, polygon) for polygon in self.pad_shapes[key]),
                   default=math.inf)

    def static_links(self):
        """Per net, the pairs of ids of a via lying on a pad or on another via."""
        links = collections.defaultdict(list)
        for net, vias in self.vias.items():
            for index, (position, radius, via) in enumerate(vias):
                for other_position, other_radius, other in vias[:index]:
                    if math.dist(position, other_position) <= radius + other_radius - OVERLAP:
                        links[net].append({id(via), id(other)})
                for pad, where in self.pads.get(net, ()):
                    reach = radius + max(pad.GetSizeX(), pad.GetSizeY())
                    if abs(where[0] - position[0]) > reach or abs(where[1] - position[1]) > reach:
                        continue
                    if any(pad.IsOnLayer(layer)
                           and self.pad_gap(pad, layer, position, position) <= radius - OVERLAP
                           for layer in self.cu):
                        links[net].append({id(via), id(pad)})
        return links

    def islands(self, holders=True, skip=None):
        """Item -> island of copper joined end to end and, with `holders`, by an end
        inside a via or pad or by a via lying on a pad or another via. `skip` is the
        id of a via to leave out, to see what its removal would part."""
        parent = {}

        def find(item):
            parent.setdefault(item, item)
            while parent[item] != item:
                parent[item] = parent[parent[item]]
                item = parent[item]
            return item

        for piece in self.pieces:
            parent[find((piece.net, piece.layer, piece.a))] = find((piece.net, piece.layer, piece.b))
        if holders:
            for node in self.ends:
                for holder in self.holder_ids(*node):
                    if holder != skip:
                        parent[find(node)] = find(holder)
            for pairs in self.links.values():
                for one, two in pairs:
                    if skip not in (one, two):
                        parent[find(one)] = find(two)
        return find

    def touches(self):
        """Per piece, the points on its centre line to split at. KiCad joins any
        overlapping copper of a net, so a piece whose overlap is the only thing
        joining two islands gets pinned, and noted as a weak joint. On power nets
        a piece with a free end leaning on it is pinned too."""
        cuts, self.weak, self.leans = collections.defaultdict(list), [], []
        island = self.islands()

        def free_end(one, two):
            return any(len(self.ends[(one.net, one.layer, end)]) == 1
                       and point_segment(end, two.a, two.b) <= two.width // 2 for end in (one.a, one.b))

        def lean(piece, other, other_island, spot, kind):
            if other_island != island((piece.net, piece.layer, piece.a)):
                self.weak.append((piece.net, piece.layer, spot, kind))
                if other is not None:
                    self.leans.append((piece, other))
            elif (in_class(piece.track, LOOP_CLASSES) or other is None
                  or not (free_end(piece, other) or free_end(other, piece))):
                return  # joined some other way too; on a power net a leaning stub still stays
            piece.pinned = True
            if other is not None:
                other.pinned = True

        for (net, layer), group in self.groups.items():
            vias = self.vias.get(net, ())
            pads = [(pad, where) for pad, where in self.pads.get(net, ()) if pad.IsOnLayer(layer)]
            points = {end for piece in group for end in (piece.a, piece.b)}
            points |= {position for position, _, _ in vias} | {where for _, where in pads}
            boxes = [(min(p.a[0], p.b[0]) - p.width // 2, max(p.a[0], p.b[0]) + p.width // 2,
                      min(p.a[1], p.b[1]) - p.width // 2, max(p.a[1], p.b[1]) + p.width // 2)
                     for p in group]
            for index, piece in enumerate(group):
                a, b, half = piece.a, piece.b, piece.width // 2
                x0, x1, y0, y1 = boxes[index]
                for point in points:
                    if (x0 <= point[0] <= x1 and y0 <= point[1] <= y1 and point not in (a, b)
                            and point_segment(point, a, b) <= TOL
                            and min(math.dist(point, a), math.dist(point, b)) > 1000):
                        cuts[piece].append(point)
                for other, (ox0, ox1, oy0, oy1) in zip(group[index + 1:], boxes[index + 1:]):
                    if ox0 > x1 or ox1 < x0 or oy0 > y1 or oy1 < y0:
                        continue
                    if a in (other.a, other.b) or b in (other.a, other.b):
                        continue
                    if segment_segment(a, b, other.a, other.b) > half + other.width // 2:
                        continue
                    lean(piece, other, island((net, layer, other.a)), other.a, 'track')
                for position, radius, via in vias:
                    if (x0 - radius <= position[0] <= x1 + radius
                            and point_segment(position, a, b) <= radius + half
                            and min(math.dist(a, position), math.dist(b, position)) > radius):
                        lean(piece, None, island(id(via)), position, 'via')
                for pad, where in pads:
                    reach = max(pad.GetSizeX(), pad.GetSizeY()) + half
                    if not (x0 - reach <= where[0] <= x1 + reach and y0 - reach <= where[1] <= y1 + reach):
                        continue
                    hits = (self.pad_at(net, layer, a), self.pad_at(net, layer, b))
                    if any(hit and hit[0] is pad for hit in hits):
                        continue
                    if self.pad_gap(pad, layer, a, b) <= half:
                        lean(piece, None, island(id(pad)), where, 'pad')
        return cuts

    def find_anchors(self):
        self.anchors = set()
        for node, pieces in self.ends.items():
            net, layer, point = node
            if (len(pieces) != 2 or pieces[0].width != pieces[1].width or node in self.arc_ends
                    or any(piece.pinned for piece in pieces)):
                self.anchors.add(node)
                continue
            for centre, inside in self.holders(net, layer, point):
                if math.dist(point, centre) <= TOL or not self.leads_to(node, inside):
                    self.anchors.add(node)

    def holders(self, net, layer, point):
        """(centre, test for a point being inside) of each via and pad over a point."""
        found = [(position, lambda p, c=position, r=radius: math.dist(p, c) <= r)
                 for position, radius, _ in self.vias.get(net, ()) if math.dist(point, position) <= radius]
        pad = self.pad_at(net, layer, point)
        if pad:
            found.append((pad[1], lambda p: self.pad_at(net, layer, p) is pad))
        return found

    def leads_to(self, node, inside):
        """True if a corner's own run ends, or branches, inside the same via or pad:
        that anchor keeps the run joined to it, so the corner may move."""
        net, layer, start = node
        for piece in self.ends[node]:
            point = start
            while True:
                point = piece.other(point)
                if not inside(point):
                    break
                joined = self.ends[(net, layer, point)]
                if len(joined) != 2:
                    return True
                piece = joined[1] if joined[0] is piece else joined[0]
                if point == start:
                    break
        return False

    def find_runs(self):
        runs, used = [], set()
        for node in self.anchors:
            net, layer, start = node
            for first in self.ends[node]:
                if id(first) in used or first.a == first.b:
                    continue
                points, pieces, piece, point = [start], [], first, start
                while True:
                    used.add(id(piece))
                    pieces.append(piece)
                    point = piece.other(point)
                    points.append(point)
                    if (net, layer, point) in self.anchors:
                        break
                    one, two = self.ends[(net, layer, point)]
                    piece = two if one is piece else one
                runs.append(Run(net, layer, points, pieces))
        return runs

    def analyse(self):
        self.model()
        self.touches()
        self.find_anchors()
        return self.find_runs()

    def anchored(self, net, layer, point):
        """True if a track end at this point joins something besides its own run."""
        node = (net, layer, point)
        return (len(self.ends[node]) > 1 or node in self.arc_ends
                or bool(self.holder_ids(net, layer, point)) or self.in_fill(net, layer, point))

    # ── passes ─────────────────────────────────────────────────────────────
    def split_tees(self):
        """Splits each piece where another piece, via or pad joins its centre line."""
        self.model()
        count = 0
        for piece, points in self.touches().items():
            if piece.track.IsLocked() or not self.selected(piece.net, piece.layer, [piece.a, piece.b]):
                continue
            ordered = sorted(set(points), key=lambda point: math.dist(point, piece.a))
            stops = [piece.a, *ordered, piece.b]
            count += self.change('split', piece.net, piece.layer, [piece],
                                 list(zip(stops, stops[1:])), piece.width)
        return count

    def weld(self):
        """Where a free track end only overlaps another track, adds a short link to
        that track's centre line, so the next split makes it a proper T-joint."""
        self.model()
        self.touches()
        done = set()
        for piece, other in self.leans:
            for mover, host in ((piece, other), (other, piece)):
                if mover.track.IsLocked() or host.track.IsLocked():
                    continue
                for end in (mover.a, mover.b):
                    node = (mover.net, mover.layer, end)
                    if (node in done or len(self.ends[node]) != 1 or self.holder_ids(*node)
                            or point_segment(end, host.a, host.b) > host.width // 2
                            or not self.selected(mover.net, mover.layer, [end])):
                        continue
                    dx, dy = host.b[0] - host.a[0], host.b[1] - host.a[1]
                    along = ((end[0] - host.a[0]) * dx + (end[1] - host.a[1]) * dy) / (dx * dx + dy * dy)
                    along = max(0.0, min(1.0, along))
                    foot = (round(host.a[0] + along * dx), round(host.a[1] + along * dy))
                    foot = next((corner for corner in (host.a, host.b)
                                 if math.dist(foot, corner) <= 1000), foot)
                    width = min(mover.width, host.width)
                    room = width // 2 - TOL
                    if any(other is not mover and other is not host and other.width >= width
                           and point_segment(end, other.a, other.b) + room <= other.width // 2
                           and point_segment(foot, other.a, other.b) + room <= other.width // 2
                           for other in self.groups[(mover.net, mover.layer)]):
                        continue  # the link would lie under a third piece and be dropped again
                    if (foot != end and (node, foot) not in self.welded
                            and self.index.clear(mover.layer, mover.net, end, foot, width // 2)):
                        self.change('weld', mover.net, mover.layer, [], [(end, foot)], width)
                        self.welded.add((node, foot))  # never the same link twice
                        done.add(node)
        return len(done)

    def unify_widths(self):
        """Where a signal track changes width between two runs, gives both one width:
        the wider if the narrower run clears at it, else the narrower if the wider
        run is the shorter of the two or the track turns back on itself there.
        Otherwise the neck stays."""
        at = collections.defaultdict(list)
        for run in self.analyse():
            for point in (run.points[0], run.points[-1]):
                at[(run.net, run.layer, point)].append(run)
        count, done = 0, set()
        for node, joined in at.items():
            if (len(joined) != 2 or joined[0] is joined[1] or len(self.ends[node]) != 2
                    or joined[0].width == joined[1].width or self.holder_ids(*node)
                    or not in_class(joined[0].pieces[0].track, LOOP_CLASSES)
                    or any(piece.pinned for run in joined for piece in run.pieces)
                    or any(id(run) in done or not self.selected(run.net, run.layer, run.points)
                           for run in joined)):
                continue
            thin, wide = sorted(joined, key=lambda run: run.width)
            far = [run.points[-1] if run.points[0] == node[2] else run.points[0] for run in (wide, thin)]
            back = turn_angle((far[0], node[2]), (node[2], far[1])) > 91  # heads back where it came from
            own = [self.index.item_of(piece.track) for piece in thin.pieces]
            if not self.new_touch(thin, wide.width) and all(
                    self.index.clear(thin.layer, thin.net, piece.a, piece.b, wide.width // 2, own)
                    for piece in thin.pieces):
                run, width = thin, wide.width
            elif wide.length < thin.length or back:
                run, width = wide, thin.width
            else:
                continue
            count += self.change('width', run.net, run.layer, run.pieces,
                                 [(piece.a, piece.b) for piece in run.pieces], width)
            done.update((id(thin), id(wide)))
        return count

    def new_touch(self, run, width):
        """True if a run made this wide would start to overlap copper of its own net
        that it only passes today: that would be a joint nobody drew."""
        grow, mine = (width - run.width) // 2, {id(piece) for piece in run.pieces}
        for piece in run.pieces:
            half = piece.width // 2
            for other in self.groups[(run.net, run.layer)]:
                if id(other) in mine or piece.a in (other.a, other.b) or piece.b in (other.a, other.b):
                    continue
                gap = segment_segment(piece.a, piece.b, other.a, other.b) - half - other.width // 2
                if 0 < gap <= grow:
                    return True
            for position, radius, _ in self.vias.get(run.net, ()):
                if 0 < point_segment(position, piece.a, piece.b) - half - radius <= grow:
                    return True
        return False

    def drop_hidden(self):
        """Removes pieces that lie wholly under one other same-net piece and join
        nothing the cover doesn't, and nubs inside a via or pad."""
        self.model()
        self.touches()
        gone = set()
        for (net, layer), group in self.groups.items():
            for piece in group:
                if piece.track.IsLocked() or not self.selected(net, layer, [piece.a, piece.b]):
                    continue
                room = piece.width // 2 - TOL
                cover = any(other is not piece and id(other) not in gone and other.width >= piece.width
                            and point_segment(piece.a, other.a, other.b) + room <= other.width // 2
                            and point_segment(piece.b, other.a, other.b) + room <= other.width // 2
                            and not self.joins_others(piece, other) for other in group)
                if (cover or self.nub(piece)) and self.change('hidden', net, layer, [piece], []):
                    gone.add(id(piece))
        return len(gone)

    def joins_others(self, piece, cover):
        """True if a piece under its cover has other pieces joined at an end that is
        not a corner of the cover: without it they would only overlap the cover."""
        return any(end not in (cover.a, cover.b) and len(self.ends[(piece.net, piece.layer, end)]) > 1
                   for end in (piece.a, piece.b))

    def nub(self, piece):
        """True for an unpinned piece whose free end and joined end sit in the same
        via or pad, the free end further from its centre. The piece that brings a
        track in to the centre stays."""
        net, layer = piece.net, piece.layer
        free = [end for end in (piece.a, piece.b) if len(self.ends[(net, layer, end)]) == 1]
        if piece.pinned or not free:
            return False
        if len(free) == 2:  # joins nothing but the via or pad it lies in
            return any(inside(piece.b) for _, inside in self.holders(net, layer, piece.a))
        end, kept = free[0], piece.other(free[0])
        holders = self.holders(net, layer, end)
        return bool(holders) and all(inside(kept) and math.dist(end, centre) > math.dist(kept, centre)
                                     for centre, inside in holders)

    def loose_net(self, net):
        """True for a net with no pour: a dead end on it does nothing."""
        return net not in self.pour_codes and not self.zones.get(net)

    def drop_spurs(self):
        """Removes runs that end on nothing, then vias that join nothing."""
        count = 0
        for run in self.analyse():
            net, layer = run.net, run.layer
            if not self.loose_net(net) or in_class(run.pieces[0].track, FROZEN_CLASSES):
                continue
            if any(piece.pinned for piece in run.pieces) or not self.selected(net, layer, run.points):
                continue
            if not (self.anchored(net, layer, run.points[0])
                    and self.anchored(net, layer, run.points[-1])):
                count += self.change('spur', net, layer, run.pieces, [])
        if count:
            return count
        plain = self.islands(holders=False)
        for net, vias in self.vias.items():
            if not self.loose_net(net):
                continue
            via_ids = {id(other) for _, _, other in vias}
            for position, radius, via in vias:
                if (via.IsLocked() or not in_class(via, LOOP_CLASSES)
                        or not self.selected(net, self.cu[0], [position])):
                    continue
                mates = [next(iter(pair - {id(via)})) for pair in self.links.get(net, ())
                         if id(via) in pair]
                if any(mate not in via_ids for mate in mates):
                    continue  # it lies on a pad
                joined = [piece for (pnet, _), group in self.groups.items() if pnet == net
                          for piece in group
                          if point_segment(position, piece.a, piece.b) <= radius + piece.width // 2]
                if not mates and len({piece.layer for piece in joined}) > 1:
                    continue
                # gone if its tracks, and any via it lies on, stay joined without it
                apart = self.islands(skip=id(via)) if mates else plain
                if len({apart((net, piece.layer, piece.a)) for piece in joined}
                       | {apart(mate) for mate in mates}) > 1:
                    continue
                count += self.change('via', net, self.cu[0], [], [], vias=[via])
        return count

    def joins(self, run):
        """What a run's ends connect: the end nodes and the vias and pads over them."""
        found = set()
        for point in (run.points[0], run.points[-1]):
            found.add((run.layer, point))
            found.update(self.holder_ids(run.net, run.layer, point))
        return found

    def joined_without(self, targets, others):
        """True if what a run joins would still be joined by the other runs."""
        used = set().union(*others) if others else set()
        targets = {target for target in targets if not isinstance(target, tuple) or target in used}
        if len(targets) < 2:
            return False
        reached, grew = {next(iter(targets))}, True
        while grew:
            grew = False
            for group in others:
                if reached & group and not group <= reached:
                    reached |= group
                    grew = True
        return targets <= reached

    def only_way_in(self, run, point, rest):
        """True if the run brings a track to the centre of a via or pad where the
        other runs on its layer only end off-centre: they lean on it to be joined."""
        for centre, inside in self.holders(run.net, run.layer, point):
            if math.dist(point, centre) > TOL:
                continue
            ends = [end for other in rest if other.layer == run.layer
                    for end in (other.points[0], other.points[-1]) if inside(end)]
            if ends and point not in ends:
                return True
        return False

    def drop_loops(self):
        """On signal nets, removes the longest run whose ends stay joined without it."""
        by_net = collections.defaultdict(list)
        for run in self.analyse():
            by_net[run.net].append(run)
        count = 0
        for net, runs in by_net.items():
            if not self.loose_net(net) or not in_class(runs[0].pieces[0].track, LOOP_CLASSES):
                continue
            links = {id(run): self.joins(run) for run in runs}
            alive = list(runs)
            for run in sorted(runs, key=lambda run: -run.length):
                if (any(piece.pinned for piece in run.pieces)
                        or not self.selected(net, run.layer, run.points)):
                    continue
                rest = [other for other in alive if other is not run]
                if (set(self.holder_ids(net, run.layer, run.points[0]))
                        & set(self.holder_ids(net, run.layer, run.points[-1]))):
                    continue
                if any(self.only_way_in(run, point, rest) for point in (run.points[0], run.points[-1])):
                    continue
                if self.joined_without(links[id(run)],
                                       [links[id(other)] for other in rest] + self.links.get(net, [])
                                       ) and self.change('loop', net, run.layer, run.pieces, []):
                    alive = rest
                    count += 1
        return count

    def refit_runs(self):
        count = 0
        for run in self.analyse():
            track = run.pieces[0].track
            if (in_class(track, FROZEN_CLASSES) or any(p.pinned or p.track.IsLocked() for p in run.pieces)
                    or not self.selected(run.net, run.layer, run.points)):
                continue
            if any(zone.IsOnLayer(run.layer) and zone.Outline().Contains(pcbnew.VECTOR2I(*point))
                   for zone in self.keepouts for point in run.points):
                continue
            legs = self.refit(run)
            if legs is not None:
                count += self.change('refit', run.net, run.layer, run.pieces, legs, run.width)
        return count

    def refit(self, run):
        """The fewest-piece path through a run's own corners, or None to keep it."""
        points, last = run.points, len(run.points) - 1
        half, checked = run.width // 2, {}
        own = [self.index.item_of(piece.track) for piece in run.pieces]

        def clear(a, b):
            if (a, b) not in checked:
                checked[(a, b)] = self.index.clear(run.layer, run.net, a, b, half, own)
            return checked[(a, b)]

        def beyond(point, piece):
            """The piece that carries on past an end of the run, as a leg, or None."""
            joined = self.ends[(run.net, run.layer, point)]
            if len(joined) != 2:
                return None
            other = joined[1] if joined[0] is piece else joined[0]
            return other.other(point)

        def on_path(first, second):
            a, b = points[first], points[second]
            dx, dy, reached = b[0] - a[0], b[1] - a[1], 0
            for point in points[first + 1:second + 1]:
                px, py = point[0] - a[0], point[1] - a[1]
                along = px * dx + py * dy
                if px * dy - py * dx != 0 or along <= reached:
                    return False
                reached = along
            return True

        def options(index):
            a = points[index]
            yield index + 1, [(a, points[index + 1])], True
            for other in range(index + 1, min(last, index + MAX_SPAN) + 1):
                b = points[other]
                if a == b:
                    yield other, [], False
                elif direction(a, b) < 8:
                    if other > index + 1 and on_path(index, other):
                        yield other, [(a, b)], True  # the same copper, merged
                    elif other > index + 1 and clear(a, b):
                        yield other, [(a, b)], False
                else:
                    dx, dy = b[0] - a[0], b[1] - a[1]
                    diagonal = min(abs(dx), abs(dy))
                    step = (sign(dx) * diagonal, sign(dy) * diagonal)
                    for corner in ((a[0] + step[0], a[1] + step[1]), (b[0] - step[0], b[1] - step[1])):
                        if clear(a, corner) and clear(corner, b):
                            yield other, [(a, corner), (corner, b)], False

        def add(cost, previous, legs, original):
            for leg in legs:
                extra = step_cost(previous, leg, original)
                if extra is None:
                    return None, None
                if leg is tail:
                    extra = (0, extra[1], 0, extra[3], 0.0)  # only the bend to it counts
                elif previous is lead:
                    extra = (int(direction(*leg) == 8), extra[1], 1, extra[3], extra[4])
                cost = tuple(one + two for one, two in zip(cost, extra))
                previous = leg
            return cost, previous

        before, after = beyond(points[0], run.pieces[0]), beyond(points[-1], run.pieces[-1])
        lead = (before, points[0]) if before else None
        tail = (points[-1], after) if after else None
        old_cost, previous = (0, 0, 0, 0, 0.0), lead
        for a, b in zip(points, points[1:]):
            old_cost, previous = add(old_cost, previous, [(a, b)], True)
        old_cost = add(old_cost, previous, [tail] if tail else [], True)[0]
        # best[i][key] = (cost, last leg, where it came from, legs of that step)
        best = [dict() for _ in points]
        best[0][None] = ((0, 0, 0, 0, 0.0), lead, None, [])
        for index in range(last):
            steps = list(options(index))
            for key, (cost, previous, _, _) in list(best[index].items()):
                came_original = key is None or key[1]
                for other, legs, original in steps:
                    new_cost, new_last = add(cost, previous, legs, original and came_original)
                    if new_cost is None:
                        continue
                    new_key = key if not legs else (new_last if direction(*new_last) == 8
                                                    else direction(*new_last), original)
                    if new_key not in best[other] or new_cost < best[other][new_key][0]:
                        best[other][new_key] = (new_cost, new_last, (index, key), legs)
        ends = {key: add(cost, previous, [tail] if tail else [], key is not None and key[1])[0]
                for key, (cost, previous, _, _) in best[last].items()}
        key, cost = min(((key, cost) for key, cost in ends.items() if cost is not None),
                        key=lambda entry: entry[1])
        if not (cost[:4] < old_cost[:4] or (cost[:4] == old_cost[:4] and cost[4] < old_cost[4] - 100_000)):
            return None
        legs, index = [], last
        while index:
            _, _, (index, previous_key), step = best[index][key]
            legs[:0] = step
            key = previous_key
        merged = []
        for leg in legs:
            if leg[0] == leg[1]:
                continue
            if merged and turn_angle(merged[-1], leg) < 0.01:
                merged[-1] = (merged[-1][0], leg[1])
            else:
                merged.append(leg)
        return merged

    def run(self):
        for number in range(PASSES):
            before = len(self.journal.changes)
            for _ in range(ROUNDS):
                if not self.weld() + self.split_tees() + self.drop_hidden() + self.unify_widths():
                    break
            for _ in range(ROUNDS):
                if not self.drop_spurs() + self.drop_loops():
                    break
            self.refit_runs()
            kinds = collections.Counter(c['kind'] for c in self.journal.changes[before:])
            print(f'pass {number + 1}:', dict(kinds), flush=True)
            if len(self.journal.changes) == before:
                break

    # ── reporting ──────────────────────────────────────────────────────────
    def stats(self):
        """Counts per layer name: pieces, runs, long runs, joints that could merge,
        short and off-angle pieces, bends sharper than 90 degrees, dead ends."""
        runs = self.analyse()
        table = collections.defaultdict(collections.Counter)
        for piece in self.pieces:
            row = table[self.board.GetLayerName(piece.layer)]
            row['pieces'] += 1
            row['short'] += math.dist(piece.a, piece.b) < SHORT
            row['pinned'] += piece.pinned
            row['off-angle'] += piece.a != piece.b and direction(piece.a, piece.b) == 8
        for run in runs:
            row = table[self.board.GetLayerName(run.layer)]
            row['runs'] += 1
            row['runs over 2 pieces'] += len(run.pieces) > 2
            legs = list(zip(run.points, run.points[1:]))
            for first, second in zip(legs, legs[1:]):
                angle = turn_angle(first, second)
                row['collinear joints'] += angle < 0.01
                row['sharp bends'] += angle > 91
            if self.loose_net(run.net):
                row['dead ends'] += not (self.anchored(run.net, run.layer, run.points[0])
                                         and self.anchored(run.net, run.layer, run.points[-1]))
        vias = sum(len(group) for group in self.vias.values())
        return table, vias


def print_stats(title, stats):
    table, vias = stats
    columns = ['pieces', 'runs', 'runs over 2 pieces', 'collinear joints', 'short', 'off-angle',
               'sharp bends', 'dead ends', 'pinned']
    print(f'{title}: {vias} vias')
    print('  ' + 'layer'.ljust(8) + ''.join(column.rjust(len(column) + 2) for column in columns))
    for layer in sorted(table):
        print('  ' + layer.ljust(8) + ''.join(str(table[layer][column]).rjust(len(column) + 2)
                                             for column in columns))


def summarise(changes):
    kinds = collections.Counter(change['kind'] for change in changes)
    saved = sum(len(change['removed']) - len(change['added']) for change in changes
                if change['kind'] != 'split')
    nets = collections.Counter()
    for change in changes:
        if change['kind'] != 'split':
            nets[change['net']] += len(change['removed']) - len(change['added'])
    print('changes:', dict(kinds), '| pieces saved:', saved, '| vias removed:',
          sum(len(change['vias']) for change in changes))
    print('most pieces saved:', ', '.join(f'{net} {count}' for net, count in nets.most_common(12)))


def refill_and_save(board, path):
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    board.Save(path)


# ── putting changes back ───────────────────────────────────────────────────
def revert(board, journal, wanted):
    """Undoes the wanted changes and every later change built on their copper."""
    live = [change for change in journal.changes if not change.get('reverted')]
    chosen = {change['id'] for change in live if change['id'] in wanted}
    grown = True
    while grown:
        grown = False
        made = {(c['net'], c['layer'], *sorted((tuple(s[:2]), tuple(s[2:4]))))
                for c in live if c['id'] in chosen for s in c['added']}
        for change in live:
            if change['id'] in chosen:
                continue
            if any((change['net'], change['layer'], *sorted((tuple(s[:2]), tuple(s[2:4])))) in made
                   for s in change['removed']):
                chosen.add(change['id'])
                grown = True
    tracks = {}
    for track in board.GetTracks():
        if track.Type() == pcbnew.PCB_TRACE_T:
            ends = sorted((xy(track.GetStart()), xy(track.GetEnd())))
            tracks[(track.GetNetname(), board.GetLayerName(track.GetLayer()), *ends)] = track
    for change in sorted((c for c in live if c['id'] in chosen), key=lambda c: -c['id']):
        net = board.FindNet(change['net'])
        layer = board.GetLayerID(change['layer'])
        for spec in change['added']:
            track = tracks.pop((change['net'], change['layer'],
                                *sorted((tuple(spec[:2]), tuple(spec[2:4])))))
            KEEP.append(track)
            board.Remove(track)
        for spec in change['removed']:
            track = pcbnew.PCB_TRACK(board)
            track.SetStart(pcbnew.VECTOR2I(spec[0], spec[1]))
            track.SetEnd(pcbnew.VECTOR2I(spec[2], spec[3]))
            track.SetWidth(spec[4])
            track.SetLayer(layer)
            track.SetNet(net)
            board.Add(track)
            tracks[(change['net'], change['layer'], *sorted((tuple(spec[:2]), tuple(spec[2:4]))))] = track
        for x, y, width, drill in change['vias']:
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pcbnew.VECTOR2I(x, y))
            via.SetViaType(pcbnew.VIATYPE_THROUGH)
            try:
                via.SetWidth(pcbnew.F_Cu, width)
            except TypeError:
                via.SetWidth(width)
            via.SetDrill(drill)
            via.SetNet(net)
            board.Add(via)
        change['reverted'] = True
    journal.keep([change for change in live if change['id'] in chosen])
    return sorted(chosen)


def problems(report):
    """(kind, nets, positions in nm) of each error, dangling end and open pair."""
    found = []
    entries = [(v['type'], v['items']) for v in report['violations']
               if v['severity'] == 'error' or 'dangling' in v['type']]
    entries += [('unconnected', entry['items']) for entry in report['unconnected_items']]
    for kind, items in entries:
        nets = {match.group(1) for item in items
                for match in [re.search(r'\[(.*?)\]', item['description'])] if match}
        spots = tuple((round(item['pos']['x'] * MM), round(item['pos']['y'] * MM)) for item in items)
        found.append((kind, nets, spots))
    return found


def changes_near(journal, report, baseline):
    """Ids of the live changes closest to each problem the baseline doesn't have."""
    known = {(kind, spots) for kind, _, spots in problems(baseline)} if baseline else set()
    wanted = set()
    for kind, nets, spots in problems(report):
        if (kind, spots) in known:
            continue
        print('problem:', kind, sorted(nets), [(x / MM, y / MM) for x, y in spots])
        for radius in (2 * MM, 5 * MM, 12 * MM, 40 * MM):
            near = set()
            for change in journal.changes:
                if change.get('reverted') or change['kind'] == 'split':
                    continue
                # a clearance error names its nets; a cut pour doesn't name who cut it
                if kind != 'unconnected' and change['net'].replace('{slash}', '/') not in nets:
                    continue
                ends = [tuple(spec[index:index + 2]) for spec in change['added'] + change['removed']
                        for index in (0, 2)] + [tuple(via[:2]) for via in change['vias']]
                if any(point_segment(spot, a, b) <= radius for spot in spots
                       for a, b in zip(ends[::2], ends[1::2])) or any(
                           math.dist(spot, tuple(via[:2])) <= radius for spot in spots
                           for via in change['vias']):
                    near.add(change['id'])
            if near:
                wanted |= near
                break
    return wanted


# ── pictures ───────────────────────────────────────────────────────────────
def net_changes(changes):
    """(removed, added) specs per layer name after all changes: copper the board
    started with and lost, and copper it ends with and didn't have. A piece that was
    added and replaced again shows in neither, nor does one taken away and put back
    the same; a split keeps what it split."""
    new, removed, added = set(), collections.defaultdict(dict), collections.defaultdict(dict)

    def key(change, spec):
        return (change['layer'], change['net'], *sorted((tuple(spec[:2]), tuple(spec[2:4]))))

    for change in changes:
        was_new = [key(change, spec) in new for spec in change['removed']]
        for spec, fresh in zip(change['removed'], was_new):
            if fresh:
                new.discard(key(change, spec))
                added[change['layer']].pop(key(change, spec), None)
            elif change['kind'] != 'split':
                removed[change['layer']][key(change, spec)] = spec
        if change['kind'] != 'split' or any(was_new):
            for spec in change['added']:
                new.add(key(change, spec))
                added[change['layer']][key(change, spec)] = spec
    for layer in set(removed) & set(added):
        for same in set(removed[layer]) & set(added[layer]):
            del removed[layer][same], added[layer][same]
    return ({layer: list(specs.values()) for layer, specs in removed.items()},
            {layer: list(specs.values()) for layer, specs in added.items()})


def plot(board, tidy, folder, journal):
    """One SVG per copper layer: tracks coloured by net, pads grey. With a journal,
    a second SVG per layer: copper the run took away red, copper it left green."""
    os.makedirs(folder, exist_ok=True)
    tidy.model()
    box = board.GetBoardEdgesBoundingBox()
    view = (f'viewBox="{box.GetLeft() / MM - 1} {box.GetTop() / MM - 1} '
            f'{box.GetWidth() / MM + 2} {box.GetHeight() / MM + 2}"')
    outline = pcbnew.SHAPE_POLY_SET()
    board.GetBoardPolygonOutlines(outline, False)

    def path(polygon, style):
        points = ' '.join(f'{x / MM:.3f},{y / MM:.3f}' for x, y in polygon)
        return f'<polygon points="{points}" {style}/>'

    def line(a, b, width, colour, opacity=1.0):
        return (f'<line x1="{a[0] / MM:.3f}" y1="{a[1] / MM:.3f}" x2="{b[0] / MM:.3f}" '
                f'y2="{b[1] / MM:.3f}" stroke="{colour}" stroke-width="{width / MM:.3f}" '
                f'stroke-linecap="round" opacity="{opacity}"/>')

    def net_colour(net):
        hue = (net * 0.61803) % 1.0
        red, green, blue = colorsys.hls_to_rgb(hue, 0.42, 0.75)
        return f'#{int(red * 255):02x}{int(green * 255):02x}{int(blue * 255):02x}'

    live = [c for c in journal.changes if not c.get('reverted')] if journal else []
    removed, added = net_changes(live)
    for layer in tidy.cu:
        name = board.GetLayerName(layer)
        base = [f'<svg xmlns="http://www.w3.org/2000/svg" {view}>',
                '<rect x="-10" y="-10" width="400" height="400" fill="white"/>']
        base += [path(polygon, 'fill="none" stroke="black" stroke-width="0.1"')
                 for polygon in polygons(outline)]
        for pad in board.GetPads():
            if pad.IsOnLayer(layer):
                shape = pcbnew.SHAPE_POLY_SET()
                pad.TransformShapeToPolygon(shape, layer, 0, 5000, pcbnew.ERROR_OUTSIDE)
                base += [path(polygon, 'fill="#bdbdbd"') for polygon in polygons(shape)]
        vias = [f'<circle cx="{x / MM:.3f}" cy="{y / MM:.3f}" r="{radius / MM:.3f}" fill="#8a8a8a"/>'
                f'<circle cx="{x / MM:.3f}" cy="{y / MM:.3f}" r="{radius / MM / 2.2:.3f}" fill="white"/>'
                for group in tidy.vias.values() for (x, y), radius, _ in group]
        pieces = [piece for piece in tidy.pieces if piece.layer == layer]
        plain = base + [line(p.a, p.b, p.width, net_colour(p.net)) for p in pieces] + vias
        open(os.path.join(folder, f'{name}.svg'), 'w').write('\n'.join(plain + ['</svg>']))
        if not journal:
            continue
        changed = base + [line(p.a, p.b, p.width, '#c8c8c8') for p in pieces] + vias
        here = {tuple(sorted((p.a, p.b))) for p in pieces}  # a dropped duplicate is still there
        gone = [spec for spec in removed.get(name, ())
                if tuple(sorted((tuple(spec[:2]), tuple(spec[2:4])))) not in here]
        for specs, colour in ((gone, '#e02020'), (added.get(name, ()), '#109020')):
            changed += [line(spec[:2], spec[2:4], spec[4], colour, 0.75) for spec in specs]
        changed += [f'<circle cx="{via[0] / MM:.3f}" cy="{via[1] / MM:.3f}" r="{via[2] / MM / 2:.3f}" '
                    'fill="none" stroke="#e02020" stroke-width="0.08"/>'
                    for change in live for via in change['vias']]
        open(os.path.join(folder, f'{name}-changes.svg'), 'w').write('\n'.join(changed + ['</svg>']))


def main():
    path, flags, args = sys.argv[1], {}, sys.argv[2:]
    while args:
        flag = args.pop(0)
        takes_value = flag in ('--journal', '--layers', '--nets', '--box', '--plot', '--revert',
                               '--revert-near', '--baseline')
        flags[flag] = args.pop(0) if takes_value else True
    board = pcbnew.LoadBoard(path)
    read_only = '--report' in flags or '--check' in flags
    journal = Journal(None if read_only else flags.get('--journal'))
    if '--revert' in flags or '--revert-near' in flags:
        if '--revert' in flags:
            wanted = {int(number) for number in flags['--revert'].split(',')}
        else:
            baseline = json.load(open(flags['--baseline'])) if '--baseline' in flags else None
            wanted = changes_near(journal, json.load(open(flags['--revert-near'])), baseline)
        done = revert(board, journal, wanted)
        print('reverted', len(done), 'changes:', done)
        if done:
            refill_and_save(board, path)
            journal.save()
        return
    tidy = Tidy(board, journal,
                layers=flags['--layers'].split(',') if '--layers' in flags else None,
                nets=flags['--nets'].split(',') if '--nets' in flags else None,
                box=[int(float(v) * MM) for v in flags['--box'].split(',')] if '--box' in flags else None)
    if '--plot' in flags:
        plot(board, tidy, flags['--plot'], journal if '--journal' in flags else None)
        return
    if not read_only and '--journal' not in flags:
        sys.exit(__doc__)
    print_stats('before', tidy.stats())
    tidy.run()
    print_stats('after', tidy.stats())
    kinds = collections.Counter(kind for _, _, _, kind in tidy.weak)
    print('joined only by overlapping copper (left as they are):', dict(kinds))
    for net, layer, (x, y), kind in [joint for joint in tidy.weak if joint[3] != 'track'][:20]:
        print(f'  {board.FindNet(net).GetNetname()} {board.GetLayerName(layer)} {kind} at '
              f'{x / MM:.2f}, {y / MM:.2f}')
    new = journal.changes[journal.first_new:]
    summarise(new)
    if read_only:
        real = [change for change in new if change['kind'] != 'split']
        if '--check' in flags and real:
            sys.exit(f'{len(real)} runs can be tidied: run tidy_tracks.py with --journal')
        return
    refill_and_save(board, path)
    journal.save()
    print('saved', path, 'and', journal.path)


if __name__ == '__main__':
    main()

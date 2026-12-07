"""Generate the FAM-PROTO printed circuit board (KiCad 10) from gen_proto.py.

Run with the Python that comes with KiCad (it has the pcbnew module):

  "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" gen_pcb.py

Steps:
  1. place every part of gen_proto.py on a 100 x 100 mm, 2-layer board
     (positions below, rules of docs/06 section 5), with the schematic links,
     so "Update PCB from Schematic" and the DRC parity check agree;
  2. route the isolated input side by hand (fixed tracks), set net classes,
     design rules and the 3 mm input isolation rule (FAM-PROTO.kicad_dru);
  3. route the rest with Freerouting (Specctra DSN -> SES), with the bottom GND
     pour given as a plane (GND pads get a via to it, no long GND tracks);
  4. add the top GND pour, fill, save kicad/FAM-PROTO.kicad_pcb.

"--place-only" stops after step 2 (to check the placement);
"--zones-only" only refills the copper pours of the existing board.
Then run check_pcb.py (DRC + parity + Gerbers).
"""
import json
import math
import os
import re
import shutil
import subprocess
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_kicad  # noqa: E402
import gen_proto  # noqa: E402

P = gen_proto.P
KDIR = os.path.join(HERE, "kicad")
PCB = os.path.join(KDIR, "FAM-PROTO.kicad_pcb")
PRO = os.path.join(KDIR, "FAM-PROTO.kicad_pro")
FPDIR = r"C:\Program Files\KiCad\10.0\share\kicad\footprints"
FREEROUTING = r"C:\fam-install\dl\eda\freerouting-1.9.0.jar"
JAVA_GLOB = r"C:\Program Files\Eclipse Adoptium"

OX, OY = 50.0, 50.0          # board top-left corner on the KiCad page (mm)
W, H = 100.0, 100.0
Y0 = 6.2                     # input terminal pad row
FIELD_LIMIT = 28.5           # no GND plane above this line (input isolation)

# ---------------------------------------------------------------- net classes
POWER = ["GND", "+5V", "+3V3", "DISCO_5V"]
HV24 = ["+24V_IN", "N_F1", "+24V_P", "N_SW"]
FIELD_PATTERNS = ["IN?+", "IN?-", "N_A?", "N_K?"]


def is_field(net):
    return (net.startswith("IN") and net[-1] in "+-") or (net[:3] in ("N_A", "N_K") and net[3:].isdigit())


# ------------------------------------------------------------------ placement
# ref: (x, y, rotation) in board mm, origin = top-left corner, y down.
PLACE = {}


def ch_x(n):
    """Centre x of input channel n (1..8): under its terminal pair."""
    i = n - 1 if n <= 4 else n - 5
    first = 6.0 if n <= 4 else 58.44
    return first + 10.16 * i + 2.54


PLACE["J3"] = (6.0, Y0, 0)
PLACE["J4"] = (58.44, Y0, 0)
for n in range(1, 9):
    xc = ch_x(n)
    PLACE[f"R{100 + n}"] = (xc, Y0 + 7, 0)
    PLACE[f"D{100 + n}"] = (xc, Y0 + 11, 180)
    PLACE[f"LED{100 + n}"] = (xc - 2.54, Y0 + 14.5, -90)
    PLACE[f"U{100 + n}"] = (xc, Y0 + 23, -90)
    PLACE[f"C{110 + n}"] = (xc - 2.6, Y0 + 33, 90)
    PLACE[f"R{110 + n}"] = (xc + 2.6, Y0 + 33, 90)

PLACE.update({
    # mounting holes
    "H1": (50.0, 6.0, 0), "H2": (96.0, 47.0, 0), "H3": (4.0, 96.0, 0), "H4": (96.0, 96.0, 0),
    # 24 V input on the left edge, wire entry facing out
    "J1": (6.2, 61.08, 90), "J5": (6.2, 75.08, 90),
    "F1": (16.0, 51.0, 0), "D1": (25.0, 51.0, 180), "D2": (33.0, 52.0, 0), "C1": (44.0, 52.0, 0),
    "R30": (36.0, 70.5, 0), "R31": (40.0, 70.5, 0), "C30": (44.0, 70.5, 0),
    # buck 24 V -> 5 V: VIN - C2/C3 - U5 - D3 - L1 - C5/C6 kept tight
    "C2": (16.5, 59.0, 0), "C3": (16.5, 63.0, 0), "U5": (23.0, 63.0, 0), "C4": (23.0, 59.0, 0),
    "R3": (23.0, 67.0, 0), "D3": (29.0, 64.0, 90), "L1": (35.5, 64.0, 0),
    "C5": (42.0, 62.0, 90), "C6": (45.0, 62.0, 90), "R1": (18.0, 67.5, 0), "R2": (18.0, 69.6, 0),
    # LDO 3.3 V
    "U6": (53.0, 63.0, 0), "C7": (48.0, 69.0, 0), "C8": (54.0, 69.5, 0), "C9": (59.0, 69.0, 0),
    "R4": (59.5, 60.0, 90), "LED1": (59.5, 64.5, 90), "JP2": (74.0, 52.0, 0),
    # watchdog, buttons, tamper, UART
    "U9": (20.0, 79.0, 0), "C33": (20.0, 83.0, 0), "D10": (26.0, 79.0, 0), "JP1": (31.0, 77.0, 0),
    "SW2": (14.0, 87.0, 0), "SW1": (26.0, 87.0, 0), "RB1": (37.0, 86.0, 0), "CB1": (37.0, 89.0, 0),
    "RT1": (14.0, 74.5, 90), "CT1": (16.5, 74.5, 90), "J7": (42.0, 80.0, 0),
    # flash, MAC EEPROM
    "U3": (58.0, 79.0, 0), "RF1": (53.5, 85.0, 90), "RF2": (55.5, 85.0, 90), "RF3": (57.5, 85.0, 90),
    "CF1": (59.5, 85.0, 90), "RS4": (61.5, 85.0, 90),
    "U4": (67.0, 79.0, 0), "R7": (64.5, 84.0, 90), "R8": (66.5, 84.0, 90), "C12": (68.5, 84.0, 90),
    # W5500 module socket along the bottom edge
    "J9": (54.0, 97.0, 90),
    "CW3": (55.0, 90.0, 0), "CW1": (60.0, 90.0, 0), "CW2": (63.5, 90.0, 0),
    "RW1": (66.5, 90.0, 0), "RW2": (70.0, 90.0, 0), "RW3": (73.5, 90.0, 0), "RS8": (77.5, 90.0, 0),
    # SPI damping resistors at the J10 end
    "RS5": (78.0, 66.5, 0), "RS6": (78.0, 68.5, 0), "RS7": (78.0, 70.5, 0),
    "RS1": (78.0, 73.0, 0), "RS2": (78.0, 75.0, 0), "RS3": (78.0, 77.0, 0),
    # Discovery header on the right edge
    "J10": (87.0, 52.0, 0),
})

REF_TEXT = {"J3": (23.78, Y0 - 3.0, 0), "J4": (76.22, Y0 - 3.0, 0),
            "J1": (3.2, 58.54, 90), "J5": (3.2, 72.54, 90)}

SHEET_OF_BLOCK = {"1 Power": "Power", "2 Inputs": "Inputs", "3 Watchdog and UI": "Watchdog_UI",
                  "4 Memory and MAC": "Memory_MAC", "5 Ethernet module": "Ethernet",
                  "6 Discovery interface": "Discovery", "7 Mechanical": "Discovery"}
SHEET_FILE = {"Power": "1_Power.kicad_sch", "Inputs": "2_Inputs.kicad_sch",
              "Watchdog_UI": "3_Watchdog_UI.kicad_sch", "Memory_MAC": "4_Memory_MAC.kicad_sch",
              "Ethernet": "5_Ethernet.kicad_sch", "Discovery": "6_Discovery.kicad_sch"}


def mm(v):
    return pcbnew.FromMM(v)


def V(x, y):
    return pcbnew.VECTOR2I(mm(OX + x), mm(OY + y))


def to_board(pos):
    return pcbnew.ToMM(pos.x) - OX, pcbnew.ToMM(pos.y) - OY


# ------------------------------------------------------------------ building
class Builder:
    def __init__(self):
        self.b = pcbnew.BOARD()
        self.nets = {}
        self.fps = {}

    def net(self, name):
        if name not in self.nets:
            ni = pcbnew.NETINFO_ITEM(self.b, name)
            self.b.Add(ni)
            self.nets[name] = ni
        return self.nets[name]

    def footprints(self):
        missing = sorted(set(P) - set(PLACE))
        assert not missing, f"no position for {missing}"
        for ref in sorted(P):
            value, pn, fpt, block, pins, notes = P[ref]
            lid, fpn, pinmap = gen_kicad.kicad_part(ref)
            lib, name = fpn.split(":")
            fp = pcbnew.FootprintLoad(os.path.join(FPDIR, lib + ".pretty"), name)
            assert fp is not None, fpn
            fp.SetFPID(pcbnew.LIB_ID(lib, name))
            fp.SetReference(ref)
            fp.SetValue("M3" if ref.startswith("H") else value)     # as in the schematic
            sheet = SHEET_OF_BLOCK[block]
            fp.SetPath(pcbnew.KIID_PATH(f"{gen_kicad.U('sheet', sheet)}/{gen_kicad.U(sheet, 'sym', ref)}"))
            fp.SetSheetname(sheet)
            fp.SetSheetfile(SHEET_FILE[sheet])
            x, y, rot = PLACE[ref]
            self.b.Add(fp)
            fp.SetPosition(V(x, y))
            fp.SetOrientationDegrees(rot)
            ref_txt = fp.Reference()
            ref_txt.SetTextSize(pcbnew.VECTOR2I(mm(0.7), mm(0.7)))
            ref_txt.SetTextThickness(mm(0.1))
            if ref.startswith("H"):
                ref_txt.SetVisible(False)
            if ref in REF_TEXT:                    # terminal blocks: name on the body, not off the edge
                tx, ty, trot = REF_TEXT[ref]
                ref_txt.SetPosition(V(tx, ty))
                ref_txt.SetTextAngleDegrees(trot)
            by_pad = {}
            for our, (pname, net) in pins.items():
                num = pinmap[our] if pinmap else our
                kname = f"Pin_{num}" if ref.startswith("J") else pname   # generic Conn_ symbols
                by_pad[num] = net or f"unconnected-({ref}-{kname}-Pad{num})"    # KiCad's name
            for pad in fp.Pads():
                net = by_pad.get(pad.GetNumber())
                if net:
                    pad.SetNet(self.net(net))
            self.fps[ref] = fp

    def pad(self, ref, num):
        for p in self.fps[ref].Pads():
            if p.GetNumber() == num:
                return to_board(p.GetPosition())
        raise KeyError(ref + "." + num)

    def track(self, net, pts, width=0.3, layer=pcbnew.F_Cu):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(self.b)
            t.SetStart(V(x1, y1))
            t.SetEnd(V(x2, y2))
            t.SetWidth(mm(width))
            t.SetLayer(layer)
            t.SetNet(self.net(net))
            t.SetLocked(True)
            self.b.Add(t)

    def field_routes(self):
        """Input side of every channel, routed by hand so it stays compact and
        isolated (the autorouter only sees these as fixed copper)."""
        for n in range(1, 9):
            xc = ch_x(n)
            term = "J3" if n <= 4 else "J4"
            i = n if n <= 4 else n - 4
            inp, inm = self.pad(term, str(2 * i - 1)), self.pad(term, str(2 * i))
            r1, r2 = self.pad(f"R{100 + n}", "1"), self.pad(f"R{100 + n}", "2")
            dk, da = self.pad(f"D{100 + n}", "1"), self.pad(f"D{100 + n}", "2")
            lk, la = self.pad(f"LED{100 + n}", "1"), self.pad(f"LED{100 + n}", "2")
            oa, ok = self.pad(f"U{100 + n}", "1"), self.pad(f"U{100 + n}", "2")
            # sanity: the geometry below assumes this arrangement
            assert abs(inp[0] - (xc - 2.54)) < 0.01 and abs(inm[0] - (xc + 2.54)) < 0.01, n
            assert r1[0] < r2[0] and dk[0] > da[0] and lk[1] < la[1] and oa[0] > ok[0], n
            d = r1[0] - inp[0]
            self.track(f"IN{n}+", [inp, (inp[0], r1[1] - d), r1])
            # IN- passes under R between its pads, to D (anode) and the LED (cathode)
            self.track(f"IN{n}-", [inm, (inm[0], inm[1] + 2.0), (xc, inm[1] + 4.54), (xc, da[1] - 2.0),
                                   (da[0], da[1] - 2.0 + (xc - da[0])), da])
            self.track(f"IN{n}-", [da, (lk[0], da[1] + (da[0] - lk[0])), lk])
            xr = xc + 2.54
            self.track(f"N_A{n}", [r2, (xr, r2[1] + (xr - r2[0])), (xr, oa[1] - (xr - oa[0])), oa])
            self.track(f"N_A{n}", [(xr, dk[1] - (xr - dk[0])), dk])
            self.track(f"N_K{n}", [la, (la[0], ok[1] - (ok[0] - la[0])), ok])

    def outline(self):
        r = pcbnew.PCB_SHAPE(self.b, pcbnew.SHAPE_T_RECT)
        r.SetStart(V(0, 0))
        r.SetEnd(V(W, H))
        r.SetLayer(pcbnew.Edge_Cuts)
        r.SetWidth(mm(0.1))
        self.b.Add(r)

    def text(self, s, x, y, size=0.8, just=0, rot=0, layer=pcbnew.F_SilkS):
        t = pcbnew.PCB_TEXT(self.b)
        t.SetText(s)
        t.SetLayer(layer)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(max(0.1, size * 0.15)))
        t.SetHorizJustify({-1: pcbnew.GR_TEXT_H_ALIGN_LEFT, 0: pcbnew.GR_TEXT_H_ALIGN_CENTER,
                           1: pcbnew.GR_TEXT_H_ALIGN_RIGHT}[just])
        t.SetPosition(V(x, y))
        t.SetTextAngleDegrees(rot)
        self.b.Add(t)

    def silkscreen(self):
        for n in range(1, 9):
            xc = ch_x(n)
            self.text(f"{n}+", xc - 2.54, Y0 + 5.5, 0.7)
            self.text(f"{n}-", xc + 2.54, Y0 + 5.5, 0.7)
        self.text("+24V", 12.2, 61.08, 0.7, -1)
        self.text("0V", 12.2, 56.0, 0.7, -1)
        self.text("TAMPER", 12.3, 69.0, 0.7, 0, 90)
        self.text("WDT", 32.3, 75.4, 0.7)
        self.text("RESET", 17.25, 94.6, 0.8)
        self.text("FACTORY", 29.25, 94.6, 0.8)
        for k, s in enumerate(["3V3", "TX", "RX", "GND"]):
            self.text(s, 44.2, 80.0 + 2.54 * k, 0.7, -1)
        self.text("W5500", 52.0, 95.73, 0.8, 1)
        for pin, (pname, net) in P["J9"][4].items():
            x, y = self.pad("J9", pin)
            self.text(pname, x, y + 1.9 if int(pin) % 2 else y - 1.9, 0.6)
        self.text("FAM-PROTO v0.1", 65.0, 72.2, 1.2)
        self.text("FireAlarm-Monitor", 65.0, 74.2, 0.8)
        for pin, (pname, net) in P["J10"][4].items():
            x, y = self.pad("J10", pin)
            if int(pin) % 2:
                self.text(pname, x - 1.6, y, 0.7, 1)
            else:
                self.text(pname, x + 1.6, y, 0.7, -1)
        self.text("to DISCOVERY", 88.3, 49.0, 0.7)

    def place_refs(self):
        """Put each reference name where it covers no pad and no other text:
        above, below, left or right of the part; if nowhere fits, only on the
        assembly drawing (F.Fab), so the silkscreen stays readable."""
        def box(item, grow=0.1):
            bb = item.GetBoundingBox()
            return (pcbnew.ToMM(bb.GetLeft()) - grow, pcbnew.ToMM(bb.GetTop()) - grow,
                    pcbnew.ToMM(bb.GetRight()) + grow, pcbnew.ToMM(bb.GetBottom()) + grow)

        def hit(a, b):
            return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]

        def gap(a, b):                       # distance between two boxes (0 if they touch)
            dx = max(b[0] - a[2], a[0] - b[2], 0)
            dy = max(b[1] - a[3], a[1] - b[3], 0)
            return math.hypot(dx, dy)

        pads = [box(p, 0.2) for fp in self.fps.values() for p in fp.Pads()]
        holes = [box(fp, 0.0) for r, fp in self.fps.items() if r.startswith("H")]
        texts = [box(t) for t in self.b.Drawings() if isinstance(t, pcbnew.PCB_TEXT)]
        texts += [box(self.fps[r].Reference()) for r in REF_TEXT]
        edge = (OX + 0.6, OY + 0.6, OX + W - 0.6, OY + H - 0.6)

        def court(fp):
            c = fp.GetCourtyard(pcbnew.F_CrtYd)
            bb = c.BBox() if c.OutlineCount() else fp.GetBoundingBox(False)
            return (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
                    pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))
        bodies = {r: court(fp) for r, fp in self.fps.items()}
        moved = 0
        for ref in sorted(self.fps, key=lambda r: (-len(r), r)):
            fp = self.fps[ref]
            if ref.startswith("H") or ref in REF_TEXT:
                continue
            t = fp.Reference()
            t.SetTextAngleDegrees(0)
            c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox() if fp.GetCourtyard(pcbnew.F_CrtYd).OutlineCount()                 else fp.GetBoundingBox(False)
            l, tp, r, bt = (pcbnew.ToMM(c.GetLeft()) - OX, pcbnew.ToMM(c.GetTop()) - OY,
                            pcbnew.ToMM(c.GetRight()) - OX, pcbnew.ToMM(c.GetBottom()) - OY)
            cx, cy = (l + r) / 2, (tp + bt) / 2
            half_w = len(ref) * 0.35
            spots = [(cx, tp - 0.5), (cx, bt + 0.5), (r + half_w + 0.2, cy), (l - half_w - 0.2, cy),
                     (cx, tp - 1.3), (cx, bt + 1.3), (r + half_w + 0.2, tp), (r + half_w + 0.2, bt),
                     (l - half_w - 0.2, tp), (l - half_w - 0.2, bt)]
            for x, y in spots:
                t.SetPosition(V(x, y))
                b = box(t)
                inside = edge[0] <= b[0] and edge[1] <= b[1] and b[2] <= edge[2] and b[3] <= edge[3]
                others = [v for k, v in bodies.items() if k != ref]
                own = gap(b, bodies[ref])            # the name must sit nearer its own part
                near = all(gap(b, o) > own + 0.3 for o in others)
                if inside and near and not any(hit(b, o) for o in pads + holes + texts + others):
                    texts.append(b)
                    break
            else:
                t.SetPosition(fp.GetPosition())
                t.SetLayer(pcbnew.F_Fab)
                moved += 1
        print(f"reference names: {len(self.fps) - 4 - len(REF_TEXT) - moved} on the silkscreen, "
              f"{moved} only on the assembly drawing (F.Fab)")


# ------------------------------------------------------------------ copper pours
def zone(board, net, layer, pts, priority=0):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    z.SetNet(board.FindNet(net))
    z.SetAssignedPriority(priority)
    z.SetLocalClearance(mm(0.3))
    z.SetMinThickness(mm(0.25))
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)   # SMD pads solid, THT pads with spokes
    z.SetThermalReliefGap(mm(0.4))
    z.SetThermalReliefSpokeWidth(mm(0.5))
    o = z.Outline()
    o.NewOutline()
    for x, y in pts:
        o.Append(mm(OX + x), mm(OY + y))
    board.Add(z)


PLANE = [(0.5, FIELD_LIMIT), (W - 0.5, FIELD_LIMIT), (W - 0.5, H - 0.5), (0.5, H - 0.5)]


def gnd_groups(board):
    """Fill islands of the GND pours, grouped by what joins them (vias, THT pads,
    tracks, SMD pads). Returns a list of groups; each group is [(layer, outline)]."""
    isl = []
    for z in board.Zones():
        if z.GetNetname() == "GND":
            ps = z.GetFilledPolysList(z.GetLayer())
            isl += [(z.GetLayer(), ps.Outline(i)) for i in range(ps.OutlineCount())]
    par = list(range(len(isl)))

    def root(k):
        while par[k] != k:
            k = par[k]
        return k

    def join(pts, layers):
        hit = [k for k, (l, ch) in enumerate(isl) if l in layers and any(ch.PointInside(p) for p in pts)]
        for k in hit[1:]:
            par[root(k)] = root(hit[0])

    both = (pcbnew.F_Cu, pcbnew.B_Cu)
    for t in board.GetTracks():
        if t.GetNetname() == "GND":
            if t.GetClass() == "PCB_VIA":
                join([t.GetPosition()], both)
            else:
                join([t.GetStart(), t.GetEnd()], (t.GetLayer(),))
    for f in board.GetFootprints():
        for p in f.Pads():
            if p.GetNetname() == "GND":
                join([p.GetPosition()], both if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH else (f.GetLayer(),))
    groups = {}
    for k, item in enumerate(isl):
        groups.setdefault(root(k), []).append(item)
    return list(groups.values())


def stitch_islands(board):
    """Routing can cut the GND pours into pieces that touch only SMD pads. Join every
    piece to the main GND copper with a via placed where both layers have GND fill."""
    r = mm(0.65)                    # via radius 0.3 + room; the fill already keeps the clearance
    ring = [(0, 0)] + [(int(r * math.cos(k * math.pi / 8)), int(r * math.sin(k * math.pi / 8))) for k in range(16)]

    def inside(ch, x, y):
        return all(ch.PointInside(pcbnew.VECTOR2I(x + dx, y + dy)) for dx, dy in ring)

    added = 0
    for _ in range(10):
        groups = sorted(gnd_groups(board), key=lambda g: -sum(ch.Area() for _, ch in g))
        main, progress = groups[0], False
        for g in groups[1:]:
            spot = None
            for l, ch in g:
                others = [c for ml, c in main if ml != l]
                bb = ch.BBox()
                for x in range(bb.GetLeft(), bb.GetRight(), mm(0.1)):
                    for y in range(bb.GetTop(), bb.GetBottom(), mm(0.1)):
                        if inside(ch, x, y) and any(inside(c, x, y) for c in others):
                            spot = (x, y)
                            break
                    if spot:
                        break
                if spot:
                    break
            if spot:
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(pcbnew.VECTOR2I(*spot))
                v.SetWidth(mm(0.6))
                v.SetDrill(mm(0.3))
                v.SetNet(board.FindNet("GND"))
                board.Add(v)
                added += 1
                progress = True
                break                       # refill, regroup
        if not progress:
            break
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    print("GND stitching vias added:", added, "| GND copper groups left:", len(gnd_groups(board)))


def add_zones(board, layers=(pcbnew.B_Cu, pcbnew.F_Cu)):
    """GND pours below the isolation line. The bottom one goes in BEFORE routing:
    Freerouting then treats it as a GND plane and joins every GND pad to it with a
    via, instead of drawing long GND tracks. The top one is added after routing."""
    for layer in layers:
        zone(board, "GND", layer, PLANE)
    # No separate +3V3 pour under the U6 tab: the routing splits it into islands, and
    # U6 only drops (5 - 3.3) V x ~0.16 A = 0.3 W here (the Discovery has its own 3V).


# ------------------------------------------------------- rules in the project
def netclass(name, width, clearance, via=(0.6, 0.3), priority=0):
    return {"bus_width": 12, "clearance": clearance, "diff_pair_gap": 0.25, "diff_pair_via_gap": 0.25,
            "diff_pair_width": 0.2, "line_style": 0, "microvia_diameter": 0.3, "microvia_drill": 0.1,
            "name": name, "pcb_color": "rgba(0, 0, 0, 0.000)", "priority": priority,
            "schematic_color": "rgba(0, 0, 0, 0.000)", "track_width": width,
            "via_diameter": via[0], "via_drill": via[1], "wire_width": 6}


def write_rules():
    pro = {}
    if os.path.exists(PRO):
        with open(PRO, encoding="utf-8") as fh:
            pro = json.load(fh)
    patterns = ([{"netclass": "Power", "pattern": n} for n in POWER] +
                [{"netclass": "HV24", "pattern": n} for n in HV24] +
                [{"netclass": "Field", "pattern": n} for n in FIELD_PATTERNS])
    pro["net_settings"] = {
        "classes": [netclass("Default", 0.25, 0.2, priority=2147483647),
                    netclass("Power", 0.5, 0.2, (0.8, 0.4), 0),
                    netclass("HV24", 0.6, 0.2, (0.8, 0.4), 1),
                    netclass("Field", 0.3, 0.25, (0.8, 0.4), 2)],
        "meta": {"version": 4}, "net_colors": None, "netclass_assignments": None,
        "netclass_patterns": patterns}
    pro["board"] = {"design_settings": {
        "meta": {"version": 2},
        "rules": {"min_clearance": 0.2, "min_copper_edge_clearance": 0.3, "min_track_width": 0.2,
                  "min_via_diameter": 0.6, "min_through_hole_diameter": 0.3, "min_via_annular_width": 0.13,
                  "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25, "min_silk_clearance": 0.0,
                  "min_text_height": 0.6, "min_text_thickness": 0.08, "min_connection": 0.0,
                  "min_resolved_spokes": 1, "allow_blind_buried_vias": False, "allow_microvias": False,
                  "max_error": 0.005, "use_height_for_length_calcs": True},
        "rule_severities": {"silk_over_copper": "ignore", "silk_overlap": "ignore",
                            "lib_footprint_issues": "ignore", "lib_footprint_mismatch": "ignore",
                            "text_height": "warning", "text_thickness": "warning"},
        "track_widths": [0.0, 0.25, 0.3, 0.5, 0.6], "via_dimensions": [{"diameter": 0.0, "drill": 0.0}],
        "diff_pair_dimensions": [], "drc_exclusions": []}}
    with open(PRO, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(pro, fh, indent=2)
    with open(os.path.join(KDIR, "FAM-PROTO.kicad_dru"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write('(version 1)\n'
                 '# docs/06 section 5: the field side of the inputs (terminals, R101-108,\n'
                 '# D101-108, LED101-108, opto pins 1-2) keeps 3 mm from everything else.\n'
                 '(rule "input isolation 3 mm"\n'
                 '  (constraint clearance (min 3mm))\n'
                 "  (condition \"A.hasNetclass('Field') && !B.hasNetclass('Field')\"))\n")


# ------------------------------------------------------------------ routing
def java():
    for root, dirs, files in os.walk(JAVA_GLOB):
        if "java.exe" in files and root.endswith("bin"):
            return os.path.join(root, "java.exe")
    return shutil.which("java")


def autoroute(board):
    dsn = os.path.join(KDIR, "FAM-PROTO.dsn")
    ses = os.path.join(KDIR, "FAM-PROTO.ses")
    if os.path.exists(ses):
        os.remove(ses)
    assert pcbnew.ExportSpecctraDSN(board, dsn), "DSN export failed"
    # Freerouting rounds a little under the limit (0.1987 mm for 0.2): give it 3 % more room.
    with open(dsn, encoding="utf-8") as fh:
        text = fh.read()
    text = re.sub(r"\(clearance ([\d.]+)", lambda m: f"(clearance {float(m.group(1)) * 1.03:.1f}", text)
    with open(dsn, "w", encoding="utf-8") as fh:
        fh.write(text)
    print("Freerouting ...", flush=True)
    r = subprocess.run([java(), "-jar", FREEROUTING, "-de", dsn, "-do", ses, "-mp", "60", "-l", "en"],
                       capture_output=True, text=True, timeout=1800)
    log = (r.stdout + r.stderr).splitlines()
    for line in log:
        if any(k in line for k in ("unrouted", "Auto-routing was completed", "optimization", "ERROR")):
            print("  ", line[-150:])
    assert os.path.exists(ses), "Freerouting wrote no session file"
    fixed = [(t.GetStart(), t.GetEnd(), t.GetNetname(), t.GetWidth(), t.GetLayer())
             for t in board.GetTracks() if t.IsLocked()]
    assert pcbnew.ImportSpecctraSES(board, ses), "SES import failed"
    have = {(t.GetStart().x, t.GetStart().y, t.GetEnd().x, t.GetEnd().y) for t in board.GetTracks()}
    readded = 0
    for s, e, net, w, layer in fixed:          # make sure the hand-routed tracks survived
        if (s.x, s.y, e.x, e.y) not in have and (e.x, e.y, s.x, s.y) not in have:
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(s)
            t.SetEnd(e)
            t.SetWidth(w)
            t.SetLayer(layer)
            t.SetNet(board.FindNet(net))
            board.Add(t)
            readded += 1
    for t in board.GetTracks():
        if is_field(t.GetNetname()):
            t.SetLocked(True)
    print(f"  imported {ses}; hand-routed tracks re-added: {readded}")
    for f in (dsn, ses):
        os.remove(f)


def main():
    if "--zones-only" in sys.argv:            # redo the pours, keep placement and routing
        board = pcbnew.LoadBoard(PCB)
        if len(board.Zones()) == 0:
            add_zones(board)
        for z in board.Zones():
            z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        stitch_islands(board)
        pcbnew.SaveBoard(PCB, board)
        print("zones refilled in", PCB)
        return
    bl = Builder()
    for ref, (value, pn, fp, block, pins, notes) in P.items():
        for pname, net in pins.values():
            if net:
                bl.net(net)
    bl.footprints()
    bl.outline()
    bl.field_routes()
    bl.silkscreen()
    bl.place_refs()
    write_rules()
    bl.b.SetFileName(PCB)
    pcbnew.SaveBoard(PCB, bl.b)
    print("placed", len(bl.fps), "parts")
    if "--place-only" in sys.argv:
        board = pcbnew.LoadBoard(PCB)
        add_zones(board)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        pcbnew.SaveBoard(PCB, board)
        return

    board = pcbnew.LoadBoard(PCB)          # reload: picks up the net classes of the project
    add_zones(board, (pcbnew.B_Cu,))
    autoroute(board)
    add_zones(board, (pcbnew.F_Cu,))
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    stitch_islands(board)
    pcbnew.SaveBoard(PCB, board)
    print("wrote", PCB)


if __name__ == "__main__":
    main()

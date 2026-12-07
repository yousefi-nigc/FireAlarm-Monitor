"""Draw the FAM-PROTO schematic (6 sheets) from the same data as gen_proto.py.

Output in hardware/proto/schematic/:
  FAM-PROTO_sheet1_Power.svg ... sheet6   one SVG per sheet
  FAM-PROTO_schematic.pdf                 all sheets, one page each

Connections are drawn with net labels (blue text): pins with the same label
are connected, exactly like global net labels in Altium. Ground symbol = GND,
arrow symbol = power rail.

Run:  python draw_proto.py      (needs: pip install schemdraw)
"""
import os
import sys

import matplotlib
matplotlib.use("Agg")
from matplotlib.backends.backend_pdf import PdfPages  # noqa: E402
import schemdraw  # noqa: E402
import schemdraw.elements as elm  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_proto  # noqa: E402

P = gen_proto.P
OUT = os.path.join(HERE, "schematic")
SUPPLIES = {"+24V_IN", "+24V_P", "+5V", "+3V3", "DISCO_5V"}
NET_COLOR = "#1f4fbf"
L = 3.0                      # length of a two-terminal part
DATE = "1405/08/27 (2026-11-17)"

schemdraw.use("matplotlib")
drawn = set()                # refs drawn on any sheet
pins_drawn = {}              # (ref, pin) -> net, for the self-check


def text(d, xy, s, **kw):
    d.add(elm.Label().at(xy).label(s, **kw))


def net_end(d, xy, net, where, ref, pin):
    """Draw what is at the end of a pin: ground, power arrow or net label."""
    pins_drawn[(ref, pin)] = net
    x, y = xy
    if not net:
        text(d, (x, y + (0.3 if where == "top" else -0.3)), "NC", fontsize=8, color="grey")
        return
    if net == "GND":
        if where == "top":
            d.add(elm.Line().at(xy).up(0.5))
            text(d, (x, y + 0.9), "GND", color=NET_COLOR, fontsize=9)
        elif where in ("left", "right"):
            stub = d.add(elm.Line().at(xy).left(0.8) if where == "left" else elm.Line().at(xy).right(0.8))
            d.add(elm.Ground().at(stub.end))
        else:
            d.add(elm.Ground().at(xy))
        return
    if net in SUPPLIES and where == "top":
        d.add(elm.Vdd().at(xy).label(net, loc="right", fontsize=9, color=NET_COLOR))
        return
    if where == "top":
        d.add(elm.Line().at(xy).up(0.5))
        text(d, (x, y + 0.9), net, color=NET_COLOR, fontsize=9)
    elif where == "bottom":
        d.add(elm.Line().at(xy).down(0.5))
        text(d, (x, y - 0.9), net, color=NET_COLOR, fontsize=9)
    elif where == "left":
        d.add(elm.Line().at(xy).left(0.8))
        text(d, (x - 0.9, y), net, color=NET_COLOR, fontsize=9, halign="right")
    else:
        d.add(elm.Line().at(xy).right(0.8))
        text(d, (x + 0.9, y), net, color=NET_COLOR, fontsize=9, halign="left")


def symbol(ref, value, pins):
    if ref.startswith("LED"):
        return elm.LED, ("A", "K")
    if ref.startswith("D"):
        return (elm.Zener if "SMBJ" in value else elm.Diode), ("A", "K")
    if ref.startswith(("R",)):
        return elm.Resistor, ("1", "2")
    if ref.startswith("C"):
        return (elm.Capacitor, ("+", "-")) if "+" in pins else (elm.Capacitor, ("1", "2"))
    if ref.startswith("L"):
        return elm.Inductor2, ("1", "2")
    if ref.startswith("F"):
        return elm.Fuse, ("1", "2")
    if ref.startswith("SW"):
        return elm.Button, ("1", "2")
    if ref.startswith("JP"):
        return elm.Switch, ("1", "2")
    raise ValueError(ref)


def two_terminal(d, ref, x, y):
    value, pn, fp, block, pins, notes = P[ref]
    cls, (p1, p2) = symbol(ref, value, pins)
    kw = {"polar": True} if cls is elm.Capacitor and "+" in pins else {}
    top, bot = p1, p2
    flip = cls in (elm.Diode, elm.Zener, elm.LED) and pins["A"][1] == "GND"
    if flip:                                   # keep GND at the bottom
        top, bot = "K", "A"
    e = cls(**kw).at((x, y)).down().length(L)
    if flip:
        e = e.reverse()
    e = d.add(e)
    net_end(d, e.start, pins[top][1], "top", ref, top)
    net_end(d, e.end, pins[bot][1], "bottom", ref, bot)
    lab = f"{ref}\n{value}"
    if ref.startswith("JP"):
        lab += "\n(jumper)"
    text(d, (x + (0.95 if ref.startswith("LED") else 0.55), y - L / 2), lab, halign="left", fontsize=8)
    drawn.add(ref)


def ic(d, ref, x, y, sides, w=None):
    """Box with pins; sides = {pin: 'left'|'right'|'top'|'bottom'}."""
    value, pn, fp, block, pins, notes = P[ref]

    def order(p):
        n = int(p) if p.isdigit() else list(pins).index(p)
        # schemdraw stacks left/right pins from the bottom up: list them in
        # descending order so pin numbers read top to bottom
        return -n if sides[p] in ("left", "right") else n
    icpins = [elm.IcPin(name=pins[p][0], pin=p, side=sides[p], anchorname=f"p{p}")
              for p in sorted(pins, key=order)]
    kw = {"pins": icpins, "pinspacing": 1.0, "edgepadH": 0.7, "edgepadW": 0.7}
    if w:
        kw["size"] = w
    e = d.add(elm.Ic(**kw).at((x, y)).right().label(f"{ref}\n{value}", loc="top", fontsize=9))
    for p in pins:
        net_end(d, getattr(e, f"p{p}"), pins[p][1], sides[p], ref, p)
    if notes:
        c = getattr(e, "center")
        low = min(getattr(e, f"p{p}")[1] for p in pins)
        text(d, (c[0], low - (2.6 if "bottom" in sides.values() else 1.2)), notes, fontsize=7, color="#b00020")
    drawn.add(ref)
    return e


def frame(d, n, title, notes):
    text(d, (0, 4.5), f"FAM-PROTO v0.1  -  Sheet {n}/6: {title}", halign="left", fontsize=14)
    text(d, (0, 3.6), f"FireAlarm-Monitor prototype carrier for STM32F4DISCOVERY   |   {DATE}   |   "
                      f"blue text = net label (same name = connected)", halign="left", fontsize=8, color="grey")
    for i, s in enumerate(notes):
        text(d, (0, 2.8 - 0.6 * i), "- " + s, halign="left", fontsize=8, color="#b00020")


def grid(d, refs, x0, y0, dx=3.6, dy=7.0, per_row=8):
    for i, r in enumerate(refs):
        two_terminal(d, r, x0 + (i % per_row) * dx, y0 - (i // per_row) * dy)


# ------------------------------------------------------------------ sheets
def sheet1(d):
    frame(d, 1, "Power: 24V protection, 24V->5V buck, 5V->3.3V LDO, 24V sense", [
        "U5: CHECK SOT-23-6 pin order against the TI LMR16006 datasheet.",
        "D3 is required (LMR16006 is non-synchronous). Keep the VIN-C2-U5-D3-L1-C5 loop small.",
        "C8 must be tantalum (AMS1117 stability). JP2 OPEN by default: Discovery powered from its USB."])
    ic(d, "J1", 0, -4, {"1": "right", "2": "right"})
    grid(d, ["F1", "D1", "D2", "C1", "C2", "C3", "R30", "R31", "C30"], 7, -3, per_row=9)
    ic(d, "U5", 2, -13, {"5": "left", "4": "left", "2": "left", "1": "right", "6": "right", "3": "right"})
    grid(d, ["R3", "C4", "D3", "L1", "R1", "R2", "C5", "C6"], 13, -12)
    ic(d, "U6", 2, -22, {"3": "left", "1": "left", "2": "right"})
    grid(d, ["C7", "C8", "C9", "R4", "LED1", "JP2"], 13, -21)


def sheet2(d):
    frame(d, 2, "8 isolated inputs (PC817), identical channels", [
        "Field side (terminals, R101-108, LED101-108, D101-108, opto pins 1-2) at least 3 mm from the logic side.",
        "No GND copper under the field side. IN-n are NOT connected to GND.",
        "Active input -> opto on -> MCU pin LOW. Current about 4.5 mA at 24 V."])
    ic(d, "J3", 0, -14, {str(i): "right" for i in range(1, 9)})
    ic(d, "J4", 0, -27, {str(i): "right" for i in range(1, 9)})
    for n in range(1, 9):
        y = -3 - (n - 1) * 6.6
        x = 9
        two_terminal(d, f"R{100 + n}", x, y)
        two_terminal(d, f"D{100 + n}", x + 3.8, y)
        two_terminal(d, f"LED{100 + n}", x + 7.6, y)
        ic(d, f"U{100 + n}", x + 13.5, y - 1.0, {"1": "left", "2": "left", "4": "right", "3": "right"})
        two_terminal(d, f"R{110 + n}", x + 21, y)
        two_terminal(d, f"C{110 + n}", x + 24.6, y)


def sheet3(d):
    frame(d, 3, "External watchdog, reset, buttons, tamper, debug UART", [
        "U9: CHECK SOT-23-5 pin order against the TI TPS3823 datasheet.",
        "D10: U9 may only pull NRST low (its RESET output is push-pull). JP1 OPEN while debugging.",
        "J7 to a USB-serial adapter (3.3 V): adapter RX -> pin 2 (DBG_TX), adapter TX -> pin 3 (DBG_RX)."])
    ic(d, "U9", 2, -5, {"5": "left", "3": "left", "4": "left", "1": "right", "2": "bottom"})
    grid(d, ["D10", "SW2", "JP1", "C33"], 14, -3)
    ic(d, "J5", 2, -15, {"1": "right", "2": "right"})
    ic(d, "J7", 2, -21, {"1": "right", "2": "right", "3": "right", "4": "right"})
    grid(d, ["SW1", "RB1", "CB1", "RT1", "CT1"], 14, -14)


def sheet4(d):
    frame(d, 4, "Serial flash W25Q64 and MAC address EEPROM 24AA02E48", [
        "U4: CHECK SOT-23-5 pin order against the Microchip 24AA02E48 datasheet.",
        "Flash /WP and /HOLD pulled high. EEPROM I2C address 0x50, MAC at 0xFA-0xFF.",
        "RS1-RS3 (33R) near J10, RS4 near U3: damping for the jumper wires."])
    ic(d, "U3", 2, -5, {"1": "left", "6": "left", "5": "left", "3": "left", "7": "left",
                        "2": "right", "8": "left", "4": "bottom"})
    grid(d, ["RF1", "RF2", "RF3", "CF1", "RS1", "RS2", "RS3", "RS4"], 15, -3)
    ic(d, "U4", 2, -16, {"1": "left", "3": "left", "4": "left", "2": "bottom", "5": "right"})
    grid(d, ["R7", "R8", "C12"], 15, -15)


def sheet5(d):
    frame(d, 5, "Ethernet: socket for a W5500 module (WIZ850io or equivalent)", [
        "J9 pin ORDER = YOUR MODULE. Buy the module first, then build this footprint from it.",
        "CW1/CW2/CW3 close to the socket. Short SPI traces, away from the buck inductor L1.",
        "JP3: 1-2 = 3.3 V (default, WIZ850io); 2-3 = 5 V ONLY for modules with their own regulator.",
        "RS5-RS7 (33R) near J10, RS8 near J9: damping for the jumper wires."])
    ic(d, "J9", 2, -13, {str(i): "right" for i in range(1, 9)})
    grid(d, ["RW1", "RW2", "RW3", "CW3", "CW1", "CW2", "RS5", "RS6", "RS7", "RS8"], 15, -3)
    ic(d, "JP3", 15, -20, {"1": "left", "2": "bottom", "3": "right"})


def sheet6(d):
    frame(d, 6, "J10: jumper wires to the STM32F4DISCOVERY", [
        "Each J10 pin goes by jumper wire to the Discovery pin named next to it (printed on the Discovery).",
        "Print these Discovery pin names on the silkscreen next to J10. Pin 1 (5V) only through JP2.",
        "Discovery notes (X3 crystal, PA0 button, PE3, PA9): see docs/05-board-bringup.md."])
    value, pn, fp, block, pins, notes = P["J10"]
    sides = {p: ("left" if int(p) % 2 else "right") for p in pins}
    e = ic(d, "J10", 6, -22, sides)
    for p, (pname, net) in pins.items():
        a = getattr(e, f"p{p}")
        side = sides[p]
        dx = -5.6 if side == "left" else 5.6
        text(d, (a[0] + dx, a[1]), f"-> {pname}", fontsize=9, color="#1b7f2a",
             halign="right" if side == "left" else "left")


SHEETS = [("Power", sheet1), ("Inputs", sheet2), ("Watchdog_UI", sheet3),
          ("Memory_MAC", sheet4), ("Ethernet", sheet5), ("Discovery", sheet6)]


def main():
    os.makedirs(OUT, exist_ok=True)
    pdf_path = os.path.join(OUT, "FAM-PROTO_schematic.pdf")
    with PdfPages(pdf_path) as pdf:
        for i, (name, fn) in enumerate(SHEETS, start=1):
            d = schemdraw.Drawing(show=False, unit=2, fontsize=9, lw=1.1)
            fn(d)
            fig = d.draw(show=False)
            svg = os.path.join(OUT, f"FAM-PROTO_sheet{i}_{name}.svg")
            d.save(svg)
            pdf.savefig(fig.fig)
            print("wrote", os.path.basename(svg))
    print("wrote", os.path.basename(pdf_path))

    # self-check: every component pin drawn exactly with its netlist net
    missing = []
    for ref, (value, pn, fp, block, pins, notes) in P.items():
        if block == "7 Mechanical":
            continue
        for p, (pname, net) in pins.items():
            if pins_drawn.get((ref, p), "<not drawn>") != net:
                missing.append(f"{ref}.{p} ({net}) -> {pins_drawn.get((ref, p), 'not drawn')}")
    print("self-check:", "all pins drawn with the right net" if not missing else f"{len(missing)} problems")
    for m in missing:
        print("  ", m)


if __name__ == "__main__":
    main()

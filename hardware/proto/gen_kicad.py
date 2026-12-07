"""Generate the FAM-PROTO KiCad project (KiCad 8/9/10) from gen_proto.py.

Output: hardware/proto/kicad/
  FAM-PROTO.kicad_pro, FAM-PROTO.kicad_sch (root) and 6 sheets:
  1_Power, 2_Inputs, 3_Watchdog_UI, 4_Memory_MAC, 5_Ethernet, 6_Discovery

Symbols come from the official KiCad libraries (embedded in the files),
footprints are assigned. Every pin gets a short wire and a global label with
its net name (or a power symbol for GND/+3V3/+5V), so the sheets connect
exactly like the netlist. Then open in KiCad: PCB Editor -> Update PCB from
Schematic (F8).

Run:  python gen_kicad.py
"""
import json
import math
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_proto  # noqa: E402
import kicad_lib as kl  # noqa: E402

P = gen_proto.P
OUT = os.path.join(HERE, "kicad")
PROJECT = "FAM-PROTO"
ROOT_UUID = str(uuid.uuid5(uuid.NAMESPACE_URL, "fam-proto/root"))
G = 2.54
STUB = 2.54
POWER_SYMS = {"GND": "power:GND", "+3V3": "power:+3V3", "+5V": "power:+5V"}
DATE = "2026-11-17"


def U(*key):
    """Stable UUIDs, so regenerating does not change every file."""
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "fam-proto/" + "/".join(map(str, key))))


def q(s):
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'


def f(v):
    return f"{v:.4f}".rstrip("0").rstrip(".")


# ------------------------------------------------- part -> symbol/footprint
def kicad_part(ref):
    value, pn, fp, block, pins, notes = P[ref]
    two = {"1": "1", "2": "2"}
    diode = {"K": "1", "A": "2"}
    if ref.startswith("LED"):
        return "Device:LED", "LED_SMD:LED_0805_2012Metric", diode
    if ref in ("D1", "D3"):
        return "Device:D_Schottky", "Diode_SMD:D_SMA", diode
    if ref == "D2":
        return "Device:D_Zener", "Diode_SMD:D_SMB", diode
    if ref == "D10":
        return "Diode:BAT54J", "Diode_SMD:D_SOD-323F", diode
    if ref.startswith("D"):
        return "Diode:1N4148W", "Diode_SMD:D_SOD-123", diode
    if ref.startswith("R"):
        return "Device:R", f"Resistor_SMD:R_{'1206_3216' if fp == '1206' else '0603_1608'}Metric", two
    if ref.startswith("C"):
        if "+" in pins:
            fpn = "Capacitor_SMD:CP_Elec_8x10" if ref == "C1" else "Capacitor_Tantalum_SMD:CP_EIA-3528-21_Kemet-B"
            return "Device:C_Polarized", fpn, {"+": "1", "-": "2"}
        size = {"0603": "0603_1608", "0805": "0805_2012", "1206": "1206_3216", "1210": "1210_3225"}[fp]
        return "Device:C", f"Capacitor_SMD:C_{size}Metric", two
    if ref.startswith("L"):
        return "Device:L", "Inductor_SMD:L_Bourns-SRN6028", two
    if ref.startswith("F"):
        return "Device:Polyfuse", "Fuse:Fuse_1812_4532Metric", two
    if ref.startswith("SW"):
        return "Switch:SW_Push", "Button_Switch_THT:SW_PUSH_6mm", two
    if ref == "JP3":
        return "Jumper:Jumper_3_Open", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical", None
    if ref.startswith("JP"):
        return "Jumper:Jumper_2_Open", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical", two
    if ref.startswith("H"):
        return "Mechanical:MountingHole", "MountingHole:MountingHole_3.2mm_M3", {}
    if ref.startswith("U1") and len(ref) == 4:
        return "Isolator:PC817", "Package_DIP:SMDIP-4_W9.53mm", None
    ics = {
        "U5": ("Regulator_Switching:LMR16006YQ", "Package_TO_SOT_SMD:SOT-23-6"),
        "U6": ("Regulator_Linear:AMS1117-3.3", "Package_TO_SOT_SMD:SOT-223-3_TabPin2"),
        "U9": ("Power_Supervisor:TPS3823-xxDBV", "Package_TO_SOT_SMD:SOT-23-5"),
        "U3": ("Memory_Flash:W25Q32JVSS", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm"),
        "U4": ("Memory_EEPROM:24AA02E-OT", "Package_TO_SOT_SMD:SOT-23-5"),
        "J1": ("Connector:Screw_Terminal_01x02",
               "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal"),
        "J5": ("Connector:Screw_Terminal_01x02",
               "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal"),
        "J3": ("Connector:Screw_Terminal_01x08",
               "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-8-5.08_1x08_P5.08mm_Horizontal"),
        "J4": ("Connector:Screw_Terminal_01x08",
               "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-8-5.08_1x08_P5.08mm_Horizontal"),
        "J7": ("Connector_Generic:Conn_01x04", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical"),
        "J9": ("Connector_Generic:Conn_01x08", "Connector_PinSocket_2.54mm:PinSocket_1x08_P2.54mm_Vertical"),
        "J10": ("Connector_Generic:Conn_02x16_Odd_Even", "Connector_PinHeader_2.54mm:PinHeader_2x16_P2.54mm_Vertical"),
    }
    lid, fpn = ics[ref]
    return lid, fpn, None          # pin numbers are the same as ours


# ----------------------------------------------------------- geometry
def xform(px, py, rot):
    """Library point (y up) rotated by rot (CCW) -> schematic offset (y down)."""
    r = math.radians(rot)
    rx = px * math.cos(r) - py * math.sin(r)
    ry = px * math.sin(r) + py * math.cos(r)
    return rx, -ry


def snap(v):
    return round(v / 1.27) * 1.27


class Sheet:
    def __init__(self, name, file, title, page):
        self.name, self.file, self.title, self.page = name, file, title, page
        self.uuid = U("sheet", name)
        self.items, self.libs, self.pwr = [], {}, 0

    def path(self):
        return f"/{ROOT_UUID}/{self.uuid}"

    # --- primitives
    def wire(self, a, b):
        self.items.append(f'(wire (pts (xy {f(a[0])} {f(a[1])}) (xy {f(b[0])} {f(b[1])})) '
                          f'(stroke (width 0) (type default)) (uuid {q(U(self.name, "w", a, b))}))')

    def text(self, s, x, y, size=1.5, bold=False):
        b = " (bold yes)" if bold else ""
        self.items.append(f'(text {q(s)} (exclude_from_sim no) (at {f(x)} {f(y)} 0) '
                          f'(effects (font (size {size} {size}){b}) (justify left)) (uuid {q(U(self.name, "t", s, x, y))}))')

    def glabel(self, net, x, y, ang):
        just = "left" if ang in (0, 90) else "right"
        self.items.append(
            f'(global_label {q(net)} (shape bidirectional) (at {f(x)} {f(y)} {ang}) (fields_autoplaced yes) '
            f'(effects (font (size 1.27 1.27)) (justify {just})) (uuid {q(U(self.name, "gl", net, x, y))}) '
            f'(property "Intersheetrefs" "${{INTERSHEET_REFS}}" (at {f(x)} {f(y)} 0) '
            f'(effects (font (size 1.27 1.27)) (hide yes))))')

    def noconnect(self, x, y):
        self.items.append(f'(no_connect (at {f(x)} {f(y)}) (uuid {q(U(self.name, "nc", x, y))}))')

    def place(self, lib_id, ref, value, fp, x, y, rot=0, pin_numbers=(), power=False, side_text=False):
        sym = kl.symbol(lib_id)
        self.libs[lib_id] = sym
        props = {kl.unq(p[1]): p for p in sym if isinstance(p, list) and p[0] == "property"}
        lines = [f'(symbol (lib_id {q(lib_id)}) (at {f(x)} {f(y)} {rot}) (unit 1) (exclude_from_sim no) '
                 f'(in_bom {"no" if power or ref.startswith("H") else "yes"}) (on_board {"no" if power else "yes"}) (dnp no) '
                 f'(uuid {q(U(self.name, "sym", ref))})']
        for key, val in (("Reference", ref), ("Value", value), ("Footprint", fp), ("Datasheet", "~"),
                         ("Description", "")):
            p = props.get(key)
            if p is not None:
                at = next(z for z in p if isinstance(z, list) and z[0] == "at")
                ox, oy = xform(float(at[1]), float(at[2]), rot)
                hide = key in ("Footprint", "Datasheet", "Description") or (power and key == "Reference")
                eff = "(effects (font (size 1.27 1.27))" + (" (hide yes)" if hide else "") + ")"
            else:
                ox, oy, eff = 0, 0, "(effects (font (size 1.27 1.27)) (hide yes))"
            if lib_id == "Isolator:PC817" and key in ("Reference", "Value"):
                ox, oy = (-7.62, -6.35) if key == "Reference" else (0.0, -6.35)
                eff = "(effects (font (size 1.27 1.27)) (justify left))"
            if side_text and key in ("Reference", "Value"):
                # two-terminal parts: name above value, right of the body
                ox, oy = 3.81, (-1.27 if key == "Reference" else 1.27)
                # KiCad mirrors the justification of fields on 90/270 rotated symbols
                eff = "(effects (font (size 1.27 1.27)) (justify %s))" % ("right" if rot in (90, 270) else "left")
            fang = rot if (side_text and key in ("Reference", "Value")) else 0
            lines.append(f'(property {q(key)} {q(val)} (at {f(x + ox)} {f(y + oy)} {fang}) {eff})')
        for pn in pin_numbers:
            lines.append(f'(pin {q(pn)} (uuid {q(U(self.name, "pin", ref, pn))}))')
        lines.append(f'(instances (project {q(PROJECT)} (path {q(self.path())} (reference {q(ref)}) (unit 1))))')
        lines.append(")")
        self.items.append("\n\t".join(lines))
        return sym

    def power(self, net, x, y):
        self.pwr += 1
        ref = f"#PWR{self.page}{self.pwr:02d}"
        self.place(POWER_SYMS[net], ref, net, "", x, y, 0, ("1",), power=True)

    def pwr_flag(self, x, y):
        self.pwr += 1
        self.place("power:PWR_FLAG", f"#FLG{self.page}{self.pwr:02d}", "PWR_FLAG", "", x, y, 0, ("1",), power=True)

    # --- a component with net labels on every pin
    def part(self, ref, x, y, rot=None):
        value, pn, fp, block, pins, notes = P[ref]
        lib_id, fpn, pinmap = kicad_part(ref)
        if rot is None:
            rot = 0
            if pinmap and set(pinmap) == {"K", "A"}:
                rot = 270 if pins["A"][1] == "GND" else 90       # keep GND at the bottom
            elif ref.startswith(("SW", "JP")):
                rot = 90
        sym = kl.symbol(lib_id)
        libpins = {p[0]: p for p in kl.pins(sym)}
        mapping = pinmap if pinmap is not None else {p: p for p in pins}
        self.place(lib_id, ref, value, fpn, x, y, rot, tuple(libpins),
                   side_text=pinmap is not None and not ref.startswith("H"))
        for our, (pname, net) in pins.items():
            num = mapping[our]
            _, _, px, py, ang, ln = libpins[num]
            ox, oy = xform(px, py, rot)
            cx, cy = snap(x + ox), snap(y + oy)
            a = math.radians(ang + rot)                       # pin direction (towards body)
            dx, dy = -math.cos(a), math.sin(a)                # outward, schematic coords
            dx, dy = round(dx), round(dy)
            if not net:
                if pname != "NC":          # library NC pins need no flag
                    self.noconnect(cx, cy)
                continue
            ex, ey = cx + dx * STUB, cy + dy * STUB
            self.wire((cx, cy), (ex, ey))
            if net in POWER_SYMS and not (net != "GND" and dy > 0):
                if net == "GND":
                    if dy < 0:                                 # pin points up: label instead
                        self.glabel(net, ex, ey, 90)
                        continue
                self.power(net, ex, ey)
            else:
                ang_l = {(1, 0): 0, (-1, 0): 180, (0, -1): 90, (0, 1): 270}[(dx, dy)]
                self.glabel(net, ex, ey, ang_l)

    def write(self, folder, paper="A3"):
        libs = "\n\t\t".join(kl.dump(v, 2) for v in self.libs.values())
        body = "\n\t".join(self.items)
        txt = (f'(kicad_sch (version 20231120) (generator "fam_gen_kicad") (generator_version "1.0")\n'
               f'\t(uuid {q(self.uuid)})\n\t(paper {q(paper)})\n'
               f'\t(title_block (title {q("FAM-PROTO v0.1 - " + self.title)}) (date {q(DATE)}) (rev "0.1") '
               f'(company "FireAlarm-Monitor") (comment 1 "Generated by hardware/proto/gen_kicad.py from gen_proto.py"))\n'
               f'\t(lib_symbols\n\t\t{libs})\n\t{body}\n)\n')
        with open(os.path.join(folder, self.file), "w", encoding="utf-8", newline="\n") as fh:
            fh.write(txt)


# --------------------------------------------------------------- sheets
def notes(s, lines):
    s.text(s.title, 15, 15, 3, True)
    s.text("Global labels with the same name are connected (all sheets).", 15, 21, 1.5)
    for i, n in enumerate(lines):
        s.text("- " + n, 15, 26 + 4 * i, 1.5)


def row(s, refs, x0, y, dx=22.86):
    for i, r in enumerate(refs):
        s.part(r, x0 + i * dx, y)


def build():
    sheets = []

    s = Sheet("Power", "1_Power.kicad_sch", "Power: 24V protection, buck 24V->5V, LDO 3.3V, 24V sense", 2)
    notes(s, ["U5 pinout verified against the KiCad library (LMR16006). D3 is required (non-synchronous buck).",
              "Keep the VIN-C2-U5-D3-L1-C5 loop small. C8 must be tantalum. JP2 OPEN by default."])
    s.part("J1", 30.48, 71.12)
    row(s, ["F1", "D1", "D2", "C1", "C2", "C3", "R30", "R31", "C30"], 76.2, 71.12)
    s.part("U5", 45.72, 132.08)
    row(s, ["R3", "C4", "D3", "L1", "R1", "R2", "C5", "C6"], 101.6, 132.08)
    s.part("U6", 45.72, 200.66)
    row(s, ["C7", "C8", "C9", "R4", "LED1", "JP2"], 101.6, 200.66)
    for i, net in enumerate(["GND", "+24V_P", "+5V"]):          # ERC: nets driven by passives
        x, y = 279.4 + i * 25.4, 132.08
        s.pwr_flag(x, y)
        s.wire((x, y), (x, y + 5.08))
        if net == "GND":
            s.power("GND", x, y + 5.08)
        elif net == "+5V":
            s.power("+5V", x, y + 5.08)
        else:
            s.glabel(net, x, y + 5.08, 270)
    sheets.append(s)

    s = Sheet("Inputs", "2_Inputs.kicad_sch", "8 isolated inputs (PC817)", 3)
    notes(s, ["Field side (terminals, R101-108, LED101-108, D101-108, opto pins 1-2) >= 3 mm from logic side.",
              "IN1- ... IN8- are NOT connected to GND. Active input -> MCU pin LOW."])
    s.part("J3", 38.1, 81.28)
    s.part("J4", 38.1, 170.18)
    for n in range(1, 9):
        col, k = (0, n - 1) if n <= 4 else (1, n - 5)
        x0, y = 63.5 + col * 172.72, 63.5 + k * 55.88
        s.part(f"R{100 + n}", x0, y)
        s.part(f"D{100 + n}", x0 + 17.78, y)
        s.part(f"LED{100 + n}", x0 + 35.56, y)
        s.part(f"U{100 + n}", x0 + 76.2, y)
        s.part(f"R{110 + n}", x0 + 116.84, y)
        s.part(f"C{110 + n}", x0 + 134.62, y)
    sheets.append(s)

    s = Sheet("Watchdog_UI", "3_Watchdog_UI.kicad_sch", "External watchdog, reset, buttons, tamper, debug UART", 4)
    notes(s, ["U9 pinout verified against the KiCad library (TPS3823). D10: U9 may only pull NRST low.",
              "JP1 OPEN while debugging. J7: USB-serial RX -> pin 2 (DBG_TX), TX -> pin 3 (DBG_RX)."])
    s.part("U9", 45.72, 76.2)
    row(s, ["D10", "SW2", "JP1", "C33"], 101.6, 76.2)
    s.part("J5", 38.1, 152.4)
    s.part("J7", 38.1, 203.2)
    row(s, ["SW1", "RB1", "CB1", "RT1", "CT1"], 101.6, 165.1)
    sheets.append(s)

    s = Sheet("Memory_MAC", "4_Memory_MAC.kicad_sch", "Serial flash W25Q64 and MAC EEPROM 24AA02E48", 5)
    notes(s, ["U3 and U4 pinouts verified against the KiCad library. EEPROM I2C 0x50, MAC at 0xFA-0xFF.",
              "U3 symbol is W25Q32JVSS (same SOIC-8 pinout); fit W25Q64JVSSIQ.",
              "RS1-RS3 (SCK, MOSI, CS) near J10, RS4 (MISO) near U3: 33R damping for the jumper wires."])
    s.part("U3", 50.8, 86.36)
    row(s, ["RF1", "RF2", "RF3", "CF1"], 109.22, 76.2)
    row(s, ["RS1", "RS2", "RS3", "RS4"], 109.22, 121.92)
    s.part("U4", 50.8, 177.8)
    row(s, ["R7", "R8", "C12"], 109.22, 170.18)
    sheets.append(s)

    s = Sheet("Ethernet", "5_Ethernet.kicad_sch", "Socket for a W5500 module (WIZ850io or equivalent)", 6)
    notes(s, ["J9 pin ORDER = YOUR MODULE: buy the module first, then edit J9 pins and its footprint.",
              "CW1/CW2/CW3 close to the socket. Short SPI traces, away from L1.",
              "JP3: 1-2 = 3.3 V (default, WIZ850io). 2-3 = 5 V ONLY for modules with their own regulator.",
              "RS5-RS7 (SCK, MOSI, CS) near J10, RS8 (MISO) near J9: 33R damping for the jumper wires."])
    s.part("J9", 45.72, 101.6)
    row(s, ["RW1", "RW2", "RW3", "CW3", "CW1", "CW2"], 101.6, 86.36)
    row(s, ["RS5", "RS6", "RS7", "RS8"], 101.6, 132.08)
    s.part("JP3", 101.6, 175.26, rot=0)
    sheets.append(s)

    s = Sheet("Discovery", "6_Discovery.kicad_sch", "J10: jumper wires to the STM32F4DISCOVERY", 7)
    notes(s, ["Wire each J10 pin to the Discovery pin written next to it (printed on the Discovery board).",
              "Print the Discovery pin names on the silkscreen next to J10. Pin 1 (5V) only through JP2."])
    x, y = 152.4, 127.0
    s.part("J10", x, y)
    lib = kl.symbol("Connector_Generic:Conn_02x16_Odd_Even")
    lp = {p[0]: p for p in kl.pins(lib)}
    for pin, (pname, net) in P["J10"][4].items():
        _, _, px, py, ang, ln = lp[pin]
        yy = snap(y - py)
        if px < 0:
            s.text("Discovery " + pname, x - 66.04, yy + 0.5, 1.5)
        else:
            s.text("Discovery " + pname, x + 45.72, yy + 0.5, 1.5)
    for i, hole in enumerate(["H1", "H2", "H3", "H4"]):
        s.place("Mechanical:MountingHole", hole, "M3", kicad_part(hole)[1], 50.8 + i * 15.24, 228.6)
    sheets.append(s)
    return sheets


def write_root(sheets):
    items = []
    for i, s in enumerate(sheets):
        x, y = 30.48 + (i % 3) * 76.2, 50.8 + (i // 3) * 50.8
        items.append(
            f'(sheet (at {f(x)} {f(y)}) (size 60.96 30.48) (fields_autoplaced yes) '
            f'(stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0.0000)) (uuid {q(s.uuid)})\n'
            f'\t\t(property "Sheetname" {q(s.name)} (at {f(x)} {f(y - 0.7)} 0) '
            f'(effects (font (size 1.27 1.27)) (justify left bottom)))\n'
            f'\t\t(property "Sheetfile" {q(s.file)} (at {f(x)} {f(y + 31.1)} 0) '
            f'(effects (font (size 1.27 1.27)) (justify left top)))\n'
            f'\t\t(instances (project {q(PROJECT)} (path {q("/" + ROOT_UUID)} (page {q(s.page)})))))')
    txt = (f'(kicad_sch (version 20231120) (generator "fam_gen_kicad") (generator_version "1.0")\n'
           f'\t(uuid {q(ROOT_UUID)})\n\t(paper "A4")\n'
           f'\t(title_block (title "FAM-PROTO v0.1 - prototype carrier for STM32F4DISCOVERY") (date {q(DATE)}) '
           f'(rev "0.1") (company "FireAlarm-Monitor") '
           f'(comment 1 "Generated by hardware/proto/gen_kicad.py - do not edit by hand, regenerate"))\n'
           f'\t(lib_symbols)\n'
           f'\t(text "FAM-PROTO: open each sheet below. Nets connect through global labels." '
           f'(exclude_from_sim no) (at 30.48 30.48 0) (effects (font (size 2 2)) (justify left)) '
           f'(uuid {q(U("root", "text"))}))\n\t'
           + "\n\t".join(items) +
           '\n\t(sheet_instances (path "/" (page "1")))\n)\n')
    with open(os.path.join(OUT, PROJECT + ".kicad_sch"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(txt)
    pro_path = os.path.join(OUT, PROJECT + ".kicad_pro")
    pro = {}
    if os.path.exists(pro_path):          # keep the board settings written by gen_pcb.py
        with open(pro_path, encoding="utf-8") as fh:
            pro = json.load(fh)
    pro["meta"] = {"filename": PROJECT + ".kicad_pro", "version": 1}
    pro["sheets"] = [[ROOT_UUID, "Root"]] + [[s.uuid, s.name] for s in sheets]
    with open(os.path.join(OUT, PROJECT + ".kicad_pro"), "w", encoding="utf-8", newline="\n") as fh:
        json.dump(pro, fh, indent=2)


def main():
    os.makedirs(OUT, exist_ok=True)
    sheets = build()
    for s in sheets:
        s.write(OUT)
    write_root(sheets)
    print("wrote", PROJECT, "with", len(sheets), "sheets in", OUT)


if __name__ == "__main__":
    main()

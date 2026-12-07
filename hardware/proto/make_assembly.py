"""Build the package for a PCB maker that also buys the parts and solders them (PCBA).

Output: hardware/pcb/assembly/  and  hardware/pcb/FAM-PROTO_for_manufacturer.zip
  FAM-PROTO_gerbers.zip         bare board (from check_pcb.py; run that first)
  FAM-PROTO_BOM.csv             one line per part type: designators, qty, value, package, what to buy
  FAM-PROTO_CPL.csv             pick and place: designator, X, Y, rotation, side (mm, origin = board corner)
  FAM-PROTO_assembly_names.pdf  assembly drawing: every part name, pin 1 / polarity marks
  FAM-PROTO_assembly_values.pdf same drawing with the values
  FAM-PROTO_schematic.pdf       schematic, for questions about a part
  ASSEMBLY_NOTES.txt            what to fit, what not, how to check

Run:  python make_assembly.py      (any Python 3; it calls kicad-cli)
"""
import collections
import csv
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kicad_lib as kl  # noqa: E402
import gen_kicad  # noqa: E402
import gen_proto  # noqa: E402

CLI = os.path.join(kl.KICAD, "bin", "kicad-cli.exe")
KDIR = os.path.join(HERE, "kicad")
PCB = os.path.join(KDIR, "FAM-PROTO.kicad_pcb")
PCBDIR = os.path.join(HERE, "..", "pcb")
OUT = os.path.join(PCBDIR, "assembly")
BOARD = (50.0, 50.0, 100.0)        # gen_pcb.py: board corner OX, OY on the page and its size (square)

# What to buy, when the value alone is not enough. Keyed by designator prefix + value.
SPEC = {
    "Terminal 2p": "Screw terminal block 2 pins, pitch 5.08 mm, horizontal (Phoenix MKDS 1,5/2-5,08 or KF128/DG128-5.08 equivalent)",
    "Terminal 8p": "Screw terminal block 8 pins, pitch 5.08 mm, horizontal (Phoenix MKDS 1,5/8-5,08 or 4x KF128-2P side-by-side)",
    "PTC 0.5A": "Resettable fuse 1812, hold 0.5 A, >= 30 V (Littelfuse 1812L050/33MR or equivalent)",
    "SS34": "Schottky diode 3 A 40 V, SMA",
    "SS16": "Schottky diode 1 A 60 V, SMA",
    "SMBJ33A": "TVS diode 600 W 33 V unidirectional, SMB",
    "100uF 50V": "Aluminium electrolytic SMD 100 uF 50 V, 8x10 mm",
    "2.2uF 100V X7R": "MLCC 2.2 uF 100 V X7R 1210",
    "100nF 100V": "MLCC 100 nF 100 V X7R 0805",
    "LMR16006XDDCR": "TI LMR16006XDDCR buck regulator, SOT-23-6 (DDC)",
    "33uH >=1A": "Power inductor 33 uH, Isat >= 1 A, 6x6 mm (Bourns SRN6028-330M)",
    "22uF 10V X7R": "MLCC 22 uF 10 V X7R (or X5R) 1206",
    "AMS1117-3.3": "LDO 3.3 V 1 A, SOT-223 (AMS1117-3.3)",
    "10uF 10V": "MLCC 10 uF 16 V X5R or X7R 0805",
    "10uF": "MLCC 10 uF 16 V X5R or X7R 0805",
    "22uF 10V Tantalum": "Tantalum 22 uF 10 V, case B (3528), e.g. Kemet T491B226K010AT",
    "100uF 6.3V Tantalum": "Tantalum 100 uF 6.3 V, case B (3528), e.g. Kemet T491B107M006AT",
    "Green": "LED green 0805",
    "Red": "LED red 0805",
    "PC817C": "Optocoupler PC817C (CTR 200-400%), SMD gull-wing 4 pin (PC817C-S / Sharp PC817X3NIP1B)",
    "1N4148W": "Diode 1N4148W, SOD-123",
    "TPS3823-33DBVR": "TI TPS3823-33DBVR supervisor with watchdog, SOT-23-5",
    "BAT54": "Schottky diode BAT54WS (single), SOD-323",
    "Reset": "Tactile switch 6x6 mm THT, 4 pins",
    "Factory": "Tactile switch 6x6 mm THT, 4 pins",
    "Jumper 2p": "Pin header 1x2 male 2.54 mm + 1 jumper cap (shunt)",
    "UART header": "Pin header 1x4 male 2.54 mm",
    "W25Q64JVSSIQ": "Winbond W25Q64JVSSIQ 64 Mbit SPI flash, SOIC-8 208 mil (5.3 mm)",
    "24AA02E48T-I/OT": "Microchip 24AA02E48T-I/OT EEPROM with MAC address, SOT-23-5",
    "W5500 module header": "Pin header 2x5 male 2.54 mm, vertical",
    "To STM32F4DISCOVERY": "Pin header 2x16 male 2.54 mm, vertical",
}


# Resistors that must be 1 %: buck output divider (5 V) and the 24 V measuring divider.
# All others are fine with 5 %.
PRECISE = {"R1", "R2", "R30", "R31"}


def spec(value, fp, ref=""):
    if value in SPEC:
        return SPEC[value]
    size = fp.split("_")[1] if fp.startswith(("R_", "C_")) else ""
    if fp.startswith("R_"):
        watt = "0.25 W" if size == "1206" else "0.1 W"
        tol = "1%" if ref in PRECISE else "5% (1% also fine)"
        return f"Resistor {value.replace(' 1%', '')} {tol} {watt} {size}"
    if fp.startswith("C_"):
        volt = "16 V X5R" if "uF" in value else "50 V X7R"
        return f"MLCC {value} {volt} {size}"
    raise SystemExit(f"no purchase description for {value} ({fp})")


def run(args):
    r = subprocess.run([CLI] + args, capture_output=True, text=True)
    if r.returncode != 0:
        print((r.stdout + r.stderr).strip())
        raise SystemExit(f"kicad-cli {args[:3]} failed")


def bom():
    groups = collections.OrderedDict()
    for ref, (value, pn, fp, block, pins, notes) in gen_proto.P.items():
        if ref.startswith("H"):
            continue                                  # mounting holes: nothing to fit
        fpn = gen_kicad.kicad_part(ref)[1].split(":")[1]
        groups.setdefault((spec(value, fpn, ref), fpn), []).append((ref, value))
    rows = []
    for (what, fpn), items in groups.items():          # same part to buy -> one line
        kind = "THT" if any(k in fpn for k in ("PinHeader", "TerminalBlock", "SW_PUSH")) else "SMD"
        values = list(dict.fromkeys(v for _, v in items))
        heads = list(dict.fromkeys(v.split()[0] for v in values))
        value = values[0] if len(values) == 1 else heads[0] if len(heads) == 1 else " / ".join(values)
        rows.append([" ".join(r for r, _ in items), len(items), value, fpn, kind, what])
    rows.sort(key=lambda r: (r[4], r[3], r[2]))
    path = os.path.join(OUT, "FAM-PROTO_BOM.csv")
    with open(path, "w", newline="", encoding="utf-8-sig") as fh:          # BOM mark: Excel opens it right
        w = csv.writer(fh)
        w.writerow(["Designator", "Qty", "Value", "Footprint", "Mount", "What to buy"])
        w.writerows(rows)
    n = sum(r[1] for r in rows)
    print(f"  BOM: {len(rows)} lines, {n} parts")
    return n


def cpl():
    tmp = os.path.join(OUT, "_pos.csv")
    run(["pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "both", "-o", tmp, PCB])
    rows = list(csv.DictReader(open(tmp, encoding="utf-8")))
    os.remove(tmp)
    path = os.path.join(OUT, "FAM-PROTO_CPL.csv")
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in rows:
            if r["Ref"].startswith("H"):
                continue
            x = float(r["PosX"]) - BOARD[0]                 # KiCad: Y up, page origin
            y = float(r["PosY"]) + BOARD[1] + BOARD[2]      # -> bottom-left board corner
            assert 0 < x < BOARD[2] and 0 < y < BOARD[2], r["Ref"]
            w.writerow([r["Ref"], f'{x:.3f}mm', f'{y:.3f}mm',
                        "Top" if r["Side"] == "top" else "Bottom", f'{float(r["Rot"]):.0f}'])
    refs = {r["Ref"] for r in rows if not r["Ref"].startswith("H")}
    print(f"  CPL: {len(refs)} parts")
    return len(refs)


def drawings():
    # page 1: part names only (F.Fab has every name, also those left off the silkscreen),
    # page 2: values, so the drawing stays readable
    for extra, name in (("--exclude-value", "names"), ("--exclude-refdes", "values")):
        run(["pcb", "export", "pdf", "--layers", "F.Fab,Edge.Cuts", "--mode-single", extra,
             "--sketch-pads-on-fab-layers", "--black-and-white", "--scale", "0",
             "-o", os.path.join(OUT, f"FAM-PROTO_assembly_{name}.pdf"), PCB])
    shutil.copy(os.path.join(KDIR, "FAM-PROTO_kicad.pdf"), os.path.join(OUT, "FAM-PROTO_schematic.pdf"))


NOTES = """FAM-PROTO v0.1 - PCB + parts + assembly (PCBA)
===============================================

Board:  2 layers, 100 x 100 mm, FR4 1.6 mm, 1 oz copper, HASL lead-free, green mask, white silk.
        Min. hole 0.3 mm, min. track/space 0.2 mm.  Gerbers: FAM-PROTO_gerbers.zip
Parts:  all on the TOP side.  {n} parts, see FAM-PROTO_BOM.csv ("What to buy" column).
        Equivalent parts are fine where the description says "or equivalent".
        Capacitors: a HIGHER voltage rating is always fine (same capacitance, same size);
        never a lower one.  Ceramic: X5R or X7R, not Y5V.
Place:  FAM-PROTO_CPL.csv, mm, origin = bottom-left corner of the board, rotation in degrees.
        Please check rotation and polarity against FAM-PROTO_assembly_names.pdf before soldering
        (diodes, LEDs, tantalum and electrolytic capacitors, U1xx optocouplers, ICs: pin 1 dot).

Fit everything in the BOM, including the through-hole parts (terminal blocks, pin headers,
6x6 switches).  Put the 2 jumper caps on JP1 and JP2 loosely in the bag, NOT on the pins.
Mounting holes H1-H4: nothing to fit.
NOT on this board: the STM32F4DISCOVERY and the W5500 Ethernet module (the customer has them).

Checks after assembly (if you can):
  - no short between +24V (J1 pin 1) and 0V, between +5V and GND, between +3V3 and GND;
  - 24 V on J1 with current limit 100 mA: LED1 on, about 5 V on J9 pin 10, 3.3 V on J7 pin 1.
"""


def main():
    gz = os.path.join(PCBDIR, "FAM-PROTO_gerbers.zip")
    if not os.path.exists(gz):
        raise SystemExit("run check_pcb.py first (it makes the Gerbers)")
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    n = bom()
    if cpl() != n:
        raise SystemExit("BOM and placement file do not list the same parts")
    drawings()
    with open(os.path.join(OUT, "ASSEMBLY_NOTES.txt"), "w", encoding="utf-8") as fh:
        fh.write(NOTES.format(n=n))
    shutil.copy(gz, OUT)
    zpath = os.path.join(PCBDIR, "FAM-PROTO_for_manufacturer.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(os.listdir(OUT)):
            z.write(os.path.join(OUT, f), f)
    print("  package:", os.path.relpath(zpath, HERE))


if __name__ == "__main__":
    main()

"""FAM-PROTO carrier board: single source of truth for parts, pins and nets.

Generates (next to this script):
  FAM-PROTO_netlist.csv   one row per component pin: Designator, Pin, Pin name, Net
  FAM-PROTO_nets.csv      one row per net: Net, connected pins
  FAM-PROTO_BOM.csv       parts for the carrier PCB + modules to buy
and checks that every net has at least two connections.

Run:  python gen_proto.py
"""
import csv
import os
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))

# ref: (value, part number, footprint, block, {pin: (pin name, net)}, notes)
P = {}


def part(ref, value, pn, fp, block, pins, notes=""):
    assert ref not in P, ref
    P[ref] = (value, pn, fp, block, pins, notes)


def two(ref, value, pn, fp, block, n1, n2, notes=""):
    part(ref, value, pn, fp, block, {"1": ("1", n1), "2": ("2", n2)}, notes)


# ------------------------------------------------------------------ power
B = "1 Power"
part("J1", "Terminal 2p", "Pluggable 5.08mm 2p", "TB_5.08_2P", B,
     {"1": ("+24V", "+24V_IN"), "2": ("0V", "GND")}, "24V from lab supply or panel AUX")
two("F1", "PTC 0.5A", "1812L050", "1812", B, "+24V_IN", "N_F1")
part("D1", "SS34", "SS34", "SMA", B, {"A": ("A", "N_F1"), "K": ("K", "+24V_P")}, "reverse polarity")
part("D2", "SMBJ33A", "SMBJ33A", "SMB", B, {"A": ("A", "GND"), "K": ("K", "+24V_P")}, "TVS, cathode to +24V")
part("C1", "100uF 50V", "Electrolytic", "CP_8x10", B, {"+": ("+", "+24V_P"), "-": ("-", "GND")})
two("C2", "2.2uF 100V X7R", "", "1210", B, "+24V_P", "GND")
two("C3", "100nF 100V", "", "0805", B, "+24V_P", "GND")
part("U5", "LMR16006XDDCR", "LMR16006XDDCR", "SOT-23-6", B,
     {"1": ("CB", "N_CB"), "2": ("GND", "GND"), "3": ("FB", "N_FB"),
      "4": ("EN", "N_EN"), "5": ("VIN", "+24V_P"), "6": ("SW", "N_SW")}, "CHECK pinout in TI datasheet")
two("R3", "100k", "", "0603", B, "+24V_P", "N_EN")
two("C4", "100nF", "", "0603", B, "N_CB", "N_SW", "bootstrap")
part("D3", "SS16", "SS16", "SMA", B, {"A": ("A", "GND"), "K": ("K", "N_SW")}, "catch diode, required")
two("L1", "33uH >=1A", "", "IND_5x5", B, "N_SW", "+5V")
two("R1", "56.2k 1%", "", "0603", B, "+5V", "N_FB")
two("R2", "10k 1%", "", "0603", B, "N_FB", "GND")
two("C5", "22uF 10V X7R", "", "1206", B, "+5V", "GND")
two("C6", "22uF 10V X7R", "", "1206", B, "+5V", "GND")
part("U6", "AMS1117-3.3", "AMS1117-3.3", "SOT-223", B,
     {"1": ("GND", "GND"), "2": ("VOUT", "+3V3"), "3": ("VIN", "+5V")}, "tab = pin 2 (footprint SOT-223-3_TabPin2)")
two("C7", "10uF 10V", "", "0805", B, "+5V", "GND")
part("C8", "22uF 10V Tantalum", "", "3528", B, {"+": ("+", "+3V3"), "-": ("-", "GND")}, "tantalum: LDO stability")
two("C9", "100nF", "", "0603", B, "+3V3", "GND")
two("R4", "330R", "", "0603", B, "+3V3", "N_LEDPWR", "green LED Vf 2.8V: ~1.5 mA")
part("LED1", "Green", "", "LED_0805", B, {"A": ("A", "N_LEDPWR"), "K": ("K", "GND")}, "PWR")
two("R30", "100k", "", "0603", B, "+24V_P", "V24_SENSE")
two("R31", "10k", "", "0603", B, "V24_SENSE", "GND")
two("C30", "100nF", "", "0603", B, "V24_SENSE", "GND")
part("JP2", "Jumper 2p", "", "PinHeader_1x2", B, {"1": ("1", "+5V"), "2": ("2", "DISCO_5V")},
     "OPEN by default: Discovery powered from its USB")

# ----------------------------------------------------------------- inputs
B = "2 Inputs"
for n in range(1, 9):
    term = "J3" if n <= 4 else "J4"
    # channel n uses designators 100+n (input side) and 110+n (MCU side)
    part(f"R{100 + n}", "4.7k", "", "1206", B, {"1": ("1", f"IN{n}+"), "2": ("2", f"N_A{n}")}, "0.25W")
    part(f"U{100 + n}", "PC817C", "PC817C", "SMD-4 / DIP-4", B,
         {"1": ("A", f"N_A{n}"), "2": ("K", f"N_K{n}"), "3": ("E", "GND"), "4": ("C", f"IN{n}")})
    part(f"LED{100 + n}", "Red", "", "LED_0805", B, {"A": ("A", f"N_K{n}"), "K": ("K", f"IN{n}-")}, "input indicator")
    part(f"D{100 + n}", "1N4148W", "1N4148W", "SOD-123", B, {"A": ("A", f"IN{n}-"), "K": ("K", f"N_A{n}")})
    two(f"R{110 + n}", "10k", "", "0603", B, "+3V3", f"IN{n}")
    two(f"C{110 + n}", "100nF", "", "0603", B, f"IN{n}", "GND")
part("J3", "Terminal 8p", "Pluggable 5.08mm 8p", "TB_5.08_8P", "2 Inputs",
     {str(2 * i - 1): (f"IN{i}+", f"IN{i}+") for i in range(1, 5)} |
     {str(2 * i): (f"IN{i}-", f"IN{i}-") for i in range(1, 5)})
part("J4", "Terminal 8p", "Pluggable 5.08mm 8p", "TB_5.08_8P", "2 Inputs",
     {str(2 * i - 1): (f"IN{i + 4}+", f"IN{i + 4}+") for i in range(1, 5)} |
     {str(2 * i): (f"IN{i + 4}-", f"IN{i + 4}-") for i in range(1, 5)})

# --------------------------------------------------- watchdog, buttons, ui
B = "3 Watchdog and UI"
part("U9", "TPS3823-33DBVR", "TPS3823-33DBVR", "SOT-23-5", B,
     {"1": ("RESET", "N_RSTOUT"), "2": ("GND", "GND"), "3": ("MR", "N_MR"),
      "4": ("WDI", "N_WDI"), "5": ("VDD", "+3V3")}, "CHECK pinout in TI datasheet")
part("D10", "BAT54", "BAT54", "SOD-323", B, {"A": ("A", "NRST"), "K": ("K", "N_RSTOUT")},
     "U9 may only pull NRST low")
part("SW2", "Reset", "Tactile 6x6", "SW_6x6", B, {"1": ("1", "N_MR"), "2": ("2", "GND")})
part("JP1", "Jumper 2p", "", "PinHeader_1x2", B, {"1": ("1", "N_WDI"), "2": ("2", "WDI")},
     "OPEN while debugging")
two("C33", "100nF", "", "0603", B, "+3V3", "GND", "U9 decoupling")
part("SW1", "Factory", "Tactile 6x6", "SW_6x6", B, {"1": ("1", "BTN_FACTORY"), "2": ("2", "GND")})
two("RB1", "10k", "", "0603", B, "+3V3", "BTN_FACTORY")
two("CB1", "100nF", "", "0603", B, "BTN_FACTORY", "GND")
part("J5", "Terminal 2p", "Pluggable 5.08mm 2p", "TB_5.08_2P", B,
     {"1": ("TAMPER", "TAMPER"), "2": ("GND", "GND")}, "NC door switch")
two("RT1", "10k", "", "0603", B, "+3V3", "TAMPER")
two("CT1", "100nF", "", "0603", B, "TAMPER", "GND")
part("J7", "UART header", "", "PinHeader_1x4", B,
     {"1": ("3V3", "+3V3"), "2": ("TX", "DBG_TX"), "3": ("RX", "DBG_RX"), "4": ("GND", "GND")},
     "USB-serial 3.3V: its RX to pin 2, TX to pin 3")

# ------------------------------------------------------- memory and MAC
B = "4 Memory and MAC"
part("U3", "W25Q64JVSSIQ", "W25Q64JVSSIQ", "SOIC-8_5.3mm", B,
     {"1": ("/CS", "FLASH_CS_D"), "2": ("DO", "FLASH_MISO_D"), "3": ("/WP", "N_WP"), "4": ("GND", "GND"),
      "5": ("DI", "FLASH_MOSI_D"), "6": ("CLK", "FLASH_SCK_D"), "7": ("/HOLD", "N_HOLD"), "8": ("VCC", "+3V3")})
# 33R series resistors damp ringing on the long jumper wires (bench lesson).
# SCK/MOSI/CS: place at the J10 end; MISO: place at the chip end.
for i, sig in enumerate(["SCK", "MOSI", "CS", "MISO"], 1):
    two(f"RS{i}", "33R", "", "0603", B, f"FLASH_{sig}", f"FLASH_{sig}_D",
        "near U3" if sig == "MISO" else "near J10")
two("RF1", "10k", "", "0603", B, "+3V3", "FLASH_CS_D")
two("RF2", "10k", "", "0603", B, "+3V3", "N_WP")
two("RF3", "10k", "", "0603", B, "+3V3", "N_HOLD")
two("CF1", "100nF", "", "0603", B, "+3V3", "GND")
part("U4", "24AA02E48T-I/OT", "24AA02E48T-I/OT", "SOT-23-5", B,
     {"1": ("SCL", "I2C_SCL"), "2": ("VSS", "GND"), "3": ("SDA", "I2C_SDA"), "4": ("VCC", "+3V3"),
      "5": ("NC", "")}, "CHECK pinout in Microchip datasheet")
two("R7", "4.7k", "", "0603", B, "+3V3", "I2C_SCL")
two("R8", "4.7k", "", "0603", B, "+3V3", "I2C_SDA")
two("C12", "100nF", "", "0603", B, "+3V3", "GND")

# ------------------------------------------------------------------ W5500
B = "5 Ethernet module"
# Pin order read from the user's module (blue "W5500 module", 2x5 header P1,
# AMS1117 on board, back silkscreen; pin 1 = square pad):
#   1 SCLK  2 GND   3 SCS  4 INT   5 MOSI  6 RST   7 MISO  8 GND   9 3.3V  10 5V
# J9 is a 2x5 male header with every pin name printed next to it, so the module
# can be wired by name (dupont wires) or with a straight 10-way IDC cable.
# Module supply: 5 V from the carrier's own 5 V rail (its own regulator makes
# 3.3 V; on the bench it was only stable on 5 V).  Its 3.3V pin is left open so
# two regulators never fight.
part("J9", "W5500 module header", "Pin header 2x5 2.54mm", "PinHeader_2x05", B,
     {"1": ("SCLK", "W5500_SCK_D"), "2": ("GND", "GND"), "3": ("SCS", "W5500_CS_D"), "4": ("INT", "W5500_INT"),
      "5": ("MOSI", "W5500_MOSI_D"), "6": ("RST", "W5500_RST"), "7": ("MISO", "W5500_MISO_D"), "8": ("GND", "GND"),
      "9": ("3.3V", ""), "10": ("5V", "+5V")},
     "order of the user's module; 3.3V pin open")
for i, sig in enumerate(["SCK", "MOSI", "CS", "MISO"], 1):
    two(f"RS{4 + i}", "33R", "", "0603", B, f"W5500_{sig}", f"W5500_{sig}_D",
        "near J9" if sig == "MISO" else "near J10")
two("RW1", "10k", "", "0603", B, "+3V3", "W5500_CS_D")
two("RW2", "10k", "", "0603", B, "+3V3", "W5500_INT")
two("RW3", "10k", "", "0603", B, "+3V3", "W5500_RST")
part("CW3", "100uF 6.3V Tantalum", "", "3528", B, {"+": ("+", "+5V"), "-": ("-", "GND")},
     "bulk at the socket: W5500 draws ~130 mA peaks")
two("CW1", "10uF", "", "0805", B, "+5V", "GND")
two("CW2", "100nF", "", "0603", B, "+5V", "GND")

# ------------------------------------------------- Discovery interface J10
# 2x16 header; wire each pin to the Discovery pin printed on its silkscreen.
DISCO = [
    ("DISCO_5V", "5V"), ("GND", "GND"),
    ("GND", "GND"), ("GND", "GND"),
    # inputs first: they come from the top of the board (shortest path, no crossing)
    ("IN1", "PE8"), ("IN2", "PE9"),
    ("IN3", "PE10"), ("IN4", "PE11"),
    ("IN5", "PE12"), ("IN6", "PE13"),
    ("IN7", "PE14"), ("IN8", "PE15"),
    ("W5500_CS", "PA4"), ("W5500_SCK", "PA5"),
    ("W5500_MISO", "PA6"), ("W5500_MOSI", "PA7"),
    ("W5500_INT", "PC4"), ("W5500_RST", "PC5"),
    ("FLASH_CS", "PB12"), ("FLASH_SCK", "PB13"),
    ("FLASH_MISO", "PB14"), ("FLASH_MOSI", "PB15"),
    ("I2C_SCL", "PB6"), ("I2C_SDA", "PB7"),
    ("DBG_TX", "PA9"), ("DBG_RX", "PA10"),
    ("TAMPER", "PC13"), ("BTN_FACTORY", "PD0"),
    ("WDI", "PD1"), ("V24_SENSE", "PA0"),
    ("NRST", "NRST"), ("GND", "GND"),
]
part("J10", "To STM32F4DISCOVERY", "Pin header 2x16 2.54mm", "PinHeader_2x16", "6 Discovery interface",
     {str(i + 1): (pin, net) for i, (net, pin) in enumerate(DISCO)}, "jumper wires to the Discovery pins")

# --------------------------------------------------------------- mounting
for i in range(1, 5):
    part(f"H{i}", "M3 hole", "", "MountingHole_3.2mm", "7 Mechanical", {})


# =============================================================== outputs
def build():
    nets = defaultdict(list)
    rows = []
    for ref in sorted(P, key=lambda r: (P[r][3], r)):
        value, pn, fp, block, pins, notes = P[ref]
        for pin, (pname, net) in pins.items():
            rows.append((ref, pin, pname, net or "(not connected)", block))
            if net:
                nets[net].append(f"{ref}.{pin}")
    return rows, nets


def check(nets):
    errors = [f"net {n} has only {c}" for n, c in nets.items() if len(c) < 2]
    return errors


def write(rows, nets):
    with open(os.path.join(HERE, "FAM-PROTO_netlist.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Pin", "Pin name", "Net", "Sheet"])
        w.writerows(rows)
    with open(os.path.join(HERE, "FAM-PROTO_nets.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Net", "Count", "Connections"])
        for n in sorted(nets):
            w.writerow([n, len(nets[n]), " ".join(nets[n])])

    groups = defaultdict(list)
    for ref, (value, pn, fp, block, pins, notes) in P.items():
        groups[(block, value, pn, fp, notes)].append(ref)
    with open(os.path.join(HERE, "FAM-PROTO_BOM.csv"), "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Sheet", "Qty", "Designators", "Value", "Part number", "Footprint", "Notes"])
        for (block, value, pn, fp, notes), refs in sorted(groups.items()):
            if block == "7 Mechanical":
                continue
            w.writerow([block, len(refs), " ".join(sorted(refs)), value, pn, fp, notes])
        w.writerow([])
        w.writerow(["Modules and tools to buy", "", "", "", "", "", ""])
        for item in [
            ("1", "STM32F4DISCOVERY", "STM32F407G-DISC1 (or MB997)", "same MCU as FAM-GW; on-board ST-Link"),
            ("1", "W5500 Ethernet module with RJ45", "WIZ850io or equivalent", "check its pin order before the footprint"),
            ("1", "USB to serial 3.3V", "CP2102 / CH340 module", "debug log 115200"),
            ("1", "32.768 kHz crystal + 2x 6.8pF", "CL 6-7 pF", "for the Discovery X3 position if empty"),
            ("1", "Bench power supply 0-30V with current limit", "", "first power-up"),
            ("40", "Female-female jumper wires 20cm", "", "J10 to Discovery"),
            ("1", "Micro switch (door)", "", "tamper test"),
            ("2", "Spare: PC817C, 1N4148W, SS34, SS16, SMBJ33A, LMR16006, AMS1117, TPS3823", "", "first assembly"),
        ]:
            w.writerow(["Buy", item[0], "", item[1], item[2], "", item[3]])


if __name__ == "__main__":
    rows, nets = build()
    errs = check(nets)
    write(rows, nets)
    print(f"{len(P)} parts, {len(rows)} pins, {len(nets)} nets")
    print("ERRORS:" if errs else "net check: OK", *errs, sep="\n  ")

"""Check the FAM-PROTO board and make the manufacturing files.

  1. DRC with KiCad's own checker (kicad-cli), zones refilled, including the
     schematic parity check (board == schematic) and the 3 mm input isolation
     rule of FAM-PROTO.kicad_dru;
  2. Gerbers + drill files -> hardware/pcb/FAM-PROTO_gerbers.zip
     (the zip is what you upload to the PCB maker);
  3. pictures for review: top/bottom renders and a PDF of the copper layers.

Run:  python check_pcb.py      (any Python 3; it calls kicad-cli)
"""
import collections
import glob
import json
import os
import shutil
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kicad_lib as kl  # noqa: E402

CLI = os.path.join(kl.KICAD, "bin", "kicad-cli.exe")
KDIR = os.path.join(HERE, "kicad")
PCB = os.path.join(KDIR, "FAM-PROTO.kicad_pcb")
OUT = os.path.join(HERE, "..", "pcb")
LAYERS = "F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts"


def run(args):
    r = subprocess.run([CLI] + args, capture_output=True, text=True)
    if r.returncode not in (0, 5):          # 5 = DRC found violations (we read the report)
        print((r.stdout + r.stderr).strip())
        raise SystemExit(f"kicad-cli {args[:3]} failed ({r.returncode})")
    return (r.stdout + r.stderr).strip()


def drc():
    rpt = os.path.join(KDIR, "drc.json")
    run(["pcb", "drc", "--schematic-parity", "--refill-zones", "--save-board", "--format", "json",
         "--severity-error", "--severity-warning", "-o", rpt, PCB])
    d = json.load(open(rpt, encoding="utf-8"))
    ok = True
    for key in ("violations", "unconnected_items", "schematic_parity"):
        items = d.get(key, [])
        kinds = collections.Counter(f'{x["type"]} ({x["severity"]})' for x in items)
        print(f"  {key:18} {len(items):3}  " + ", ".join(f"{k} x{n}" for k, n in kinds.items()))
        for x in items[:15]:
            print("      -", x["description"], "|", " / ".join(i["description"] for i in x["items"]))
        if any(x["severity"] == "error" for x in items) or (key != "violations" and items):
            ok = False
    return ok


def fabrication():
    os.makedirs(OUT, exist_ok=True)
    gdir = os.path.join(OUT, "gerbers")
    shutil.rmtree(gdir, ignore_errors=True)
    os.makedirs(gdir)
    run(["pcb", "export", "gerbers", "--layers", LAYERS, "--subtract-soldermask", "--no-x2",
         "-o", gdir + os.sep, PCB])
    run(["pcb", "export", "drill", "--format", "excellon", "--excellon-separate-th",
         "--generate-map", "--map-format", "gerberx2", "-o", gdir + os.sep, PCB])
    zpath = os.path.join(OUT, "FAM-PROTO_gerbers.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(glob.glob(os.path.join(gdir, "*"))):
            z.write(f, os.path.basename(f))
    print("  gerbers:", len(os.listdir(gdir)), "files ->", os.path.relpath(zpath, HERE))
    run(["pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "both",
         "-o", os.path.join(OUT, "FAM-PROTO_positions.csv"), PCB])
    for layers, name in (("F.Cu,F.SilkS,F.Fab,Edge.Cuts", "top"), ("B.Cu,Edge.Cuts", "bottom")):
        run(["pcb", "export", "svg", "--layers", layers, "--mode-single", "--page-size-mode", "2",
             "--exclude-drawing-sheet", "-o", os.path.join(OUT, f"FAM-PROTO_{name}.svg"), PCB])
    for side in ("top", "bottom"):
        run(["pcb", "render", "--side", side, "--width", "1600", "--height", "1600", "--quality", "basic",
             "-o", os.path.join(OUT, f"FAM-PROTO_3d_{side}.png"), PCB])
    print("  review pictures in", os.path.relpath(OUT, HERE))


def main():
    print("DRC:")
    ok = drc()
    print("DRC result:", "PASS" if ok else "FAIL")
    if not ok and "--force" not in sys.argv:
        return 1
    print("Manufacturing files:")
    fabrication()
    return 0


if __name__ == "__main__":
    sys.exit(main())

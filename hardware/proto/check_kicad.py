"""Check the KiCad project against the reference netlist (gen_proto.py).

Runs KiCad's own tools (kicad-cli): ERC, and netlist export; then compares
every net of the exported netlist with FAM-PROTO_nets.csv pin by pin.

Run:  python check_kicad.py
"""
import os
import subprocess
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_kicad  # noqa: E402
import gen_proto  # noqa: E402
import kicad_lib as kl  # noqa: E402

CLI = os.path.join(kl.KICAD, "bin", "kicad-cli.exe")
KDIR = os.path.join(HERE, "kicad")
SCH = os.path.join(KDIR, "FAM-PROTO.kicad_sch")


def run(args):
    r = subprocess.run([CLI] + args, capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()


def main():
    ok = True
    rc, out = run(["sch", "erc", "--format", "report", "--severity-error", "--severity-warning",
                   "-o", os.path.join(KDIR, "erc.rpt"), SCH])
    print("ERC:", out.splitlines()[0] if out else rc)
    rpt = open(os.path.join(KDIR, "erc.rpt"), encoding="utf-8").read()
    summary = [l for l in rpt.splitlines() if "ERC messages" in l]
    print("   ", summary[0].strip() if summary else "?")
    if "Errors 0" not in rpt or "Warnings 0" not in rpt:
        ok = False
        print(rpt)

    net_path = os.path.join(KDIR, "FAM-PROTO.net")
    rc, out = run(["sch", "export", "netlist", "--format", "kicadsexpr", "-o", net_path, SCH])
    tree = kl.parse(open(net_path, encoding="utf-8").read())[0]
    nets_node = next(x for x in tree if isinstance(x, list) and x[0] == "nets")
    kicad = {}
    for n in nets_node[1:]:
        name = kl.unq(next(x for x in n if isinstance(x, list) and x[0] == "name")[1]).lstrip("/")
        nodes = set()
        for x in n:
            if isinstance(x, list) and x[0] == "node":
                ref = kl.unq(next(y for y in x if isinstance(y, list) and y[0] == "ref")[1])
                pin = kl.unq(next(y for y in x if isinstance(y, list) and y[0] == "pin")[1])
                if not ref.startswith("#"):
                    nodes.add((ref, pin))
        if nodes:
            kicad[name] = nodes

    # reference, translated to KiCad pin numbers
    ref_nets = defaultdict(set)
    for ref, (value, pn, fp, block, pins, notes) in gen_proto.P.items():
        lid, fpn, pinmap = gen_kicad.kicad_part(ref)
        for our, (pname, net) in pins.items():
            if net:
                ref_nets[net].add((ref, pinmap[our] if pinmap else our))

    bad = 0
    for net, nodes in sorted(ref_nets.items()):
        if kicad.get(net) != nodes:
            bad += 1
            print(f"  MISMATCH {net}: missing {sorted(nodes - kicad.get(net, set()))} "
                  f"extra {sorted(kicad.get(net, set()) - nodes)}")
    extra = set(kicad) - set(ref_nets)
    for n in sorted(extra):
        if len(kicad[n]) > 1 or not n.startswith("unconnected"):
            bad += 1
            print(f"  EXTRA NET in KiCad: {n} {sorted(kicad[n])}")
    pins = sum(len(v) for v in ref_nets.values())
    print(f"netlist: {len(ref_nets)} nets / {pins} pins in reference, {len(kicad)} nets in KiCad -> "
          + ("IDENTICAL" if bad == 0 else f"{bad} differences"))
    ok = ok and bad == 0
    print("RESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

"""Minimal reader for KiCad symbol libraries (.kicad_sym, S-expressions)."""
import os
import re

KICAD = r"C:\Program Files\KiCad\10.0"
SYMDIR = os.path.join(KICAD, "share", "kicad", "symbols")

_TOKEN = re.compile(r'\s*(?:(\()|(\))|("(?:[^"\\]|\\.)*")|([^\s()"]+))')


def parse(text):
    """Parse S-expressions into nested lists; strings keep their quotes."""
    stack, cur, pos = [], [], 0
    while True:
        m = _TOKEN.match(text, pos)
        if not m or m.end() == pos:
            break
        pos = m.end()
        if m.group(1):
            stack.append(cur)
            cur = []
        elif m.group(2):
            done = cur
            cur = stack.pop()
            cur.append(done)
        else:
            cur.append(m.group(3) or m.group(4))
    return cur


def dump(node, indent=0):
    """Write nested lists back to S-expression text."""
    if not isinstance(node, list):
        return node
    if all(not isinstance(x, list) for x in node):
        return "(" + " ".join(node) + ")"
    pad = "\t" * (indent + 1)
    parts = []
    for x in node:
        parts.append(dump(x, indent + 1) if isinstance(x, list) else x)
    head = []
    rest = []
    for x, p in zip(node, parts):
        (rest if isinstance(x, list) else head).append(p)
    return "(" + " ".join(head) + "".join("\n" + pad + r for r in rest) + ")"


def unq(s):
    return s[1:-1] if s.startswith('"') else s


_cache = {}


def library(name):
    if name not in _cache:
        with open(os.path.join(SYMDIR, name + ".kicad_sym"), encoding="utf-8") as f:
            tree = parse(f.read())[0]
        _cache[name] = {unq(n[1]): n for n in tree if isinstance(n, list) and n[0] == "symbol"}
    return _cache[name]


def symbol(lib_id):
    """Return the symbol node, with 'extends' resolved, renamed to lib_id."""
    lib, name = lib_id.split(":")
    syms = library(lib)
    node = syms[name]
    ext = next((x for x in node if isinstance(x, list) and x[0] == "extends"), None)
    if ext:
        base = [x for x in syms[unq(ext[1])]]
        # take the parent's graphics/pins, the child's properties
        props = {unq(x[1]): x for x in node if isinstance(x, list) and x[0] == "property"}
        new = [base[0], base[1]]
        for x in base[2:]:
            if isinstance(x, list) and x[0] == "property" and unq(x[1]) in props:
                new.append(props.pop(unq(x[1])))
            elif isinstance(x, list) and x[0] == "symbol":
                y = list(x)
                y[1] = '"' + unq(y[1]).replace(unq(ext[1]), name, 1) + '"'
                new.append(y)
            else:
                new.append(x)
        new.extend(props.values())
        node = new
    out = list(node)
    out[1] = '"' + lib_id + '"'
    return out


def pins(sym):
    """List of (number, name, x, y, angle, length) from a symbol node (unit 0/1)."""
    res = []

    def walk(n):
        for x in n:
            if isinstance(x, list):
                if x[0] == "pin":
                    at = next(y for y in x if isinstance(y, list) and y[0] == "at")
                    ln = next(y for y in x if isinstance(y, list) and y[0] == "length")
                    nm = next(y for y in x if isinstance(y, list) and y[0] == "name")
                    nu = next(y for y in x if isinstance(y, list) and y[0] == "number")
                    res.append((unq(nu[1]), unq(nm[1]), float(at[1]), float(at[2]),
                                float(at[3]) if len(at) > 3 else 0.0, float(ln[1])))
                else:
                    walk(x)
    walk(sym)
    return res


if __name__ == "__main__":
    import sys
    for lid in sys.argv[1:]:
        try:
            s = symbol(lid)
            print(lid, sorted(pins(s), key=lambda p: (len(p[0]), p[0])))
        except KeyError as e:
            print(lid, "NOT FOUND", e)

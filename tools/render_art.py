#!/usr/bin/env python3
"""Inlines piece SVGs into the art templates, then renders them with rsvg-convert.

Templates in art/*.svg use placeholders such as
    <piece name="wN" x="2" y="1" size="45" filter="url(#shadow)"/>
which are replaced by the shapes from art/pieces/wN.svg (from tools/fetch_pieces.sh).
rsvg-convert does not load external SVGs through <image>, so the shapes have to be inlined.

Outputs:
    icon.png        48x48   Home Menu / Homebrew Launcher icon
    gfx/splash.png  400x240 top-screen splash
    cia/banner.png  256x128 Home Menu banner art
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)

OUTPUTS = [
    ("art/icon.svg", "icon.png", 48, 48),
    ("art/splash.svg", "gfx/splash.png", 400, 240),
    ("art/banner.svg", "cia/banner.png", 256, 128),
]


def piece_svg(name, cache={}):
    """Returns (viewBox, inner markup) of a piece SVG."""
    if name not in cache:
        path = f"art/pieces/{name}.svg"
        if not os.path.exists(path):
            sys.exit(f"{path} missing - run tools/fetch_pieces.sh first")
        src = open(path, encoding="utf-8").read()
        src = re.sub(r"<\?xml.*?\?>|<!DOCTYPE.*?>|<!--.*?-->", "", src, flags=re.S)
        m = re.search(r"<svg\b([^>]*)>(.*)</svg>", src, flags=re.S)
        if not m:
            sys.exit(f"{path}: not an SVG")
        attrs, inner = m.group(1), m.group(2)
        vb = re.search(r'viewBox="([^"]+)"', attrs)
        if vb:
            viewbox = vb.group(1)
        else:
            w = re.search(r'\bwidth="([\d.]+)', attrs)
            h = re.search(r'\bheight="([\d.]+)', attrs)
            viewbox = f"0 0 {w.group(1) if w else 45} {h.group(1) if h else 45}"
        cache[name] = (viewbox, inner)
    return cache[name]


def expand(template):
    def repl(m):
        a = dict(re.findall(r'(\w+)="([^"]*)"', m.group(1)))
        viewbox, inner = piece_svg(a["name"])
        group = "".join(f' {k}="{a[k]}"' for k in ("filter", "opacity") if k in a)
        return (f'<g{group}><svg x="{a["x"]}" y="{a["y"]}" width="{a["size"]}" height="{a["size"]}" '
                f'viewBox="{viewbox}" overflow="visible">{inner}</svg></g>')
    return re.sub(r"<piece\b([^>]*)/>", repl, template)


def main():
    os.makedirs("art/build", exist_ok=True)
    for src, out, w, h in OUTPUTS:
        svg = expand(open(src, encoding="utf-8").read())
        built = os.path.join("art/build", os.path.basename(src))
        open(built, "w", encoding="utf-8").write(svg)
        if "--svg-only" in sys.argv:
            continue
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
        subprocess.run(["rsvg-convert", "-w", str(w), "-h", str(h), built, "-o", out], check=True)
        print("rendered", out)


if __name__ == "__main__":
    main()

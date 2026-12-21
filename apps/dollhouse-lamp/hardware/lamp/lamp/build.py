"""Build every printed part and test piece, export STL / 3MF / STEP, run the fit checks and render previews.

    python -m lamp.build [--out OUT] [--docs DOCS] [--no-render]

Also rewrites the Checks table in the README next to these sources, whatever --out, --docs or
--no-render say. Exits non-zero if any check fails.
"""

import argparse
import sys
from pathlib import Path

from build123d import Mesher, Pos, Rotation, export_step, export_stl

from . import checks
from . import params as p
from . import reference as ref
from .coupons import build_coupons
from .geom import box, ground
from .parts import build_all, build_clip, print_poses

HERE = Path(__file__).resolve().parent.parent
PREFIX = "dollhouse-lamp"

BROWN = (0.52, 0.34, 0.20)
BRASS = (0.85, 0.65, 0.28)
WHITE = (0.96, 0.95, 0.91)
POST = (0.62, 0.76, 0.85)
STEEL = (0.62, 0.65, 0.68)
LED = (1.0, 0.80, 0.35)
COLOURS = {"base": BROWN, "pole": BROWN, "led-post": POST, "shade": WHITE, "finial": BRASS}
WIRES = {"wire-5v": (0.85, 0.2, 0.2), "wire-data": (0.2, 0.65, 0.3), "wire-gnd": (0.25, 0.4, 0.85)}


def export(name, solid, out: Path):
    """Write one part as STL, STEP and 3MF into out/. Fine tolerances: the parts are tiny."""
    export_stl(solid, str(out / f"{name}.stl"), tolerance=0.01, angular_tolerance=0.1)
    export_step(solid, str(out / f"{name}.step"))
    mesher = Mesher()
    mesher.add_shape(solid, linear_deflection=0.01, angular_deflection=0.1)
    mesher.write(str(out / f"{name}.3mf"))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(HERE / "out"))
    ap.add_argument("--docs", default=str(HERE / "docs"))
    ap.add_argument("--no-render", action="store_true")
    args = ap.parse_args(argv)
    out, docs = Path(args.out), Path(args.docs)
    out.mkdir(parents=True, exist_ok=True)
    docs.mkdir(parents=True, exist_ok=True)

    # Leftovers from an earlier build mustn't be packed with, or vouch for, this one.
    for old in [out / "checks.txt", *out.glob(f"{PREFIX}-*")]:
        old.unlink(missing_ok=True)

    print("building…", flush=True)
    parts = build_all()
    lamp, coupons = print_poses(parts), build_coupons(parts)
    printed = {**lamp, **coupons}
    for name, solid in printed.items():
        if not solid.is_valid:
            print(f"FAIL: {name} is not a valid solid", file=sys.stderr)
            return 1
        export(f"{PREFIX}-{name}", solid, out)
        print(f"  exported {name} (~{solid.volume * p.PLA:.1f} g PLA solid)")
    print(f"  the lamp's {len(lamp)} pieces: ~{sum(s.volume for s in lamp.values()) * p.PLA:.0f} g PLA solid")

    print("running checks…", flush=True)
    results = checks.run(parts, printed)
    width = max(len(n) for n, _, _ in results)
    report = ["Dollhouse lamp (COM-897)"]
    for name, ok, detail in results:
        line = f"{'PASS' if ok else 'FAIL'}  {name.ljust(width)}  {detail}"
        print("  " + line)
        report.append(line)
    (out / "checks.txt").write_text("\n".join(report) + "\n", encoding="utf-8")
    _update_readme_checks(results)

    if not args.no_render:
        print("rendering previews…", flush=True)
        _render_all(parts, printed, docs)

    failed = [n for n, ok, _ in results if not ok]
    if failed:
        print(f"{len(failed)} check(s) failed: {', '.join(failed)}", file=sys.stderr)
        return 1
    print("all checks passed")
    return 0


README_CHECKS = ("<!-- checks:start (written by lamp.build; edit checks.py, not this table) -->",
                 "<!-- checks:end -->")


def _update_readme_checks(results):
    """Rewrite the README's Checks table from this run's results, so its numbers can't go stale."""
    readme = HERE / "README.md"
    text = readme.read_text(encoding="utf-8")
    start, end = README_CHECKS
    i, j = text.index(start) + len(start), text.index(end)
    rows = ["| Check | Result |", "|---|---|"]
    rows += [f"| {name} | {'' if ok else '**FAIL** '}{detail} |" for name, ok, detail in results]
    readme.write_text(text[:i] + "\n" + "\n".join(rows) + "\n" + text[j:], encoding="utf-8")


def _colour(name):
    return COLOURS.get(name, BRASS)


def _render_all(parts, printed, docs: Path):
    from .render import render

    wires = [(w, WIRES[n], 1.0) for n, w in ref.wires(droop=True).items()]
    lamp = [(s, WHITE if n == "led-post" else _colour(n), 1.0) for n, s in parts.items()]
    render(lamp + wires, docs / "back.png", view=(18, 60), size=(6, 9), title="From behind: the wires leave the base")

    inside = [(s, _colour(n), 1.0) for n, s in parts.items()]
    inside += [(build_clip(), STEEL, 1.0), (ref.strip(), WHITE, 1.0)] + [(x, LED, 1.0) for x in ref.leds()]

    def cut(zone):
        keep = box(-60, 0, -60, 60, -5, 200) & zone
        items = [(s & keep, c, a) for s, c, a in inside if checks.volume(s & keep) > 0]
        return items + [(w & zone, c, a) for w, c, a in wires if checks.volume(w & zone) > 0]

    render(cut(box(-60, 60, -20, 24, -5, 22)), docs / "section-base.png", view=(0, 0), size=(9, 6),
           title=f"Base cut in half: {p.BEND_R:.0f} mm bend, with the clip under the wires")
    render(cut(box(-60, 60, -60, 60, 96, 140)), docs / "section-top.png", view=(0, 0), size=(8, 7),
           title=f"Top cut in half: {p.BEND_R:.0f} mm bend, then a {p.PAD_BEND_R:.0f} mm loop to the LED pads")

    def lay(spots, turned=False):
        return [((Pos(x, y, 0) * ground((Rotation(180, 0, 0) if turned else Rotation(0, 0, 0)) * printed[n])),
                 BROWN if n.startswith(("base", "pole", "coupon")) else WHITE if n in ("shade", "led-post") else BRASS,
                 1.0) for n, x, y in spots]

    render(lay([("pole-left", 0, -22), ("pole-right", 0, -12), ("base", -38, 16), ("led-post", -4, 16),
                ("shade", 34, 16), ("ring-bottom", 64, -22), ("ring-middle", 64, -8), ("ring-top", 64, 6), ("wire-clip", -72, 16),
                ("finial", 64, 18)]),
           docs / "print-plate.png", view=(40, -86), size=(10, 7), title="Every piece as it prints")
    render(lay([("pole-left", 0, -18), ("base", -38, 12), ("led-post", -4, 12), ("shade", 34, 12)], turned=True)
           + lay([("wire-clip", -72, 12)]),
           docs / "turned-over.png", view=(58, -88), size=(10, 7),
           title="Turned over: wire channel, clip and its pocket, post slot, spokes")
    names = [n for n in printed if n.startswith("coupon")]
    render(lay([(names[0], -32, -6), (names[1], -32, 6), (names[2], 24, 0)])
           + lay([(names[0], 0, 0), (names[2], 46, 0)], turned=True),
           docs / "coupons.png", view=(48, -84), size=(9, 5), title="Test pieces (one pole half and the base slice also turned over)")


if __name__ == "__main__":
    sys.exit(main())

"""Fit checks. Each returns (name, ok, detail); build.py exits non-zero, and the release refuses to
pack, if any fails."""

import math
from itertools import combinations

import numpy as np
from build123d import CenterOf, Compound, Pos, Rotation

from . import params as p
from . import reference as ref
from .geom import box
from .parts import CLIP_BUMP_DEG, R_IN, SLOT_ROOF_Z, build_clip

EPS = 1e-3


def volume(shape):
    """Total volume in mm³; 0 for an empty result."""
    return sum(s.volume for s in shape.solids()) if shape else 0.0


def overlap(a, b):
    """Volume two shapes share, in mm³."""
    return volume(a & b)


def across(solid, z, side=1, start=0):
    """Thickness in mm of whatever lies along the x axis on one side, from `start` out, at height z."""
    lo, hi = sorted((side * start, side * 40))
    return volume(solid & box(lo, hi, -0.05, 0.05, z - 0.05, z + 0.05)) / 0.01


def foot_area(solid):
    """Flat area touching the bed."""
    return sum(f.area for f in solid.faces()
               if f.bounding_box().max.Z < 0.01 and abs(f.normal_at().Z) > 0.99)


def run(parts, printed):
    """Run every check on the assembled `parts` and the `printed` pieces in their print poses."""
    results = []

    def add(name, ok, detail):
        results.append((name, bool(ok), detail))

    washer, strip, leds, wires = ref.washer(), ref.strip(), ref.leds(), ref.wires()

    # Sound, single solids, flat on the bed.
    bad, sizes = [], []
    for name, s in printed.items():
        b = s.bounding_box()
        foot = foot_area(s)
        fits = all(v <= w for v, w in zip((b.size.X, b.size.Y, b.size.Z), p.BED)) and abs(b.min.Z) < EPS
        if not (s.is_valid and len(s.solids()) == 1 and fits and foot >= p.MIN_FOOT):
            bad.append(name)
        sizes.append(f"{name} {b.size.X:.1f} × {b.size.Y:.1f} × {b.size.Z:.1f} ({foot:.0f} mm² on the bed)")
    add("Every part is one solid and sits flat on the P1S bed", not bad,
        (f"problem with {', '.join(bad)}; " if bad else "") + "; ".join(sizes))

    # Nothing overlaps in the assembled lamp.
    everything = {**parts, "washer": washer, "strip": strip}
    clashes = [f"{a}/{b} {overlap(everything[a], everything[b]):.2f} mm³" for a, b in combinations(everything, 2)
               if overlap(everything[a], everything[b]) > EPS]
    for name, s in parts.items():
        v = sum(overlap(s, led) for led in leds)
        if v > EPS:
            clashes.append(f"{name}/LEDs {v:.2f} mm³")
    add("Nothing overlaps", not clashes,
        ", ".join(clashes) or "base, pole, rings, post, shade, finial, washer, strip and LEDs all clear each other")

    # Wires clear every part along the whole route.
    hits = [f"{w}/{n}" for w, t in wires.items() for n, s in {**parts, "washer": washer}.items()
            if overlap(t, s) > EPS]
    sound = all(t.is_valid for t in wires.values())
    add("Wires clear every part", not hits and sound,
        ", ".join(hits) or f"three Ø{p.WIRE_D} wires run from the LED pads to behind the base without touching anything")

    # Bends.
    turns = [abs(m[1]) for m in ref.wire_moves()[1] if m[0] == "turn"]
    add("No sharp wire bends", min(turns[1:]) >= p.MIN_BEND_R and turns[0] >= p.MIN_PAD_BEND_R,
        f"centreline radius {min(turns[1:]):.1f} mm at both ends of the pole (need ≥ {p.MIN_BEND_R:.0f}), the printed "
        f"wall inside each bend {R_IN:.1f}; {turns[0]:.1f} where single wires loop to the pads "
        f"(need ≥ {p.MIN_PAD_BEND_R:.0f})")

    # The wires can be fitted: straight down through the base, then swung back into the slot.
    b = p.WIRE_D + 0.1
    drop = box(-b, b, -b, b, -5, p.BEND_LOW_Z)
    under = box(-1.4, 1.4, p.POLE_D / 2, p.BASE_D / 2 + 1, -5, SLOT_ROOF_Z - 0.6)
    blocked = sum(overlap(s, c) for s in (parts["base"], parts["pole"]) for c in (drop, under))
    held = overlap(washer, box(-1.4, 1.4, 8, 11.5, ref.WASHER_Z, ref.WASHER_Z + p.WASHER_T)) / (2.8 * 3.5 * p.WASHER_T)
    add("Wires fit from below", blocked < EPS and held > 0.99,
        f"a {2 * b:.1f} mm square bundle drops straight through the base, and the slot is open underneath all the "
        f"way to the back edge (blocked {blocked:.3f} mm³); the washer then covers the slot "
        f"out to {p.WASHER_OD / 2:.0f} mm, leaving the last {(p.BASE_D - p.WASHER_OD) / 2:.0f} mm at the rim open")

    edge_gap = p.BASE_D / 2 - p.CLIP_TONGUE_END
    # The printed clip, used instead of the washer.
    clip = build_clip()
    seated = sum(overlap(clip, s) for s in (*parts.values(), *wires.values()))
    snap = overlap(Pos(0, 0, -1.2) * clip, parts["base"])     # the bumps on the pocket wall on the way in
    wall = p.WASHER_OD / 2 + p.WASHER_CLEAR
    squeeze = wall - p.CLIP_CLEAR + p.CLIP_BUMP - wall
    arm = math.radians(p.CLIP_ARM_DEG) * (wall - p.CLIP_CLEAR - p.CLIP_ARM_T / 2)
    bump = math.radians(CLIP_BUMP_DEG) * wall
    # A beam held at both ends and pushed in the middle; the bump stiffens the middle, so the truth lies between.
    low, high = (12 * p.CLIP_ARM_T * squeeze / free ** 2 * 100 for free in (arm, arm - bump))
    gap_r = wall - p.CLIP_CLEAR - p.CLIP_ARM_T - 0.4
    stuck = sum(overlap(clip, Rotation(0, 0, a) * box(gap_r - 0.2, gap_r + 0.2, -2, 2, 0, 3)) for a in p.CLIP_ANGLES)
    tongue = box(-1, 1, 3, 14, p.CLIP_Z0, p.CLIP_Z0 + p.CLIP_T)
    covered = overlap(clip, tongue) / volume(tongue)
    add("Wire clip snaps in under the wires", seated < EPS and snap > 0.05 and covered > 0.99 and stuck < EPS
        and high <= p.MAX_CLIP_STRAIN,
        f"seated, it touches nothing (overlap {seated:.3f} mm³); its bumps squeeze {squeeze:.1f} mm per side on the way "
        f"in, stretching the arms an estimated {low:.1f}-{high:.1f}% (need ≤ {p.MAX_CLIP_STRAIN}); its tongue fills the slot "
        f"to within {edge_gap:.1f} mm of the back edge")

    # The post goes on over the wires, with nothing to thread.
    v = sum(overlap(Pos(0, 0, dz) * parts["led-post"], t) for dz in range(0, 21, 2) for t in wires.values())
    add("Post slides down over the wires", v < EPS,
        f"checked every 2 mm of a 20 mm drop onto the pole, with the wires already in it (overlap {v:.3f} mm³)")

    # Shade lifts off.
    v = 0.0
    for dz in range(0, 41, 4):
        moved = Pos(0, 0, dz) * parts["shade"]
        v += overlap(moved, parts["led-post"]) + overlap(moved, strip) + sum(overlap(moved, x) for x in leds)
        v += sum(overlap(moved, t) for t in wires.values())
    inner = parts["shade"].distance_to(Compound(leds))
    add("Shade lifts straight off", v < EPS and inner >= p.MIN_LED_GAP,
        f"checked every 4 mm of a 40 mm lift (overlap {v:.3f} mm³); LEDs at least {inner:.1f} mm from the shade "
        f"(need ≥ {p.MIN_LED_GAP:.0f})")

    # The strip goes once round, below the wires.
    length, round_ = p.LED_COUNT * p.LED_PITCH, 2 * math.pi * p.POST_R
    exit_bottom = p.BEND_TOP_Z + R_IN
    add("Four LEDs go round once", abs(round_ - length) <= 1.0 and p.STRIP_Z0 + p.STRIP_W < exit_bottom,
        f"{length:.1f} mm of strip on a {round_:.1f} mm circumference; the wires come out "
        f"{exit_bottom - p.STRIP_Z0 - p.STRIP_W:.1f} mm above it")

    # Walls, measured on the solids.
    base, post, finial = parts["base"], parts["led-post"], parts["finial"]
    edge = p.BASE_D / 2
    column = box(-0.05, 0.05, edge - 0.03, edge - 0.01, SLOT_ROOF_Z - 0.5, 20)   # its thinnest, at the very edge
    rim_roof = volume(base & column) / (0.1 * 0.02)
    pocket_r = p.WASHER_OD / 2 + p.WASHER_CLEAR
    ceiling = volume(base & box(pocket_r - 0.15, pocket_r - 0.05, -0.05, 0.05, -1, 20)) / 0.01
    pocket_wall = across(base, p.CLIP_BUMP_Z, start=p.WASHER_OD / 2)
    pole_wall = min(across(parts["pole"], z, side) for z in (30, 60, 90) for side in (-1, 1))
    collar = across(base, p.BASE_H - 0.3)
    roof = volume(post & box(-0.05, 0.05, 9.45, 9.55, p.BEND_TOP_Z + p.BEND_R, 125)) / 0.01
    thick = min(ceiling, pocket_wall, pole_wall, collar, roof)
    shade_wall = min(across(parts["shade"], z, side) for z in (104, 115, 126) for side in (-1, 1))
    trim = min([across(finial, p.SHADE_Z1 + dz) for dz in np.arange(0.1, p.PIN_H, 0.2)]
               + [across(parts[n], beads[0][0] - beads[0][2] * p.RING_FLAT + 0.1)
                  for n, beads in (("ring-bottom", p.RING_BOTTOM), ("ring-middle", p.RING_MIDDLE), ("ring-top", p.RING_TOP))])
    add("Wall thickness", thick >= p.MIN_WALL - EPS and min(rim_roof, shade_wall) >= p.MIN_THIN_WALL - 0.01
        and trim >= p.MIN_TRIM_WALL,
        f"over the washer {ceiling:.1f}, round it {pocket_wall:.1f}, pole {pole_wall:.1f}, collar {collar:.1f}, over the "
        f"post's slot {roof:.1f} (need ≥ {p.MIN_WALL}); shade {shade_wall:.1f}, over the wire slot at the rim "
        f"{rim_roof:.2f} (need ≥ {p.MIN_THIN_WALL}); rings and finial {trim:.2f} (need ≥ {p.MIN_TRIM_WALL})")

    # Pole engagement.
    low, high = p.BASE_H - p.POLE_Z0, p.POLE_Z1 - p.POST_Z0
    add("Pole seats about 8 mm at each end", min(low, high) >= 8.0,
        f"{low:.1f} mm in the base, {high:.1f} mm in the post, {p.POLE_FIT} mm clearance per side")

    # Tip-over, with PLA counted as solid (a real, hollower print puts less weight up high).
    lamp = [(s.volume * p.PLA, s.center(CenterOf.MASS).Z) for s in parts.values()]
    lamp.append((p.ELECTRONICS_G, p.STRIP_Z0 + p.STRIP_W / 2))

    def tip_over(extra):
        mass = lamp + [extra]
        total = sum(m for m, _ in mass)
        com = sum(m * z for m, z in mass) / total
        return total, com, math.degrees(math.atan(p.BASE_D / 2 / com))

    total, com, tip = tip_over((washer.volume * p.STEEL, ref.WASHER_Z + p.WASHER_T / 2))
    add("Stands by itself with the washer", tip >= p.MIN_TIP_DEG,
        f"tips past {tip:.1f}° (need ≥ {p.MIN_TIP_DEG:.0f}): {total:.0f} g, {washer.volume * p.STEEL:.1f} g of it the "
        f"washer, centre of mass {com:.0f} mm up; a pull on the wire isn't counted")

    total, com, tip = tip_over((clip.volume * p.PLA, clip.center(CenterOf.MASS).Z))
    add("Stands with the wire clip instead", tip >= p.MIN_TIP_CLIP_DEG,
        f"tips past {tip:.1f}° (need ≥ {p.MIN_TIP_CLIP_DEG:.0f}): {total:.0f} g, centre of mass {com:.0f} mm up; easier to "
        f"knock over, so stick the base down")

    # Overall size.
    bb = Compound(list(parts.values())).bounding_box()
    body = 2 * p.SHADE_R0
    add("Size", p.HEIGHT[0] <= bb.max.Z <= p.HEIGHT[1] and p.SHADE_WIDTH[0] <= body <= p.SHADE_WIDTH[1],
        f"{bb.max.Z:.1f} mm tall (card: {p.HEIGHT[0]:.0f}-{p.HEIGHT[1]:.0f}), base {p.BASE_D:.0f}, shade {body:.0f} "
        f"(card: {p.SHADE_WIDTH[0]:.0f}-{p.SHADE_WIDTH[1]:.0f}), {bb.size.X:.1f} with its trim")
    return results

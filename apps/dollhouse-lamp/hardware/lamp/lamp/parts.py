"""The printed parts, in the assembled lamp's position, plus their print poses."""

import math

import numpy as np
from build123d import Polyline, Pos, Rotation, extrude, make_face

from . import params as p
from .geom import bend_arc, box, cyl, ground, revolved, slab, smooth

R_IN = p.BEND_R - p.CHANNEL_D / 2      # wall on the inside of each bend
R_OUT = p.BEND_R + p.CHANNEL_D / 2
HALF = p.CHANNEL_D / 2
CLIP_BUMP_DEG = 16                     # how much of each clip arm its bump takes up
SLOT_ROOF_Z = p.BEND_LOW_Z - R_IN      # top of the wire slot where it leaves the base


def _low_slot():
    """Everything below the bottom bend's inside wall, open underneath and out the back."""
    return slab([(-HALF, -1), (-HALF, p.BEND_LOW_Z)] + bend_arc(R_IN, p.BEND_R, p.BEND_LOW_Z, False)
                + [(40, SLOT_ROOF_Z), (40, -1)], p.CHANNEL_D)


def _pole_top_slot():
    """Everything above the top bend's inside wall, so the pole pushes up past the wires."""
    z = p.BEND_TOP_Z
    top = p.POLE_Z1 + 5
    slot = slab([(-HALF, z)] + bend_arc(R_IN, p.BEND_R, z, True) + [(p.BEND_R, top), (-HALF, top)], p.CHANNEL_D)
    # The bend meets the pole's end 0.5 short of its surface; take that sliver off.
    return slot + box(-HALF, HALF, 0, p.POLE_D, p.POLE_Z1 - 2, top)


def _post_slot():
    """Everything below the top bend's outside wall, open underneath and out the back, so the post slides
    down over wires already in the pole instead of having them threaded through it."""
    z = p.BEND_TOP_Z
    return slab(bend_arc(R_OUT, p.BEND_R, z, True) + [(40, z + R_OUT), (40, p.POST_Z0 - 1), (-HALF, p.POST_Z0 - 1)],
                p.CHANNEL_D)


def base_outline():
    """The base's (r, z) profile."""
    r, h = p.BASE_D / 2, p.BASE_RIM_H
    return ([(r, 0), (r, h), (r - 0.3, h + 0.5), (r - 0.9, h + 0.8), (r - 1.6, h + 0.9), (r - 1.6, h + 1.5),
             (r - 2.0, h + 1.9)]
            + smooth([(r - 2.2, h + 1.9), (r - 5.9, h + 2.6), (5.6, h + 4.0), (p.COLLAR_R, p.BASE_H - 0.6)])
            + [(p.COLLAR_R, p.BASE_H)])


def build_base():
    """The base, with the pole's socket, the wire slot and the grooved washer pocket."""
    depth = p.WASHER_T + p.WASHER_DEPTH_CLEAR
    pocket = (cyl(p.WASHER_OD / 2 + p.WASHER_CLEAR, -1, depth)
              - cyl(p.WASHER_ID / 2 - p.BOSS_CLEAR, -2, depth + 1))
    socket = cyl(p.POLE_D / 2 + p.POLE_FIT, p.POLE_Z0, p.BASE_H + 1)
    r, z, g = p.WASHER_OD / 2 + p.WASHER_CLEAR, p.CLIP_BUMP_Z, p.CLIP_GROOVE
    groove = (revolved([(r - 1, z - 0.7), (r, z - 0.7), (r + g, z - 0.35), (r + g, z + 0.35), (r, z + 0.7),
                        (r - 1, z + 0.7)]) - cyl(r - 0.5, -1, 9))
    return revolved(base_outline()) - pocket - groove - socket - _low_slot()


def build_clip():
    """Snaps into the washer's pocket and closes the wire slot from the pole to just short of the back edge."""
    z0, z1, b = p.CLIP_Z0, p.CLIP_Z0 + p.CLIP_T, p.CLIP_BUMP
    r = p.WASHER_OD / 2 + p.WASHER_CLEAR - p.CLIP_CLEAR
    boss = p.WASHER_ID / 2 - p.BOSS_CLEAR
    ring = cyl(r, z0, z1) - cyl(boss + p.CLIP_CLEAR, -1, 9)
    zb = p.CLIP_BUMP_Z
    bumps = revolved([(r - 0.5, zb - 0.65), (r, zb - 0.65), (r + b, zb - 0.15), (r + b, zb + 0.15), (r, zb + 0.65),
                      (r - 0.5, zb + 0.65)]) - cyl(r - 0.5, -1, 9)
    gap = cyl(r - p.CLIP_ARM_T, -1, 9) - cyl(r - p.CLIP_ARM_T - 0.8, -2, 10)
    for a in p.CLIP_ANGLES:
        ring -= gap & _wedge(a, p.CLIP_ARM_DEG)
        ring += bumps & _wedge(a, CLIP_BUMP_DEG)
    half = HALF - p.CLIP_TONGUE_CLEAR
    return ring + box(-half, half, -half, p.CLIP_TONGUE_END, z0, z1)


def _wedge(angle, width):
    a, far = math.radians(width / 2), 30
    pts = [(0, 0), (far * math.cos(a), -far * math.sin(a)), (far * math.cos(a), far * math.sin(a))]
    return Rotation(0, 0, angle) * (Pos(0, 0, -5) * extrude(make_face(Polyline(*pts, close=True)), 20))


def build_pole():
    """The glued pole; pole_halves() splits it."""
    return (cyl(p.POLE_D / 2, p.POLE_Z0, p.POLE_Z1) - cyl(HALF, p.POLE_Z0 - 1, p.POLE_Z1 + 1)
            - _low_slot() - _pole_top_slot())


def pole_halves(pole):
    """(left, right), split front to back so both seams face the front and the back."""
    return pole & box(-50, 0, -50, 50, -50, 200), pole & box(0, 50, -50, 50, -50, 200)


def build_ring(beads):
    """One slip-on ring from its (z, radius, height) beads."""
    outline = []
    for z, r, h in beads:
        for t in np.linspace(0, 1, 13):
            outline.append((p.RING_ROOT_R + (r - p.RING_ROOT_R) * max(0.0, math.sin(math.pi * t)) ** 0.6,
                            z - h / 2 + h * t))
    solid = None
    for i in range(len(beads)):
        bead = revolved(outline[13 * i:13 * (i + 1)])
        solid = bead if solid is None else solid + bead
    (z0, _, h0), (z1, _, h1) = beads[0], beads[-1]
    solid &= box(-20, 20, -20, 20, z0 - h0 * p.RING_FLAT, z1 + h1 * p.RING_FLAT)
    return solid - cyl(p.POLE_D / 2 + p.RING_FIT, 0, 200)


def build_post():
    """The LED post, with the stub and pin that carry the shade."""
    hub_bottom = p.SHADE_Z1 - p.HUB_H
    solid = (cyl(p.POST_R, p.POST_Z0, p.POST_Z1) + cyl(p.STUB_R, p.POST_Z1, hub_bottom)
             + cyl(p.PIN_R, hub_bottom, p.SHADE_Z1 + p.PIN_H))
    return solid - cyl(p.POLE_D / 2 + p.POLE_FIT, p.POST_Z0 - 1, p.POLE_Z1) - _post_slot()


def shade_outer_r(z):
    """The shade's outside radius at height z, without its trim."""
    t = (z - p.SHADE_Z0) / (p.SHADE_Z1 - p.SHADE_Z0)
    return p.SHADE_R0 + t * (p.SHADE_R1 - p.SHADE_R0)


def build_shade():
    """The shade, with its spokes and hub."""
    z0, z1, w = p.SHADE_Z0, p.SHADE_Z1, p.SHADE_WALL

    def shell(a, b, extra):
        ra, rb = shade_outer_r(a), shade_outer_r(b)
        slope = (rb - ra) / (b - a)
        outer = revolved([(ra + extra, a), (rb + extra, b)])
        return outer - revolved([(ra - w - slope, a - 1), (rb - w + slope, b + 1)])

    solid = shell(z0, z1, 0) + shell(z0, z0 + p.TRIM_H, p.TRIM) + shell(z1 - p.TRIM_H, z1, p.TRIM)
    solid += cyl(p.HUB_R, z1 - p.HUB_H, z1)
    reach = p.SHADE_R1 - w / 2
    for a in (90, 210, 330):
        solid += Rotation(0, 0, a) * box(0, reach, -p.SPOKE_W / 2, p.SPOKE_W / 2, z1 - p.SPOKE_H, z1)
    return solid - cyl(p.PIN_R + p.PIN_FIT, z1 - 5, z1 + 5)


def build_finial():
    """The ball on top, with a hole for the post's pin."""
    b = p.FINIAL_BALL_R
    ball = [(max(0.05, b * math.sin(t)), 3.5 - b * math.cos(t)) for t in np.linspace(0.95, math.pi, 14)]
    outline = [(p.FINIAL_FOOT_R, 0), (p.FINIAL_FOOT_R, 0.7), (2.3, 1.2)] + ball
    z = p.SHADE_Z1
    return (revolved([(r, h + z) for r, h in outline])
            - cyl(p.PIN_R + p.FINIAL_FIT, z - 1, z + p.PIN_H + 0.1))


def build_all():
    """{name: solid} for the assembled lamp, with the pole still in one piece."""
    return {"base": build_base(), "pole": build_pole(), "ring-bottom": build_ring(p.RING_BOTTOM),
            "ring-middle": build_ring(p.RING_MIDDLE), "ring-top": build_ring(p.RING_TOP), "led-post": build_post(),
            "shade": build_shade(), "finial": build_finial()}


def lay_half(half, left):
    """A pole half with its split face on the bed."""
    return ground(Rotation(0, 90 if left else -90, 0) * half)


def print_poses(parts):
    """{name: solid} for every printed piece, as it sits on the bed."""
    left, right = pole_halves(parts["pole"])
    return {
        "base": ground(parts["base"]),
        "wire-clip": ground(build_clip()),
        "pole-left": lay_half(left, True),
        "pole-right": lay_half(right, False),
        "ring-bottom": ground(parts["ring-bottom"]),
        "ring-middle": ground(parts["ring-middle"]),
        "ring-top": ground(parts["ring-top"]),
        "led-post": ground(parts["led-post"]),
        "shade": ground(Rotation(180, 0, 0) * parts["shade"]),
        "finial": ground(Pos(0, 0, -p.SHADE_Z1) * parts["finial"]),
    }

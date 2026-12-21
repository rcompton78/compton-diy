"""Parts that aren't printed, for the fit checks and the pictures: washer, LED strip, LEDs, wires."""

import math

from build123d import Rotation

from . import params as p
from .geom import box, cyl, sweep_tube

WASHER_Z = 0.2            # it sits just inside the pocket
# Three wires in a triangle, as (x, offset towards the inside of the bends), just apart.
_D = p.WIRE_D / 2 + 0.03
BUNDLE = {"wire-5v": (-_D, -_D * 0.6), "wire-data": (_D, -_D * 0.6), "wire-gnd": (0.0, _D * 1.15)}


def washer():
    """The M12 washer, seated in the base."""
    return cyl(p.WASHER_OD / 2, WASHER_Z, WASHER_Z + p.WASHER_T) - cyl(p.WASHER_ID / 2, -1, 9)


def strip():
    """The LED strip's backing, wrapped round the post."""
    return cyl(p.POST_R + p.STRIP_T, p.STRIP_Z0, p.STRIP_Z0 + p.STRIP_W) - cyl(p.POST_R, 0, 200)


def leds():
    """LED packages, pushed out to where a flat package really sits on the round post."""
    r, z, h = p.POST_R + p.STRIP_T, p.STRIP_Z0 + p.STRIP_W / 2, p.LED_SIZE / 2
    return [Rotation(0, 0, 45 + 90 * i) * box(r, r + p.LED_H, -h, h, z - h, z + h) for i in range(p.LED_COUNT)]


def wire_moves(tail=2.0, droop=False):
    """The wires' centreline from the LED pads, through the pole, to behind the base."""
    reach = p.POST_R + p.PAD_BEND_R
    moves = [("line", 3.0), ("turn", p.PAD_BEND_R, 90), ("line", p.POST_R - p.BEND_R), ("turn", p.BEND_R, 90),
             ("line", p.BEND_TOP_Z - p.BEND_LOW_Z), ("turn", p.BEND_R, 90),
             ("line", p.BASE_D / 2 - p.BEND_R + tail)]
    if droop:             # down to the table and away, for the pictures
        drop, r = p.BEND_LOW_Z - p.BEND_R - 1.0, 25.0
        a = math.degrees(math.acos(1 - drop / (2 * r)))
        moves += [("turn", r, -a), ("turn", r, a), ("line", 25.0)]
    start = (reach, p.BEND_TOP_Z + p.BEND_R - p.PAD_BEND_R - 3.0)
    return start, moves


def wires(droop=False):
    """{name: solid} for the three wires along the whole path."""
    start, moves = wire_moves(droop=droop)
    return {n: sweep_tube(start, 90, moves, p.WIRE_D / 2, x, off) for n, (x, off) in BUNDLE.items()}

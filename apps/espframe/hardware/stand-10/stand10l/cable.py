"""Landscape stand (COM-684, rerouted in COM-722). Cable path from the plug exit to the panel jack, sampled as
world-frame points.

Path: plug exit (pointing −x) -> an R bend down the screen, in the gap between the shell's back and the plate -> a
straight run down the left wall, outside the bottom-left riser and under the frame's M3 bosses -> an R bend rearwards
onto the floor, through the plate's bottom-left notch and the foot's front slot -> straight back into the tray -> an R
bend right -> along the tray floor -> an R bend rearwards -> into the back of the jack body in the middle of the rear
wall. No coil: the spare lead lies loose in the tray.
"""

import math
from dataclasses import dataclass

from build123d import Vector

from . import params as p
from .frames import screen_point


@dataclass
class CablePath:
    points: list            # world Vectors, ~1 mm apart
    length: float           # mm, plug exit to jack body
    min_radius: float       # tightest bend along the path, mm
    bend_end: int           # index of the last point of the floor bend (everything before it is behind the board)
    drop: float             # straight run down the wall before the floor bend (spare room), mm


def _arc(cx, cy, r, a0, a1, z0, z1, n=None):
    n = n or max(8, int(abs(a1 - a0) * r))
    out = []
    for i in range(n + 1):
        t = i / n
        a = a0 + (a1 - a0) * t
        out.append((cx + r * math.cos(a), cy + r * math.sin(a), z0 + (z1 - z0) * t))
    return out


def _line(a, b, n=None):
    d = math.dist(a, b)
    n = n or max(2, int(d))
    return [tuple(a[k] + (b[k] - a[k]) * i / n for k in range(3)) for i in range(n + 1)]


def floor_bend_start_y() -> float:
    """Screen-frame height where the cable leaves the wall run for the floor bend: the bend (in the up–depth plane,
    from down the screen to world-rearward, 90° + the lean) drops R·(1 + S) in world Z and must end on the floor."""
    R, r = p.BEND_R, p.CABLE_D / 2
    z_floor = p.FLOOR + r
    z0 = screen_point(p.CABLE_X, 0, p.PORT_DEPTH).Z          # wall-run line at the shell's bottom edge
    return (z_floor + R * (1 + p.S) - z0) / p.C


def build_path() -> CablePath:
    R, Rw = p.BEND_R, p.WALL_BEND_R
    r = p.CABLE_D / 2
    x, d0 = p.CABLE_X, p.PORT_DEPTH
    # Bend off the plug, in the screen plane at the port's depth: from heading −x to heading down, centre Rw below
    # the plug's end.
    cy = p.PORT_Y - Rw
    head = [(p.PLUG_END_X + Rw * math.cos(a), cy + Rw * math.sin(a), d0)
            for a in (math.radians(90 + 90 * i / 40) for i in range(41))]
    # Straight down the wall to the floor bend.
    y1 = floor_bend_start_y()
    drop = cy - y1
    if drop < 0:
        raise ValueError(f"no room for the floor bend: it must start at y {y1:.1f}, below the wall bend's end y {cy:.1f}")
    head += _line((x, cy, d0), (x, y1, d0))[1:]
    world = [screen_point(*q) for q in head]

    # Floor bend in the world YZ plane, from down the screen (−S, −C) to rearward (+Y); its centre is R along the
    # normal (C, −S), and it ends R below the centre, on the tray floor.
    e = world[-1]
    ccy, ccz = e.Y + R * p.C, e.Z - R * p.S
    a0 = math.atan2(e.Z - ccz, e.Y - ccy)
    bend = [(v.X, v.Y, v.Z) for v in world[:-1]] + [(x, yy, zz) for (yy, zz, _) in _arc(ccy, ccz, R, a0, 1.5 * math.pi, 0, 0)]
    fx, fy, z_floor = bend[-1]

    # Straight back through the slot into the tray, an R bend right, along the floor, an R bend rearwards onto the jack's
    # line, and straight into the inner end of the jack body, easing up from the floor to the jack's height.
    jx, jy, jz = p.JACK_X, p.FOOT_D - p.JACK_WEB_T - p.JACK_BODY_L, p.JACK_Z
    ty = max(p.TURN_Y, fy)
    if jy < ty + 2 * R:
        raise ValueError(f"jack inner end Y {jy:.1f} leaves no room for two R{R:g} bends from Y {ty:.1f}")
    if jx - R < fx + R:
        raise ValueError(f"jack x {jx:.1f} is too close to the cable's line x {fx:.1f} for two R{R:g} bends")
    tail = _line((fx, fy, 0), (fx, ty, 0)) if ty - fy > 0.5 else [(fx, fy, 0)]
    tail += _arc(fx + R, ty, R, math.pi, math.pi / 2, 0, 0)[1:]
    tail += _line((fx + R, ty + R, 0), (jx - R, ty + R, 0))[1:]
    tail += _arc(jx - R, ty + 2 * R, R, -math.pi / 2, 0, 0, 0)[1:]
    tail += _line((jx, ty + 2 * R, 0), (jx, jy, 0))[1:]
    tl = [0.0]
    for i in range(1, len(tail)):
        tl.append(tl[-1] + math.dist(tail[i - 1], tail[i]))
    run = [(tx, tyy, z_floor + (jz - z_floor) * (1 - math.cos(math.pi * l / tl[-1])) / 2)
           for (tx, tyy, _), l in zip(tail, tl)]

    pts = bend + run[1:]
    vecs = [Vector(*q) for q in pts]
    length = sum((vecs[i + 1] - vecs[i]).length for i in range(len(vecs) - 1))
    return CablePath(vecs, length, _min_radius(vecs), len(bend) - 1, drop)


def _min_radius(v):
    """Smallest circumradius over point triples a few mm apart (ignores straight runs)."""
    best = math.inf
    k = 3
    for i in range(k, len(v) - k):
        a, b, c = v[i - k], v[i], v[i + k]
        ab, bc, ca = (b - a).length, (c - b).length, (a - c).length
        cross = (b - a).cross(c - a).length
        if cross < 1e-6:
            continue
        best = min(best, ab * bc * ca / (2 * cross))
    return best

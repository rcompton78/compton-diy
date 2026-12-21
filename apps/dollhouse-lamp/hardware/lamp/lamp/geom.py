"""Helpers: revolved outlines, smooth curves, and the swept wire path."""

import math

import numpy as np
from build123d import (Align, Box, Cylinder, Edge, Face, Plane, Polyline, Pos, Solid, Axis, Wire,
                       extrude, make_face, revolve)


def cyl(r, z0, z1):
    """A cylinder on the z axis."""
    return Pos(0, 0, z0) * Cylinder(r, z1 - z0, align=(Align.CENTER, Align.CENTER, Align.MIN))


def box(x0, x1, y0, y1, z0, z1):
    """A box by its limits."""
    return Pos((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2) * Box(x1 - x0, y1 - y0, z1 - z0)


def ground(solid):
    """Centre a part on the bed, sitting on z = 0."""
    b = solid.bounding_box()
    return Pos(-(b.min.X + b.max.X) / 2, -(b.min.Y + b.max.Y) / 2, -b.min.Z) * solid


def revolved(outline):
    """Revolve an (r, z) outline, closed to the axis at both ends."""
    pts = [outline[0]]
    for q in outline[1:]:
        if math.dist(q, pts[-1]) > 1e-4:
            pts.append(q)
    pts = [(0, pts[0][1])] + pts + [(0, pts[-1][1])]
    return revolve(make_face(Plane.XZ * Polyline(*pts, close=True)), Axis.Z, 360)


def smooth(ctrl, per=5):
    """Catmull-Rom curve through (r, z) control points."""
    c = np.array(ctrl, float)
    q = np.vstack([2 * c[0] - c[1], c, 2 * c[-1] - c[-2]])
    out = []
    for i in range(1, len(q) - 2):
        a, b, d, e = q[i - 1:i + 3]
        for t in np.linspace(0, 1, per, endpoint=False):
            out.append(tuple(0.5 * (2 * b + (d - a) * t + (2 * a - 5 * b + 4 * d - e) * t * t
                                    + (3 * b - a - 3 * d + e) * t ** 3)))
    return out + [tuple(c[-1])]


def slab(yz, width):
    """Extrude a (y, z) outline across x, centred on x = 0."""
    return extrude(make_face(Plane.YZ * Polyline(*yz, close=True)), width / 2, both=True)


def bend_arc(r, centre_y, centre_z, up, n=24):
    """Quarter arc from vertical (nearest the axis) to horizontal; up for the top bend, else the bottom one."""
    s = 1 if up else -1
    return [(centre_y - r * math.cos(a), centre_z + s * r * math.sin(a)) for a in np.linspace(0, math.pi / 2, n)]


def sweep_tube(start, heading, moves, radius, x=0.0, offset=0.0):
    """A tube in the x = `x` plane, following ('line', length) and ('turn', radius, degrees left) moves.

    `start` is (y, z) and `heading` is degrees from +y towards +z. `offset` shifts the tube to the
    left of the path, so several wires can run side by side round the same bends.
    """
    p, a = np.array(start, float), math.radians(heading)

    def left(ang):
        return np.array([-math.sin(ang), math.cos(ang)])

    def v(q):
        return (x, float(q[0]), float(q[1]))

    edges = []
    q0 = p + left(a) * offset
    tangent = (0, math.cos(a), math.sin(a))
    for m in moves:
        if m[0] == "line":
            p = p + m[1] * np.array([math.cos(a), math.sin(a)])
            q1 = p + left(a) * offset
            edges.append(Edge.make_line(v(q0), v(q1)))
        else:
            _, r, deg = m
            s = math.copysign(1, deg)
            centre = p + left(a) * r * s

            def on_arc(ang):
                return centre - left(ang) * (r - s * offset) * s

            b = a + math.radians(deg)
            q1 = on_arc(b)
            edges.append(Edge.make_three_point_arc(v(q0), v(on_arc((a + b) / 2)), v(q1)))
            p, a = centre - left(b) * r * s, b
        q0 = q1
    first = edges[0] @ 0
    profile = Face(Wire.make_circle(radius, Plane(origin=first, z_dir=tangent)))
    return Solid.sweep(profile, Wire(edges))

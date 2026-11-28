"""Landscape stand (COM-684). Picture frame (D-sym), printed face-up on its walls in wood-look PLA (COM-722).

The outer edge sits tight to the shell (FRAME_OUT outside it on the left and top) and the face
runs in over the whole black glass border to the picture, so only the picture shows, with a small
reveal. The right side matches the left face width, so the picture is centred across. The face and
side walls run down past the shell to felt on the desk, cut level, so the frame stands on the desk
in front of the foot; there's no bottom wall. The frame hangs on the back-plate (screws from behind
into inserts in wall bosses) and never touches the glass: felt on the back of the face stays
FELT_CLEAR off it.
"""

from build123d import Align, Cylinder, Part, Plane, Pos, Rectangle, extrude, loft

from . import params as p
from .frames import SCREEN_TO_WORLD, box, screen_box, screen_point
from .plate import frame_tab_spans


def _rect_at(x0, x1, y0, y1, z):
    return Plane.XY.offset(z) * Pos((x0 + x1) / 2, (y0 + y1) / 2) * Rectangle(x1 - x0, y1 - y0)


def build_frame() -> Part:
    """Frame in the screen frame (z = -depth behind the glass front; the face is at z > 0)."""
    (ox0, ox1), (_, oy1) = p.FRAME_X, p.FRAME_Y
    (px0, px1), (py0, py1) = p.OPEN_X, p.OPEN_Y
    z_back = p.FRAME_FACE_GAP                       # face rear surface (towards the glass)
    z_front = z_back + p.FRAME_FACE_T                # front surface at the outer edge
    z_inner = z_back + p.FRAME_FACE_T_INNER          # front surface at the opening
    rim = p.FRAME_RIM
    # The face and side walls run on down, then get cut level at the desk felt below.
    fy0 = -60.0
    # Screen y where the face's outer front edge meets the desk felt: the slope's bottom edge starts a rim above it.
    z0 = screen_point(0, 0, -z_front).Z
    y_desk = (p.DESK_FELT_T - z0) / p.C

    # Face: a slab at the outer-edge thickness, then a sloped cut from a FRAME_RIM flat round the outside down to
    # FRAME_FACE_T_INNER at the opening, on every side (COM-722).
    face = extrude(_rect_at(ox0, ox1, fy0, oy1, z_back), z_front - z_back)
    face -= extrude(_rect_at(px0, px1, py0, py1, z_back - 1), z_front - z_back + 2)
    slope = loft([_rect_at(px0, px1, py0, py1, z_inner),
                  _rect_at(ox0 + rim, ox1 - rim, y_desk + rim, oy1 - rim, z_front)])
    face -= slope + extrude(_rect_at(ox0 + rim, ox1 - rim, y_desk + rim, oy1 - rim, z_front), 1)

    # Side and top walls from the face back to the plate's back face; no bottom wall (COM-431).
    w = p.FRAME_WALL
    walls = extrude(_rect_at(ox0, ox1, fy0, oy1, -p.D_PLATE_BACK), p.D_PLATE_BACK + z_back)
    walls -= extrude(_rect_at(ox0 + w, ox1 - w, fy0 - 1, oy1 - w, -p.D_PLATE_BACK - 1), p.D_PLATE_BACK + z_back + 2)
    frame = face + walls

    # Bosses for the M3 × 4 inserts, tied to the side walls, face at the plate's front face.
    r = p.FRAME_BOSS_D / 2
    for _, _, xc in frame_tab_spans():
        wall_x = ox0 + w if xc < p.SHELL_W / 2 else ox1 - w
        for ty in p.TAB_Y:
            boss = Pos(xc, ty, -p.D_PLATE_FRONT) * Cylinder(r, p.FRAME_BOSS_L, align=(Align.CENTER, Align.CENTER, Align.MIN))
            web = screen_box(min(xc, wall_x), max(xc, wall_x), ty - r, ty + r,
                             p.D_PLATE_FRONT - p.FRAME_BOSS_L, p.D_PLATE_FRONT)
            frame += boss + web
            frame -= Pos(xc, ty, -p.D_PLATE_FRONT - 0.01) * Cylinder(
                p.INSERT_HOLE_D / 2, p.FRAME_INSERT_DEPTH, align=(Align.CENTER, Align.CENTER, Align.MIN))

    return frame & (SCREEN_TO_WORLD.inverse() * box(-50, 300, -100, 300, p.DESK_FELT_T, 400))


def frame_print_pose(frame: Part) -> Part:
    """Face up, standing on the walls' back edges (COM-722): the sloped face prints as a clean top surface; the face's
    back and the bosses need supports, all inside where they don't show."""
    bb = frame.bounding_box()
    return Pos(0, 0, -bb.min.Z) * frame

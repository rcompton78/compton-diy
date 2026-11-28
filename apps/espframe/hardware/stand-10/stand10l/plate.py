"""Landscape stand (COM-684). Back-plate: 3 mm plate filling the frame's back behind the rear box, integral risers on
the six M2.5 bosses, the dovetail groove spine right of the box, and a cable notch in the bottom-left corner (COM-722)."""

from build123d import Align, Cylinder, Pos, RectangleRounded, SlotOverall, extrude, Part

from . import params as p
from .frames import dovetail_prism, screen_box


def frame_tab_spans():
    """(x0, x1, boss centre x) for the left and right screw points, screen frame."""
    inner_l = p.FRAME_X[0] + p.FRAME_WALL
    inner_r = p.FRAME_X[1] - p.FRAME_WALL
    r = p.FRAME_BOSS_D / 2
    return ((inner_l + p.PLATE_EDGE_CLEAR, inner_l + p.FRAME_BOSS_D, inner_l + r),
            (inner_r - p.FRAME_BOSS_D, inner_r - p.PLATE_EDGE_CLEAR, inner_r - r))


def riser_stack(fit: bool = False) -> Part:
    """One riser, from the plate front face (z = 0) forward: RISER_H to the boss top, then a RISER_SEAT recess
    that drops over the boss, so the plate can't shift sideways on its screws. With fit, RISER_FIT_ADD longer:
    the printed length, from the fit test."""
    sd, sh = p.RISER_SEAT
    h = p.RISER_H + (p.RISER_FIT_ADD if fit else 0.0)
    riser = Cylinder(p.RISER_D / 2, h + sh, align=(Align.CENTER, Align.CENTER, Align.MIN))
    return riser - Pos(0, 0, h) * Cylinder(sd / 2, sh + 0.01, align=(Align.CENTER, Align.CENTER, Align.MIN))


def cable_notch():
    """(x1, y1) of the plate's bottom-left cable notch, open to the left and bottom edges (screen frame): every cable
    point within the plate's thickness (plus the cable radius), with CABLE_SLOT_CLEAR round it, and at least as wide
    as the foot's front slot."""
    from .cable import build_path
    from .frames import SCREEN_TO_WORLD
    r, c = p.CABLE_D / 2, p.CABLE_SLOT_CLEAR
    to_screen = SCREEN_TO_WORLD.inverse()
    path = build_path()
    local = [(to_screen * Pos(v)).position for v in path.points[: path.bend_end + 1]]
    pts = [q for q in local if p.D_PLATE_FRONT - r <= -q.Z <= p.D_PLATE_BACK + r]
    # As wide as the foot's front slot behind it at least, so the lead goes straight from the notch into the slot.
    from .foot import cable_slot_x
    if not pts:
        raise ValueError("cable path does not cross the plate: no points within its thickness")
    return max(max(q.X for q in pts) + r + c, cable_slot_x()[1]), max(q.Y for q in pts) + r + c


def notch_cut() -> Part:
    """The bottom-left cable notch's cut (screen frame), less a RISER_D collar round any hole it reaches, so the
    riser and its screw-head counterbore stay whole where the notch runs out to the foot slot's width."""
    x0, _, y0, _ = plate_outline()
    nx, ny = cable_notch()
    cut = screen_box(x0 - 1, nx, y0 - 1, ny, p.D_PLATE_FRONT - 1, p.D_PLATE_BACK + 1)
    for x, y in p.HOLES:
        cut -= Pos(x, y, -p.D_PLATE_BACK - 2) * Cylinder(
            p.RISER_D / 2, p.PLATE_T + 4, align=(Align.CENTER, Align.CENTER, Align.MIN))
    return cut


def plate_outline():
    """(x0, x1, y0, y1): the plate fills the frame's side and top walls, less PLATE_EDGE_CLEAR, and stops
    at PLATE_Y0 at the bottom (the frame has no bottom wall)."""
    c, w = p.PLATE_EDGE_CLEAR, p.FRAME_WALL
    return (p.FRAME_X[0] + w + c, p.FRAME_X[1] - w - c, p.PLATE_Y0, p.FRAME_Y[1] - w - c)


def build_plate(fit: bool = False) -> Part:
    """Back-plate in the screen frame (z = -depth behind the glass front)."""
    # Fills the frame out to its walls, so the back is closed with no gap round the plate.
    x0, x1, y0, y1 = plate_outline()
    outline = Pos((x0 + x1) / 2, (y0 + y1) / 2, -p.D_PLATE_BACK) * RectangleRounded(x1 - x0, y1 - y0, p.PLATE_R)
    plate = extrude(outline, p.PLATE_T)

    # Risers: from the plate front face forward over the rear box's depth, seated over the boss tops.
    for x, y in p.HOLES:
        plate += Pos(x, y, -p.D_PLATE_FRONT) * riser_stack(fit)

    # Spine: local thickening towards the panel that carries the dovetail groove.
    plate += screen_box(p.SPINE_X[0], p.SPINE_X[1], y0, p.SPINE_TOP_Y,
                        p.D_PLATE_FRONT - p.SPINE_T, p.D_PLATE_FRONT)

    # Screw holes over the picture frame's wall bosses (M3 × 8 + washer into an M3 × 4 insert).
    for _, _, xc in frame_tab_spans():
        for ty in p.TAB_Y:
            plate -= Pos(xc, ty, -p.D_PLATE_BACK - 1) * Cylinder(
                p.M3_CLEAR_D / 2, p.PLATE_T + 2, align=(Align.CENTER, Align.CENTER, Align.MIN))

    # M2.5 clearance holes through riser and plate, each counterbored from the back so its button head sits below it.
    cd, ch = p.SCREW_HEAD_CB
    for x, y in p.HOLES:
        plate -= Pos(x, y, -p.D_PLATE_BACK - 1) * Cylinder(
            p.M25_CLEAR_D / 2, p.PLATE_T + p.RISER_H + (p.RISER_FIT_ADD if fit else 0.0) + p.RISER_SEAT[1] + 2, align=(Align.CENTER, Align.CENTER, Align.MIN))
        plate -= Pos(x, y, -p.D_PLATE_BACK - 1) * Cylinder(cd / 2, ch + 1, align=(Align.CENTER, Align.CENTER, Align.MIN))

    # Dovetail groove, open at the bottom edge so the plate slides down onto the rail.
    # The prism starts 0.5 behind the back face (extrapolating the flank) so the cut is clean.
    taper = (p.DOVE_FLOOR_W - p.DOVE_MOUTH_W) / p.DOVE_DEPTH
    plate -= dovetail_prism(p.DOVE_X, p.DOVE_MOUTH_W - 0.5 * taper, p.DOVE_FLOOR_W,
                            p.D_PLATE_BACK + 0.5, p.D_PLATE_BACK - p.DOVE_DEPTH,
                            -1.0, p.DOVE_GROOVE_L)

    # Vent slots.
    sl, sw = p.VENT_SLOT
    for vx in p.VENT_XS:
        for vy in p.VENT_ROWS_Y:
            plate -= Pos(vx, vy, -p.D_PLATE_BACK - 1) * extrude(SlotOverall(sl, sw), p.PLATE_T + 2)

    # Cable notch in the bottom-left corner, open to the left and bottom edges: the lead comes down the left wall
    # between the shell and the plate, and its floor bend turns it rearwards through the plate here, into the foot's
    # front slot. Open to the edges so the plate goes on over the plugged-in lead.
    plate -= notch_cut()

    # Optional foot-lock: M3 × 4 insert pressed in from the groove floor, through the spine.
    floor_d = p.D_PLATE_BACK - p.DOVE_DEPTH
    plate -= Pos(p.DOVE_X, p.LOCK_Y, -floor_d - 0.01) * Cylinder(
        p.INSERT_HOLE_D / 2, floor_d - (p.D_PLATE_FRONT - p.SPINE_T) + 0.5,
        align=(Align.CENTER, Align.CENTER, Align.MIN))
    return plate


def plate_print_pose(plate: Part) -> Part:
    """Back face on the bed: risers, spine and groove undercut all print without supports."""
    return Pos(0, 0, p.D_PLATE_BACK) * plate

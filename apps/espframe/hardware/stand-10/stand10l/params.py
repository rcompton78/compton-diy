"""Every dimension of the 10" espframe landscape desk stand (COM-684), in millimetres.

The board, the fits and the hardware are the portrait stand's (COM-396): every MEASURED and SOURCED value comes from
stand10.params unchanged, and only the board's pose and this stand's DESIGN choices are set here. Tags as there:
MEASURED, SOURCED, DESIGN, EST.

Pose: the portrait board turned 90° clockwise seen from the front. The USB-C end of the rear box is on the left, the
LCD-FPC end on the right, and the C6 antenna window in the top-right corner, away from the desk and the foot. A portrait
point (px, py) lands at (py, portrait SHELL_W − px).

Coordinate frames, as the portrait stand's:

* Screen frame (plate and frame): x = across the shell, left to right seen from the front, from its left edge; y = up
  from its bottom edge; z = -depth, so the glass front is z = 0.
* World frame (foot): X = across, Y = horizontal depth from the glass's bottom-front edge towards the rear, Z = up.

What changes from the portrait stand: the straight plug now points sideways (−x) out of the port, so the cable bends
down off it and runs down the left wall inside the frame, between the shell's back and the plate (COM-722). At the
bottom an R18 bend turns it rearwards through a notch in the plate's bottom-left corner and into an open-topped slot
in the foot's front zone, and it runs along the tray floor to the jack in the middle of the rear wall. The foot sits
wholly behind the plate (no shelf or tunnel), and the dovetail moves to the right of the rear box, below the antenna
corner.
"""

# ruff: noqa: F401,F403,F405
from stand10 import params as P
from stand10.params import *  # every MEASURED / SOURCED value and the shared DESIGN fits

# Portrait-only names that would be wrong here: removed so nothing picks them up by accident.
del PORT_X, USBC_X, PORT_MOUTH_Y, PLATE_NOTCH, VENT_PITCH_X, VENT_COLS, TAB_Y, SHELF_FACE_GAP, SHELF_PLATE_GAP
del SHELF_WALL_GAP, SHELF_TUNNEL_SKIN, SLOT_W, TUNNEL_W, SLOT_T, COIL_Y


def rot(pt):
    """Portrait screen-frame point to the landscape pose (90° clockwise seen from the front)."""
    return (pt[1], P.SHELL_W - pt[0])


# --- 10" board, landscape ------------------------------------------------------------------------
SHELL_W, SHELL_H = P.SHELL_H, P.SHELL_W           # 242.8 across, 158.7 up
HOLES = [rot(h) for h in P.HOLES]                 # x 15 / 137.8 / 227.8, y 15 / 143.7
NYLON_HOLE = rot(P.NYLON_HOLE)                    # (227.8, 143.7): in the antenna window, as in portrait
BOX_W, BOX_H = P.BOX_H, P.BOX_W                   # 138 across, 90 up
BOX_X = P.BOX_Y                                   # 54–192: the USB-C end face (port mouths) 54 in from the left
BOX_Y = (SHELL_H - P.BOX_X[1], SHELL_H - P.BOX_X[0])
FPC_W, FPC_H = P.FPC_H, P.FPC_W                   # preview only: now at the right end
AA_W, AA_H = P.AA_H, P.AA_W
AA_X = ((SHELL_W - AA_W) / 2, (SHELL_W + AA_W) / 2)
AA_Y = ((SHELL_H - AA_H) / 2, (SHELL_H + AA_H) / 2)
ANTENNA_C = rot(P.ANTENNA_C)                      # (219.8, 135.7)
ANTENNA_SIZE = (P.ANTENNA_SIZE[1], P.ANTENNA_SIZE[0])
ANTENNA_X = (ANTENNA_C[0] - ANTENNA_SIZE[0] / 2, ANTENNA_C[0] + ANTENNA_SIZE[0] / 2)
ANTENNA_Y = (ANTENNA_C[1] - ANTENNA_SIZE[1] / 2, ANTENNA_C[1] + ANTENNA_SIZE[1] / 2)

# USB_UART port: mouth in the box's left end face, facing −x; the straight plug sticks out leftwards.
PORT_MOUTH_X = BOX_X[0]                           # 54
PORT_Y = SHELL_H - P.PORT_X                       # 58.7 up from the shell bottom
# PORT_DEPTH (11.8) is the portrait's.

CABLE_D = 6.0                                     # MEASURED (COM-722): the real lead (the portrait's 4.5 is an EST)
BEND_R = 18.0                                     # DESIGN (COM-722): kept at the portrait's R18, 3× the measured
                                                  #   lead, not 4× (R24): R24 would push the wall run into the frame
                                                  #   wall (CABLE_X ≈ 2.5, 0.2 mm off it). The lead is a soft one; the
                                                  #   test print settles it. The bend off the plug is R22.5

# --- Cable path (COM-722): plug -> R bend down -> along the left wall inside the frame -> R bend rearwards under the
# plate's bottom-left corner -> slot in the foot's front zone -> tray floor -> R bend right -> R bend rearwards -> jack.
PLUG_END_X = PORT_MOUTH_X - PLUG_OUT              # 26.5: the plug's cable end
CABLE_X = 4.0                                     # DESIGN: the cable's line down the left wall, between the shell's
                                                  #   back and the plate: 4.7 in from the frame's inner wall, outside the
                                                  #   bottom-left riser (x 15, Ø11) and under the frame's M3 bosses
WALL_BEND_R = PLUG_END_X - CABLE_X                # 22.5: the bend down off the plug (≥ BEND_R)
CABLE_SLOT_CLEAR = 1.5                            # DESIGN: plate notch edges off the cable
CABLE_SLOT_W = PLUG_W + 2 * 1.0                   # DESIGN: the foot's front slot, 14.5: wide enough that the lead's
                                                  #   USB-C plug end goes through it flat, 1 mm a side
TURN_Y = 55.0                                     # DESIGN: world Y where the tray run turns right: far enough behind the
                                                  #   tray's front wall (47) that the bend's inside clears the slot's corner
JACK_Z = FLOOR + 1.0 + JACK_FLANGE_H / 2

# --- Back-plate --------------------------------------------------------------------------------------------------------
PLATE_Y0 = 2.5                                    # DESIGN: lower than portrait (no shelf under it); lowest corner ~2 mm
                                                  #   off the desk
VENT_XS = tuple(SHELL_W / 2 + (i - 2) * 25.0 for i in range(5))   # DESIGN: five slots, centred, clear of the risers
VENT_ROWS_Y = (31.5, 129.0, 136.0)                # DESIGN: one low row (air in) and two above the rear box (heat rises
                                                  #   out). The low row has to stay above the foot's deck, which would
                                                  #   seal it (the air behind a slot runs down the 15° lean), and below
                                                  #   the rear box's bottom edge (y 34.35), where it would only open
                                                  #   onto the 2 mm gap behind the box: room for one row only
MIN_VENT_CLEAR = 5.0                              # DESIGN: check limit, free air behind every vent slot before the foot

# Dovetail: right of the rear box (x ≥ 197, box ≤ 192) and left of the bottom-right riser (x ≤ 222.3); the box spans
# the middle, so the spine can't sit centred below it.
DOVE_X = 209.0                                    # DESIGN
SPINE_X = (DOVE_X - SPINE_W / 2, DOVE_X + SPINE_W / 2)

# --- Foot ----------------------------------------------------------------------------------------------------------------
FOOT_D = 132.0                                    # DESIGN: glass bottom-front edge to the rear wall (kept from COM-684)
FRONT_ZONE_D = 47.0                               # DESIGN (portrait): tray front wall, just behind the dovetail post
LID_DETENT_N = 3                                  # DESIGN: a longer lid

# --- Picture frame ---------------------------------------------------------------------------------------------------
OPEN_X = (AA_X[0] - REVEAL, AA_X[1] + REVEAL)
OPEN_Y = (AA_Y[0] - REVEAL, AA_Y[1] + REVEAL)
FACE_L = OPEN_X[0] + FRAME_OUT
FRAME_X = (-FRAME_OUT, OPEN_X[1] + FACE_L)
FRAME_Y = (-FRAME_OUT, SHELL_H + FRAME_OUT)
SCREEN_Z0 = SHELL_Z
# DESIGN (COM-722): the face slopes down from its outer edge to the picture, like a bought photo frame, at the same
# border widths. FRAME_FACE_T is its thickness at the outer edge (a FRAME_RIM wide flat round the outside, for a crisp
# edge), FRAME_FACE_T_INNER at the opening. The portrait's opening bevel and outer chamfer go.
FRAME_FACE_T = 6.0
FRAME_FACE_T_INNER = 2.0
FRAME_RIM = 1.0
# Frame-to-plate M3s in the side walls: the right wall's upper one stays ANTENNA_KEEP off the window (y ≤ 111.7). On
# the left the cable runs under them, between the shell's back and the bosses' ends (COM-722).
TAB_Y = (30.0, 105.0)                             # DESIGN

# DESIGN (COM-722): the rear jack in the middle of the rear wall, on the frame's (and so the foot's) centre line. The
# floor run turns rearwards into it in one R bend.
JACK_X = sum(FRAME_X) / 2

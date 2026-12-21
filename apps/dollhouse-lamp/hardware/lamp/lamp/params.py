"""Every dimension of the dollhouse lamp, in mm (angles in degrees).

Axes: z up from the table, +y towards the back of the lamp (the side the wires leave from), x left
to right. The pole splits on the x = 0 plane, which is also the plane the wires bend in.

Tags: CARD (given by COM-897), DESIGN (chosen here), NOMINAL (a bought part's catalogue size:
measure yours, and change it here if it differs).
"""

# --- Bought parts -----------------------------------------------------------------------------
WASHER_OD = 24.0          # NOMINAL M12 steel washer
WASHER_ID = 13.0          # NOMINAL
WASHER_T = 2.5            # NOMINAL
WIRE_D = 0.8              # NOMINAL 30 AWG silicone wire, over the insulation; three of them
STRIP_W = 10.0            # NOMINAL SK6812 RGBWW strip, 60 LEDs/m
STRIP_T = 0.3             # NOMINAL
LED_SIZE = 5.0            # NOMINAL 5050 package
LED_H = 1.6               # NOMINAL
LED_COUNT = 4             # CARD
LED_PITCH = 1000 / 60     # NOMINAL

# --- Wire path --------------------------------------------------------------------------------
CHANNEL_D = 3.0           # CARD
BEND_R = 8.0              # DESIGN wire centreline radius at both ends of the pole
PAD_BEND_R = 3.0          # DESIGN single wires looping down to the strip's pads
BEND_LOW_Z = 12.0         # DESIGN where the bottom bend starts
BEND_TOP_Z = 107.5        # DESIGN where the top bend starts

# --- Base -------------------------------------------------------------------------------------
BASE_D = 30.0             # DESIGN (the card's 25 tipped too easily with a wire out the side)
BASE_H = 12.8
BASE_RIM_H = 6.3          # leaves 0.8 over the wire slot at the rim
COLLAR_R = 4.7            # round the pole, at the base's top
WASHER_CLEAR = 0.3        # per side, and 0.6 in depth
WASHER_DEPTH_CLEAR = 0.6
BOSS_CLEAR = 0.4          # the boss that fills the washer's hole, per side

# --- Wire clip (printed; goes in the washer's pocket instead of the washer) ---------------------
CLIP_Z0 = 0.2             # sits just inside the pocket
CLIP_T = 2.5
CLIP_CLEAR = 0.3          # per side, to the pocket wall and the boss
CLIP_TONGUE_CLEAR = 0.2   # per side, in the wire slot
CLIP_TONGUE_END = 14.2    # short of the base's edge, to leave a gap to pry it out by
CLIP_BUMP = 0.5           # proud of the clip, so 0.2 past the pocket wall per side
CLIP_BUMP_Z = 1.55        # middle of the bumps and of the groove they click into
CLIP_GROOVE = 0.35        # deep, in the pocket wall
CLIP_ARM_T = 1.0          # springy strip behind each bump
CLIP_ARM_DEG = 60.0
CLIP_ANGLES = (0.0, 180.0, 270.0)   # the tongue is at 90

# --- Pole -------------------------------------------------------------------------------------
POLE_D = 6.0              # CARD
POLE_Z0 = 3.0
POLE_Z1 = 111.0
POLE_FIT = 0.1            # per side, in the base and post sockets
RING_FIT = 0.1            # per side

# Slip-on rings: (z, radius, height) of each bead. The middle ring's beads overlap into one part.
RING_BOTTOM = ((14.2, 4.3, 2.6),)
RING_MIDDLE = ((50.4, 4.0, 2.2), (53.0, 4.8, 3.6), (55.6, 4.0, 2.2))
RING_TOP = ((101.6, 4.3, 2.6),)
RING_ROOT_R = 3.6         # outline radius at a bead's ends
RING_FLAT = 0.43          # each end is cut flat at this fraction of the bead height, for a first layer

# --- LED post ---------------------------------------------------------------------------------
POST_R = 10.6             # CARD about 21 across, so four LEDs go round once
POST_Z0 = 103.0
POST_Z1 = 119.0
STRIP_Z0 = 103.5          # leaves the strip's top below where the wires come out
STUB_R = 2.5
PIN_R = 1.5
PIN_H = 2.5               # above the shade's hub
PIN_FIT = 0.15            # per side, in the hub
FINIAL_FIT = 0.1          # per side

# --- Shade ------------------------------------------------------------------------------------
SHADE_Z0 = 101.0
SHADE_Z1 = 129.0
SHADE_R0 = 20.0           # CARD 35-40 wide
SHADE_R1 = 13.0
SHADE_WALL = 0.8          # two 0.4 perimeters
TRIM = 0.4                # the band at each edge stands this far proud, and 1.2 high
TRIM_H = 1.2
HUB_R = 3.2
HUB_H = 2.0
SPOKE_W = 1.4
SPOKE_H = 1.2

# --- Finial (ball) ----------------------------------------------------------------------------
FINIAL_FOOT_R = 2.9
FINIAL_BALL_R = 2.8

# --- Test pieces ------------------------------------------------------------------------------
COUPON_POLE_L = 30.0      # CARD
COUPON_BASE_W = 16.0

# --- Limits the checks hold -------------------------------------------------------------------
MIN_BEND_R = 8.0
MIN_PAD_BEND_R = 3.0
MIN_WALL = 1.5
MIN_THIN_WALL = 0.8       # shade, and the roof of the wire slot at the rim
MIN_TRIM_WALL = 0.6       # rings and finial, which carry nothing
MAX_CLIP_STRAIN = 3.5     # %, for PLA bent once or twice
MIN_LED_GAP = 2.0         # LED face to shade
MIN_TIP_DEG = 14.0        # with the steel washer
MIN_TIP_CLIP_DEG = 11.0   # with the printed clip, which weighs little: stick the base down
MIN_FOOT = 10.0           # mm² on the bed
HEIGHT = (125.0, 140.0)   # CARD
SHADE_WIDTH = (35.0, 40.0)   # CARD, without the trim
BED = (256.0, 256.0, 256.0)
PLA = 1.24e-3             # g/mm³
STEEL = 7.85e-3
ELECTRONICS_G = 1.2       # rough: strip, LEDs and the wire inside the lamp

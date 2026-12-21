"""Test pieces to print before the lamp, cut from the real parts so they can't drift from them."""

from . import params as p
from .geom import box, ground
from .parts import lay_half, pole_halves


def coupon_parts(parts):
    """In the lamp's position: the pole's bottom 30 mm in two halves, and a slice through the base."""
    end = box(-20, 20, -20, 20, p.POLE_Z0, p.POLE_Z0 + p.COUPON_POLE_L)
    left, right = pole_halves(parts["pole"])
    w = p.COUPON_BASE_W / 2
    return left & end, right & end, parts["base"] & box(-w, w, -50, 50, -1, 50)


def build_coupons(parts):
    """{name: solid} for the test pieces, as they sit on the bed."""
    left, right, base = coupon_parts(parts)
    return {"coupon-1-pole-left": lay_half(left, True), "coupon-1-pole-right": lay_half(right, False),
            "coupon-2-base-slice": ground(base)}

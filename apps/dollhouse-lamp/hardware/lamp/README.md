# Dollhouse lamp

A 3D-printable 1:12 standing lamp, about 135 mm tall, lit by four SK6812 RGBWW LEDs (COM-897). The wires run down inside the pole and leave through a slot in the back of the base, with no sharp bends. It's a parametric Python model built with [build123d](https://github.com/gumyr/build123d), on the same pattern as the other print projects (e.g. the [basement lights wall mount](../../../basement-lights-dashboard/hardware/wall-mount/README.md)).

Only the lamp is here so far. The controller box gets sized to the finished wiring, and the WLED settings get exported once the board is set up.

| | |
|---|---|
| ![The lamp from behind](docs/back.png) | ![Every piece as it prints](docs/print-plate.png) |
| ![Base cut in half](docs/section-base.png) | ![Top cut in half](docs/section-top.png) |
| ![Pieces turned over](docs/turned-over.png) | ![Test pieces](docs/coupons.png) |

## How it works

- **Base.** 30 mm across, 12.8 mm tall. A pocket underneath takes either a steel washer, whose weight keeps the lamp upright, or the printed wire clip. A 3 mm slot runs from the pole out to the back edge, open underneath, so the wires go in from below and the washer or clip then goes over them. The washer leaves the last 3 mm at the rim open; the clip covers almost all of it.
- **Wire clip.** Use it if you have no washer. Three springy bumps click into a groove in the pocket, and a tongue fills the wire slot, stopping just short of the back edge so you can pry the clip out there. It adds almost no weight, so the lamp is easier to knock over: stick the base down with museum putty.
- **Pole.** 6 mm outside with a 3 mm channel, in two halves split front to back. The wires curve out along the split at both ends, so **one seam always faces the back**. The slip-on rings help hide it.
- **Wire bends.** 8 mm radius at both ends of the pole. Above the LED strip, each thin wire makes a 3 mm loop down to the strip's solder pads.
- **LED post.** 21.2 mm across, so four LEDs at 60 per metre go round it once. A slot down the back lets it slide on over the wires, and the strip then covers the slot. A stub on top carries the shade.
- **Shade.** Three spokes and a hub drop over the stub's pin, and the finial sits on top. Pull the finial off and the shade lifts straight up.

## Download the print files

Every merge to `master` that changes the lamp attaches `dollhouse-lamp-<version>.tar.gz` to that build's [GitHub release](https://github.com/rcompton78/compton-diy/releases). It holds the 3MF/STL/STEP files, `checks.txt`, this README and the pictures.

## Building

```bash
pnpm nx run dollhouse-lamp:cad
```

This creates or refreshes a local Python venv, writes `out/dollhouse-lamp-*.{stl,3mf,step}` in their print poses (gitignored), runs the checks below, and renders `docs/*.png` (committed). It exits non-zero if any check fails. `pnpm nx run dollhouse-lamp:release` also packs the tarball into `dist/dollhouse-lamp/`.

Every dimension is a named constant in [`lamp/params.py`](lamp/params.py). **Values tagged `NOMINAL` are catalogue sizes of bought parts.** Measure yours, the washer above all, and change them there if they differ.

## Parts

| Qty | Part |
|---|---|
| 1 | M12 steel washer, 24 mm outside, 13 mm hole, 2.5 mm thick, or the printed wire clip and some museum putty |
| 1 | Piece of SK6812 RGBWW strip, four LEDs long, 60/m, 10 mm wide |
| 3 | 30 AWG silicone wires, one colour each |
| 1 | 330 Ω resistor, at the controller |
|  | Solder, and glue for the pole |
| 1 | 3-pin JST-SM plug |

## Print the test pieces first

0.4 mm nozzle, 0.12 mm layers, no supports.

| Piece | What to check |
|---|---|
| `coupon-1-pole-left` and `-right` | The bottom 30 mm of the pole. Do three real wires lie in the channel and curve out at the end without being pinched? Do the halves line up when held together? |
| `coupon-2-base-slice` | A slice through the base. Does the pole piece push in snugly? Do the wires drop through and swing back into the slot? Does the washer sit inside the pocket at the two curved ends? It sticks out at the cut sides. |

If something is tight or loose, the values to change are `CHANNEL_D`, `POLE_FIT` and `WASHER_CLEAR`.

## Print the lamp

Every file is already turned the right way up. Print them as exported, at 0.12 mm layers with no supports.

| Piece | Colour | Notes |
|---|---|---|
| `base` | Any | 100% infill, for weight. The ceiling over the washer pocket and the slot are short bridges. |
| `wire-clip` | Any | Only if you have no washer. Print as exported. |
| `pole-left`, `pole-right` | Any | Flat side down, so the layers run along the pole. Use a brim. |
| `ring-bottom`, `ring-middle`, `ring-top` | Any | Tiny: print slowly, with a brim. |
| `led-post` | White | 10-15% infill, to keep weight off the top. |
| `shade` | White | Upside down, spokes on the bed. Its walls are two lines thick. |
| `finial` | Any | Print slowly, with a brim. |

## Wiring

- Three wires to the LEDs: 5V, data and ground. The data wire has a 330 Ω resistor at the controller end.
- Keep the wire from the controller to the first LED short, ideally under 1-2 ft.
- Set WLED's current limit before connecting anything. COM-897 says 500 mA; the final value is still being settled on the bench.
- Run the lamp at about 30-40% brightness, so the shade stays cool.

## Assembly

Test the LEDs at each step: once the pole is glued, the wires are sealed in.

1. Solder the three wires to the strip's input end and test it. Don't stick the strip down yet.
2. Lay the wires in one pole half, with the end that has the **longer** open slot at the bottom, and leave about 20 mm of wire between the pole's top and the strip. Glue the other half on without getting glue in the channel. Let it dry.
3. Pull the wires straight out of the pole's bottom end, then slide the top, middle and bottom rings on over them.
4. Slide the LED post down over the top of the pole, with its slot over the wires. There's nothing to thread: they come out of the top of the slot.
5. Stick the strip round the post with its joint at the back, over the slot. That closes the slot.
6. Feed the wires down through the base and push the pole in, with its slot facing the base's slot.
7. Turn the lamp over, swing the wires into the slot, and fit the washer over them with a dab of glue, or press the wire clip in, tongue in the slot, until it clicks. Don't glue the wires.
8. Fit the plug last: it doesn't go through the base.
9. Put on the shade, then the finial. Don't glue either one.

Stand the lamp with the slot towards the wall, and leave some slack in the wire so it can't pull the lamp over.

## Checks

`pnpm nx run dollhouse-lamp:cad` writes this table from `lamp/checks.py` on every build, and the same lines to `out/checks.txt`.

<!-- checks:start (written by lamp.build; edit checks.py, not this table) -->
| Check | Result |
|---|---|
| Every part is one solid and sits flat on the P1S bed | base 30.0 × 30.0 × 12.8 (318 mm² on the bed); wire-clip 25.0 × 26.7 × 2.5 (323 mm² on the bed); pole-left 108.0 × 6.0 × 3.0 (312 mm² on the bed); pole-right 108.0 × 6.0 × 3.0 (312 mm² on the bed); ring-bottom 8.6 × 8.6 × 2.2 (17 mm² on the bed); ring-middle 9.6 × 9.6 × 7.1 (14 mm² on the bed); ring-top 8.6 × 8.6 × 2.2 (17 mm² on the bed); led-post 21.2 × 21.2 × 28.5 (300 mm² on the bed); shade 40.8 × 40.8 × 28.0 (158 mm² on the bed); finial 5.8 × 5.8 × 6.3 (18 mm² on the bed); coupon-1-pole-left 30.0 × 6.0 × 3.0 (81 mm² on the bed); coupon-1-pole-right 30.0 × 6.0 × 3.0 (81 mm² on the bed); coupon-2-base-slice 16.0 × 30.0 × 12.8 (179 mm² on the bed) |
| Nothing overlaps | base, pole, rings, post, shade, finial, washer, strip and LEDs all clear each other |
| Wires clear every part | three Ø0.8 wires run from the LED pads to behind the base without touching anything |
| No sharp wire bends | centreline radius 8.0 mm at both ends of the pole (need ≥ 8), the printed wall inside each bend 6.5; 3.0 where single wires loop to the pads (need ≥ 3) |
| Wires fit from below | a 1.8 mm square bundle drops straight through the base, and the slot is open underneath all the way to the back edge (blocked 0.000 mm³); the washer then covers the slot out to 12 mm, leaving the last 3 mm at the rim open |
| Wire clip snaps in under the wires | seated, it touches nothing (overlap 0.000 mm³); its bumps squeeze 0.2 mm per side on the way in, stretching the arms an estimated 1.7-3.2% (need ≤ 3.5); its tongue fills the slot to within 0.8 mm of the back edge |
| Post slides down over the wires | checked every 2 mm of a 20 mm drop onto the pole, with the wires already in it (overlap 0.000 mm³) |
| Shade lifts straight off | checked every 4 mm of a 40 mm lift (overlap 0.000 mm³); LEDs at least 3.8 mm from the shade (need ≥ 2) |
| Four LEDs go round once | 66.7 mm of strip on a 66.6 mm circumference; the wires come out 0.5 mm above it |
| Wall thickness | over the washer 5.2, round it 2.4, pole 1.5, collar 1.6, over the post's slot 2.0 (need ≥ 1.5); shade 0.8, over the wire slot at the rim 0.83 (need ≥ 0.8); rings and finial 0.68 (need ≥ 0.6) |
| Pole seats about 8 mm at each end | 9.8 mm in the base, 8.0 mm in the post, 0.1 mm clearance per side |
| Stands by itself with the washer | tips past 15.2° (need ≥ 14): 26 g, 6.3 g of it the washer, centre of mass 55 mm up; a pull on the wire isn't counted |
| Stands with the wire clip instead | tips past 12.3° (need ≥ 11): 21 g, centre of mass 69 mm up; easier to knock over, so stick the base down |
| Size | 135.3 mm tall (card: 125-140), base 30, shade 40 (card: 35-40), 40.8 with its trim |
<!-- checks:end -->

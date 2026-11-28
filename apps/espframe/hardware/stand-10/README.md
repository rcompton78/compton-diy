# Espframe 10" desk stands: portrait and landscape

There are two stands here, from one model: the portrait stand described first, and a **landscape stand** (COM-684) built from the same board measurements and fits, described in [Landscape stand](#landscape-stand-com-684) below.

A 3D-printable portrait desk stand for the 10" espframe (Guition ESP32-P4 JC8012P4A1, 800 × 1280, about 550 g), with a wood-look picture frame round the screen. It follows the 7" stand in [`../stand`](../stand/README.md) (COM-363 and its follow-ups) and reuses its measured fits, cable and jack. It's a parametric Python model built with [build123d](https://github.com/gumyr/build123d): one command rebuilds every print file, the preview images and a set of fit and stability checks (COM-396). Background notes and sources are in [docs/background.md](docs/background.md).

| | |
|---|---|
| ![Front](docs/assembly-front.png) | ![Front three-quarter](docs/assembly-front-34.png) |
| ![Side](docs/side.png) | ![Rear three-quarter](docs/assembly-rear.png) |
| ![Rear, plate sheet hidden](docs/assembly-rear-open.png) | ![Foot plan section](docs/foot-plan.png) |

Overall 164 W × 127 D × 245 H mm. The screen leans back 15° and pushing it back at the centre takes 4.99 N to tip it (target 4.5).

## How it works

- **On the desk.** There's one variant, like the 7"'s on-desk one (COM-442): the frame stands on felt on the desk, and the foot behind it holds the lean through a dovetail. The shell's bottom edge sits 7 mm off the desk, as low as the straight plug's R18 bend allows (1.7 mm to spare).
- **Picture frame (wood-look PLA).** The outer edge sits tight to the shell (2.7 mm outside it), and the face runs in over the whole black glass border to the picture, so only the picture shows, with a 0.75 mm reveal. Faces are 13.6 mm at the sides and 15.1 at the top; at the bottom the face runs down to the desk, a 20 mm border.
  - It's 164.1 × 253.1 mm printed face-down, within the P1S's 256 bed by 2.9 mm. A lower screen would need a shorter plug; a higher one would make the frame too tall to print in one piece.
  - It hangs on the back-plate: four M3 × 8 screws from behind, through the plate's edges, into inserts in bosses on its side walls. There's no bottom wall (as the 7", COM-431). It never touches the glass: as printed (see As-built fit below) the face's rear stays 0.25 mm off it, with no face felt.
- **Back-plate (3 mm PETG), closed, behind the rear box.** Six printed risers (Ø11, 14.95 mm from the plate to the boss tops: the nominal 12.7 plus the 2.25 mm fit correction) stand on the board's six bosses (short black standoffs with brass M2.5 inserts) and carry the plate 2 mm behind the rear box. Each riser's skirt has a Ø7.9 × 3 mm recess that sleeves 3 of the boss's 4.5 mm, so the plate can't slide on its screws; the skirt stops 1.5 mm off the flat back, so the riser always seats on the boss top. Each screw hole is counterbored Ø5.6 × 5.75 mm from the back, so the M2.5 × 16 button heads sit about 4.25 mm below it in the model (2.5 measured on the printed plate), and a printed plug covers each one: a short Ø5.3 core with four crush ribs that squash into the counterbore (COM-496: the first plain plugs were loose and too long to sit flush). Vent slots run in two rows low and two near the top.
- **Foot (PETG).** The plate's dovetail groove (in a spine left of the USB-C bank) slides down onto a rail on the foot's post. The cable drops through a notch in the plate's bottom edge and a slot in the shelf between the frame's side walls, runs through a tunnel into the tray, lies as one loose coil, and ends at the Poyiccot panel jack in the rear wall. The tray has a click-in lid, as on the 7".
- **Power and data.** The same Poyiccot USB 3.1 straight panel-mount extension (30 cm) as the 7". Its plug goes into the board's **USB_UART** port (the USB-C beside the white TX/RX/GND header), so any USB-C charger powers it and you can flash or read logs through the stand.
- **Antenna.** The C6's antenna window is near the top-left corner seen from the front (centre 23 mm from the top and from that edge). Only PETG covers it: the screw nearest it is nylon, and every other screw and insert stays at least 15 mm away (checked).
- **Orientation.** The ribbon-cable end goes up and the USB-C end down, by the foot. Pick the matching portrait rotation in the espframe settings (COM-362).

## Measured on the board

| Value | Measured | Was (drawing or estimate) |
|---|---|---|
| Mounting holes | 15 from each edge, middle row 105 from the top | same |
| Brass insert depth | 4.4 | — |
| Body, glass front to flat back | 8.2 | 7.0 |
| Glass | flush with the shell rim | — |
| Rear box | 90 × 138, 15.2 proud of the back, centred | 93.5 × 138.35 × 15.51 |
| Box end face (USB-C mouths) | 54 above the shell bottom | 45–53 |
| USB_UART port | centre 100.0 across from the left seen from the front; 3.6 off the back | photo estimate |
| Bezels | about 12 at the sides, 13 top and bottom (the listed 135.36 × 216.58 picture, centred) | 12.9 / 10.6 / 11.7 / 14.6 scaled |
| Antenna window | centre 23 from the top and 23 from the left seen from the front (size estimated 18 × 25) | — |

Still estimated: the plug and cable (the 7"'s listing values: 27.5 mm out of the port, 12.5 × 6.5, Ø4.5, R18), the antenna window's size, and the printed parts' weights (`PRINT_FILL`, `FRAME_FILL`).

## Download the print files

Every merge to `master` that changes the stand attaches `espframe-stand-10-<version>.tar.gz` to that build's [GitHub release](https://github.com/rcompton78/compton-diy/releases). It holds the 3MF/STL/STEP files for every part of both stands (the landscape ones are `espframe-10in-landscape-stand-*`), `checks.txt` and `checks-landscape.txt`, this README and the renders. CI only publishes it when every check passes.

## Building

```bash
pnpm nx run espframe-stand-10:cad
```

This creates (or refreshes) a local Python venv (`setup.sh`, Python 3.10–3.13, pinned `requirements.txt`) and runs `python -m stand10.build` and then `python -m stand10l.build` (the landscape stand, which writes `checks-landscape.txt` and `docs/landscape-*.png`). The portrait build:
- builds every part and writes `out/espframe-10in-stand-<part>.{stl,3mf,step}` (`out/` is gitignored);
- runs the checks below, writes `out/checks.txt`, and exits non-zero if any fails;
- renders the preview PNGs into `docs/`.

`pnpm nx run espframe-stand-10:release` runs `cad` and packs the tarball into `dist/espframe-stand-10/` (`scripts/pack-hardware-release.sh`, which refuses to pack on a `FAIL` in any `checks*.txt`). On merge to `master`, `.github/workflows/release.yml` runs it on the self-hosted runner, with the venv cached outside the checkout.

Every dimension is a named constant in [`stand10/params.py`](stand10/params.py), tagged `MEASURED`, `SOURCED`, `DESIGN` or `EST`.

## Checks

`out/checks.txt`:

| Check | Result |
|---|---|
| Plate clears the rear box | 2.00 mm behind its back face |
| Risers seat on the bosses | recess floor on the boss tops, no overlap with the board; skirts sleeve 3 mm of each boss and stop 1.5 mm off the flat back |
| M2.5 × 16 engagement | button head, no washer, on the counterbore floor 12.2 mm above the boss top: 3.8 mm into the 4.4 mm insert, 0.6 short of its bottom. No washer: one would lift the head into the cover plug |
| As-built face gap after the riser fit | fit test 2.5 mm behind the face with nominal risers; printed 2.25 mm longer: 0.25 mm of air, no face felt |
| Hole plugs clear the screw heads and grip on their ribs | the deepest (2.0 mm) trial plug stops 0.5 mm above the screw head, measured 2.5 mm under the back face on the printed plate (the model says 4.25); Ø5.3 core clear of the Ø5.6 counterbore, four crush ribs Ø5.75–6.05 (0.075–0.225 mm per side into it) |
| No metal near the antenna window | nearest metal 25 mm away (need ≥ 15); nylon screw in the top-left hole |
| Dovetail clearance | 0.02 mm per side on the flanks (the 7"'s printed coupon), no interference |
| Dovetail groove ends inside the spine | 2 mm of solid spine above the groove end (the 7" groove once cut through the plate) |
| Dovetail engagement | 30.8 mm (need ≥ 30) |
| Plug clear of the plate, frame, foot and board | no overlap |
| Cable | R18 bend, 261 mm of 300, a cable radius clear everywhere, 1.7 mm of straight drop to spare |
| Tip-over push at the screen centre | **4.99 N** (need ≥ 4.5), 836 g total (board 550); sideways tip at 38° |
| Plug passes the tunnel and deck slot | 3.75 mm per side in the 20 mm tunnel and slot (the plate notch is 20 too), for slack in the USB_UART position |
| Lid detents | as the 7": snap in, 1.25 mm of rear wall left, no overlap once seated |
| Jack, receptacle and jack screws | the 7"'s measured thin-wall mount, flush receptacle; the screw heads leave 11 mm for a charger plug moulding |
| Foot-lock screw (optional) | M3 × 12, 5.8 mm into an M3 × 4 insert; its counterbore runs on as an access bore that opens into the tray (the post's back is inside the foot body) |
| Frame opening | 0.75 mm reveal all round; only the picture shows head-on |
| Frame never touches the board | closest 0.70 mm in the nominal model (felt 0.20 mm off the glass); as printed, the face's rear is 0.25 mm off it with no felt |
| Picture centred across the frame | faces 13.62 / 13.62 / 15.06 mm, bottom border 20 mm |
| Frame bottom on the desk | face and side walls cut level on 1 mm felt; the frame clears the foot by 0.2 mm |
| Plug bend and plate clear the shelf | a cable radius off the shelf; plate 0.6 mm above it |
| Frame and foot share a centre line | equal overhang |
| Every part fits the P1S bed | yes (frame 164 × 253 × 34) |

The tip-over figure uses the modelled volumes, each material's density and an estimated fill fraction (`PRINT_FILL` 0.55 for PETG, `FRAME_FILL` 0.85 for the frame), plus the 550 g board. Weigh the printed parts and update the fills to tighten it.

## Parts to print

Structural parts are PETG on the stock Bambu P1S profile with the 0.4 mm nozzle; the frame is wood-look PLA (the 7" README's wood-look notes apply). **Print the template and riser coupons first.**

| File | Orientation | Settings |
|---|---|---|
| `coupon-template` | Flat as exported | 1.2 mm, 100% infill. Lay it on the board's flat back: the six rings should drop over the six bosses, the band should sit round the rear box with about 1 mm to spare, and the USB_UART port should sit inside the 20 mm notch in its bottom edge (the cable opening's width, so it shows the margin). It's mirrored, as seen from the back. |
| `coupon-riser` | As exported: plate square on the bed, riser up | As the plate. It should drop over a boss, and an M2.5 × 16 button head, no washer, should pull it down snug without bottoming, its head below the back face. Try the plug test set in its counterbore too. |
| `coupon-receptacle` | Flat | Optional: the jack is the 7"'s, so plate 2 (1.2 mm) should end flush with its receptacle. |
| `coupon-dovetail` | As exported (rail blocks standing on end) | Optional: the 7"'s 0.02 / 0.03 / 0.04 fit, already settled at 0.02 on this printer. |
| `plugs` | Flat as exported: lips on the bed | 100% infill. Six crush-rib hole plugs (Ø5.3 core, four ribs to Ø5.75, 2.0 mm deep, picked from the trial), and below them a trial grid (COM-496): rows 1.0 / 1.5 / 2.0 mm deep, shallowest nearest the six, and across each row ribs to Ø5.75 / 5.9 / 6.05 (left to right with the six on top and the tabs pointing right; the 1 / 2 / 3 tab notches are too fine to print). Push them into the riser coupon's or plate's counterbores: pick the shortest that sits flush and the smallest rib that holds, still pulling out with a fingernail under the tab, then set `PLUG_RIB_D` / `PLUG_BODY` and reprint the six. |
| `plate` | As exported: back face on the bed, risers and spine up | 4 walls, 40% infill, 0.2 mm layers |
| `foot` | As exported: upright on its base | 4 walls, 25% infill, no supports |
| `lid` | Flat | 3 walls |
| `frame` | As exported: face down, walls and bosses up; 45° bevel and chamfer, no supports | Wood-look PLA, 3 walls, 20% infill |

## Bill of materials

| Qty | Part | Notes |
|---|---|---|
| 1 | Poyiccot USB 3.1 Type-C panel-mount extension, straight male to female, 30 cm | Into the board's USB_UART port |
| 5 | M2.5 × 16 button head, steel, no washer | Plate to the board's brass inserts, heads in the riser counterbores |
| 1 | M2.5 × 16 button head, **nylon**, no washer | The top-left hole seen from the front (top-right from the back), next to the antenna window |
| 4 | M3 × 8 pan head + M3 washer | Plate to the frame |
| 4 | M3 × 4 × 4.2 heat-set inserts | Frame side-wall bosses |
| 1 | M3 × 4 × 4.2 heat-set insert + 1 M3 × 12 | Optional foot lock (plate spine) |
| (0) | 1 mm adhesive felt, ≈ 780 × 8 mm | **Not fitted** with the fit-corrected plate. Fitting it means reprinting the plate with `FIT_FACE_GAP_TARGET` 1.25 (see As-built fit) |
| 1 | 1 mm adhesive felt, ≈ 164 × 5 mm plus two ≈ 2 × 34 mm strips | Under the frame face's bottom and the side walls' bottoms |

The foot stands straight on the desk: no rubber feet (they'd lift the shelf towards the plate, which has 0.6 mm to spare).

## Assembly

1. **Inserts.** Four M3 × 4 inserts into the frame's side-wall bosses at PLA temperature (about 190–200 °C); the optional foot-lock insert into the plate spine from the groove floor at PETG temperature (220–240 °C).
2. **Felt.** The narrow strips under the frame's bottom edge, along the face and the two side walls, trimmed flush. No face felt with the fit-corrected plate: the face's rear sits 0.25 mm off the glass.
3. **Jack.** Lid off, set the jack inside the tray against the rear wall, receptacle outwards, and fit its own two screws from outside.
4. **Cable.** One loose coil in the tray, left of the jack, no tighter than about 40 mm across. Run it forward through the tunnel and push the plug up through the shelf slot (both 20 mm wide).
5. **Plate.** Lay the board face down on a soft cloth. Set the plate on it so each riser's recess drops over a boss, the spine and groove at the USB-C end. Screw it down with five steel M2.5 × 16 button heads and the **nylon** one in the hole by the antenna, no washers: each head seats in its counterbore. Snug, don't crank: the threads are brass inserts in plastic standoffs. Press a plug into each counterbore, its thin lip against the back and the pull tab where a fingernail can reach it.
6. **Frame.** **Screw the frame to the plate now, before the plate goes on the foot**: the dovetail is a free slide, and the frame on the desk sets the height. Lower the frame over the screen and fix it with four M3 × 8 + washers through the plate's edge holes. Check the even border and a hairline gap between the face and the glass all round.
7. **Plug and mount.** Plug the straight plug into USB_UART. Lower the plate's groove onto the foot's rail and let it slide down until the frame's felt meets the desk, with the foot standing on the desk too. The lead runs down through the plate's notch and the shelf slot. Optionally, with the lid off, fit the foot-lock M3 × 12 from inside the tray, through the access bore in the tray's front wall, into the plate spine's insert. Fit the lid front edge first, then press the rear edge down until it clicks.
8. **Rotation.** In the espframe settings, pick the portrait rotation that shows the picture upright.

## As-built fit

The first printed plate, screws tight, left 2.5 mm between the frame face's rear and the glass (6.5 mm from a rule on the face to the glass, less the 4 mm face), where the nominal model predicts 1.2 (1 mm felt + 0.2). The shortfall is somewhere in the board stack or the prints, so the model keeps its nominal board and risers and the printed parts carry a measured correction instead: `RISER_FIT_ADD = FIT_FACE_GAP_MEASURED − FIT_FACE_GAP_TARGET` = 2.5 − 0.25 = 2.25 mm on each riser of `plate` and `coupon-riser`. The counterbores (5.75 mm) deepen with it, so the screws keep 3.8 mm in the inserts. The cover plugs don't: they're sized from the head depth measured on the printed plate (`PLUG_HEAD_DEPTH`, see Open items). The frame, foot and lid don't change. To fit face felt after all, set `FIT_FACE_GAP_TARGET` to 1.25 (risers 1.25 longer, felt 0.25 off the glass) and reprint the plate (re-measure the head depth before reprinting the plugs).

## Open items

- **Plug and cable:** the 27.5 mm plug length outside the port, its 6.5 mm thickness and the 4.5 mm cable are the 7"'s listing values. The bend has 1.7 mm of drop to spare: test-fit the real plug and cable under the printed foot's shelf before printing the frame. If it's tight, raise `SHELL_Z` (each mm up adds about 1 mm of drop, and lengthens the frame by about 1 mm, which has 2.9 mm left on the bed).
- **Counterbore depth:** on the printed plate the screw head sits 2.5 mm under the back face, not the modelled 4.25 (COM-496). It's the counterbore's bridged floor sagging, the screw not seating on it, or the measured plate being the first print, before the 2.25 mm riser correction (its 3.5 mm counterbore puts a head about 2 mm down). Check which plate it was and that a tight screw's head is down on the floor. On a corrected plate a head that high also means about 1.75 mm less thread in the insert (about 2 mm, under the 3 mm minimum). The plugs are sized to the measured 2.5 (`PLUG_HEAD_DEPTH`); re-measure if the plate is reprinted.
- **Antenna window size:** estimated 18 × 25 mm round its measured centre.
- **Weights:** weigh the printed parts and update `PRINT_FILL` / `FRAME_FILL`; tip-over has 0.49 N to spare.
- **Frame look:** print it and check the border on the real panel; tune `REVEAL` if a black line shows.

## Landscape stand (COM-684)

| | |
|---|---|
| ![Front](docs/landscape-assembly-front.png) | ![Front three-quarter](docs/landscape-assembly-front-34.png) |
| ![Side](docs/landscape-side.png) | ![Rear three-quarter](docs/landscape-assembly-rear.png) |
| ![Rear, plate sheet hidden](docs/landscape-assembly-rear-open.png) | ![Cable at the left end](docs/landscape-cable.png) |

Overall 248 W × 141 D × 165 H mm. The same board, lean (15°), wood-look frame, back-plate, dovetail and Poyiccot cable and jack as the portrait stand, turned a quarter turn: pushing it back at the screen centre takes 9.61 N to tip it (target 4.5).

It's a separate package, `stand10l`, beside the portrait's `stand10`. It takes every measured value and fit from `stand10/params.py` and only sets the board's landscape pose and its own design choices in [`stand10l/params.py`](stand10l/params.py), so the portrait files are unchanged by it. The coupons (hole template, riser, plugs, receptacle, dovetail) are the portrait stand's: same board, same fits.

### How it differs from the portrait stand

- **Pose.** The board is turned 90° clockwise from the portrait pose, seen from the front: the USB-C end of the rear box on the left, the LCD-FPC end on the right, and the C6 antenna window in the **top-right** corner, away from the desk and the foot. The nylon M2.5 goes in the top-right hole, the one inside the antenna window's footprint (top-left in portrait); every other screw and insert stays at least 15 mm away (23 mm, checked).
- **Frame.** 248.2 × 169.5 mm, within the P1S's 256 bed by 7.8 mm. Faces 15.1 mm at the sides and 13.6 at the top; the bottom runs down to the desk, a 19.1 mm border. The face slopes down from its outer edge to the picture like a bought photo frame (COM-722): 6 mm thick at the outside, with a 1 mm flat round it, and 2 mm at the opening (`FRAME_FACE_T`, `FRAME_FACE_T_INNER`). It prints face-up, standing on its walls, so the slope is a clean top surface; the portrait's flat face with its 45° opening bevel and outer chamfer printed face-down. The M3 bosses are in the side walls at 30 and 105 mm up, so the right-hand upper one stays clear of the antenna window and the cable runs under the left-hand ones.
- **Cable: down the left wall, inside the frame (COM-722).** The straight plug now points sideways, left out of the box's end face. The lead:
  1. bends down off the plug (R22.5) and runs down the left wall, 4 mm in from the shell's left edge, in the gap between the board's back and the plate: outside the bottom-left riser and under the frame's M3 bosses;
  2. near the bottom, an R18 bend turns it rearwards through a 15.2 × 10.8 mm notch in the plate's bottom-left corner, as wide as the foot's slot behind it (it steps round the bottom-left riser, so that riser and its counterbore stay whole), which the frame's left wall closes;
  3. it drops into a 14.5 mm open-topped slot through the foot's front zone at the left end, wide enough that the USB-C plug end goes through it flat;
  4. along the tray floor, an R18 bend right, then an R18 bend rearwards into the jack in the middle of the rear wall.

  No cable shows behind the plate: there it stays below 9.7 mm, under the 25 mm deck. The lead is 6 mm (measured; the portrait still uses its 4.5 mm estimate). The path is 242 mm of the 300 mm cable; the spare lies loose in the tray (too little for a coil).
- **No shelf.** The foot sits wholly behind the plate: the cable comes down behind it, not under the glass, so there's no shelf, deck slot or tunnel. The plate comes down to 2.1 mm off the desk.
- **Dovetail.** The rear box spans the middle of the plate, so the spine can't sit centred below it as it would on a wider plate: it's right of the box (x 197–221, the box ends at 192), under the antenna corner, with the portrait's groove, rail and optional foot lock (engagement 32.8 mm here, 30.8 in portrait).
- **Foot.** As wide as the frame and on its centre line, 108 mm deep (132 from the glass's bottom-front edge to the rear wall). The depth is kept from COM-684 (when the coil set it); the cable and stability alone would now allow less.
- **Vents.** Three rows of five slots along the long edge: two rows above the rear box, where heat rises out, and one low row for air in. The low row sits between the foot's deck, which would seal it, and the rear box's bottom edge, which would leave it opening only onto the 2 mm gap behind the box; there's room for one row there (checked: every slot has 5 mm of free air behind it).
- **Rotation.** In the espframe settings, pick the landscape rotation, `0` or `180`, that shows the picture upright with the USB-C end on the left. Which of the two it is still has to be confirmed on the board (see Open items).

### Checks

`out/checks-landscape.txt` runs the portrait stand's checks adapted to the landscape layout (riser seat, screw engagement, plug heads, antenna keep-out, dovetail, cable bends, clearance and length, tip-over, lid detents, jack, frame reveal and centring, frame on the desk, bed fit), plus:

| Check | Result |
|---|---|
| Cable runs inside the frame and enters the foot | down the left wall at x 4.0, R22.5 off the plug; through the 15.2 × 10.8 mm corner notch into the 14.5 mm front slot; behind the plate it stays below 9.7 mm, under the 25 mm deck |
| Cable clearance | 3.0 mm from the centreline at its closest (cable radius 3.0, lying on the tray floor), to the foot, plate and risers, lid, frame and its M3 bosses, and the board |
| Vents open to free air | 15 slots, each with 5 mm of air behind it; none over the rear box; the lowest slot edge is 3.6 mm above the foot's deck |
| Plate clears the foot | foot face 0.2 mm behind the plate, only the rail in its groove |
| Tip-over push at the screen centre | **9.61 N** (need ≥ 4.5), 874 g total; sideways tip at 61° |
| Every part fits the P1S bed | frame 248.2 × 169.5 × 35.6, plate 243.6 × 156.6, foot 248.2 × 108.2, lid 244.9 × 85.3 |

### Parts to print

The portrait stand's coupons cover the landscape stand too. Settings as the portrait's parts.

| File | Orientation | Settings |
|---|---|---|
| `espframe-10in-landscape-stand-plate` | As exported: back face on the bed, risers and spine up | 4 walls, 40% infill, 0.2 mm layers |
| `espframe-10in-landscape-stand-foot` | As exported: upright on its base | 4 walls, 25% infill, no supports |
| `espframe-10in-landscape-stand-lid` | Flat | 3 walls |
| `espframe-10in-landscape-stand-frame` | As exported: face up, standing on the walls' back edges | Wood-look PLA, 3 walls, 20% infill; supports (build plate and on model) under the back of the face and the bosses, all hidden inside |
| `plugs` (portrait) | As the portrait's | Six crush-rib hole plugs, the same |

### Bill of materials

As the portrait stand's, except the desk felt: 1 mm adhesive felt, ≈ 248 × 5 mm under the frame face's bottom plus two ≈ 2 × 34 mm strips under the side walls. The nylon M2.5 goes in the **top-right** hole seen from the front (the window corner). No rubber feet here either: the foot's sloped face sits 0.2 mm behind the leaning plate, so lifting the foot by more than about 0.75 mm would push that face into the plate.

### Assembly

As the portrait stand's, with these differences. The portrait steps' mentions of the spine "at the USB-C end" and of the shelf slot don't apply: here the spine is at the right-hand end seen from the front, and there's no shelf.

1. **Jack and lead.** Lid off, fit the jack in the middle of the rear wall (its lead is fixed to it). Lay the lead along the tray floor and pass its USB-C plug end out through the slot at the foot's front-left; the slot is 14.5 mm wide so the plug goes through flat.
2. **Plate.** Screw the plate to the board as in portrait (the nylon screw in the top-right hole seen from the front). Plug the straight plug into USB_UART: it points left. Bend the lead down along the left edge, outside the bottom-left riser, and out rearwards through the notch in the plate's bottom-left corner.
3. **Frame.** Fix the frame with four M3 × 8 + washers as in portrait; the lead runs under its left bosses, and its left wall closes the notch.
4. **Mount.** Lower the plate's groove onto the foot's rail, letting the lead drop into the slot at the foot's front-left, and tuck the spare in the tray. Optionally fit the foot-lock M3 × 12 now, from inside the tray through the access bore, as in portrait. Then fit the lid, front edge first, then press the rear edge down until it clicks.
5. **Rotation.** In the espframe settings, pick `0` or `180`, whichever shows the picture upright.

### Open items

- **Rotation:** confirm whether `0` or `180` is upright with the USB-C end on the left, and put it in this README.
- **Cable along the wall:** the lead's line down the wall (`CABLE_X`) is from a photo of the board in the frame, and the bend off the plug is R22.5 in the model. Test-fit the real lead before printing the frame; if it fights the riser or the bosses, move `CABLE_X`.
- **Plug and cable:** the portrait's open item applies: the plug's length and the bend radius are listing values (the 6 mm cable is measured here). Here every bend is R18 or gentler and the lead lies loose in an open tray, so a stiffer cable shows up as the lead pushing on the lid, not as a forced bend at the port.
- **Antenna:** the window is in the top-right corner here. Check Wi-Fi with the frame on; the antenna's size is still estimated.

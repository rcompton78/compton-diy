# CYD Clock

A desk clock firmware for the "Cheap Yellow Display" (ESP32-2432S028R),
Freenove ESP32-S3 2.8" and AliExpress "2.8 ESP32 240\*320 V1.1" boards. Shows the time, date, and local weather, and
includes a virtual pet cat you look after with the four buttons along the bottom of the screen
(play, treat, water, and meds, which lights up only when the cat is sick), with
gamified points/levels and a cosmetics store (colors, hats, glasses, chest badges, stuffies,
toys, room themes, plus a few pricey legendary items like a Sorting Hat, Hogwarts and Gryffindor chest badges, a Hogwarts at Night room theme, and a Haunted Pumpkin
Patch room theme that's only sold in October but stays yours all year once bought). Every December
the store also opens a Christmas section with two legendary room themes (Cozy Fireplace and a
snowy Frosted Christmas Tree), Reindeer Antlers, Candy Cane Glasses, Frosted Tree Sunglasses, a
Reindeer stuffy and a Christmas Bundle of all but the frosted tree and its sunglasses; they leave
the store on January 1, but anything bought stays yours. From November 15 to December 24 that
section also sells a legendary Advent calendar: once bought, a gift icon on the clock opens a
door a day from December 1 to 25 (points, surprise items, 50%-off coupons, jokes, ornaments for
the tree, and on Christmas Day 100 points plus a voucher for any free item). The ornaments hang on
the tree in the Christmas Night and Frosted Christmas Tree room themes, and on a mantel tree that Cozy Fireplace shows in
December.
Missed doors can be opened until December 31, and it lasts one Christmas. A 50%-off coupon can
also be added at any time of year from the hidden Admin page's Coupons page. It's all configurable from a web UI served by the device itself. A few times a year
the cat gets a seasonal theme week: Halloween (Oct 24–31) dresses it in a witch hat and
candy-corn sunglasses in front of a Haunted Night backdrop, Christmas (Dec 1–26) brings a Santa
hat, Christmas tree glasses and a snowy Christmas Night backdrop (with presents under the tree
on the 25th), and the device can also be given a birthday week. They all turn on and off by
themselves.

## Install (no cables, no toolchain)

Flash it straight from your browser using the project's web flasher:

**[https://rcompton78.github.io/compton-diy/](https://rcompton78.github.io/compton-diy/)**

1. Open that page in Chrome or Edge (Web Serial support required) on a computer with
   the board connected over USB.
2. Find the **CYD Clock** entry and pick the board variant that matches your
   hardware:
   - **CYD** — ESP32-2432S028R ("Cheap Yellow Display")
   - **Freenove ESP32-S3** — Freenove ESP32-S3 2.8" display board
   - **2.8 ESP32 240\*320 V1.1** — purple AliExpress board with capacitive touch (that text
     is printed on the board)
3. Click **Connect**, select the serial port, and follow the prompts to flash.

## First boot

1. The device boots into a WiFi setup portal. On your phone or laptop, connect to
   the WiFi network **`CYD-Clock`**, then open a browser to **`192.168.4.1`** and
   enter your home WiFi credentials.
2. Once connected, the screen shows **"Complete setup at: `<device IP>`"**. Open
   that IP in a browser on a device on the same network.
3. The setup page lets you name your cat, pick a starter color, and set your
   location (latitude/longitude) and UTC offset for weather and local time. Submit
   to finish — no reboot needed, the clock screen takes over immediately.

You can revisit settings, the cosmetics store, backups, and firmware update options
any time afterward at the same IP address.

The store opens on a menu with your points balance and one button per section (Combos,
Cat Colors, Stuffies, Blankets, Room Themes, Head, Glasses, Badges, Toys, Button Strip and the
Right Arm Slot). Each button opens that section's own page, and buying something keeps you on it.
A section with an item on flash sale is marked **SALE** in the menu. The first button, **All**,
lists every section except Combos on one page, like the store before it had a menu, and buying
from it keeps you on All.

After a firmware update adds store items, their section's button and the items themselves are
marked **NEW**. Opening that section clears its NEW (opening All clears every section), and the
other sections keep theirs. The points balance on the clock flashes cyan until every section
marked NEW has been opened.

**Button Strip** sells colours for the bar of buttons at the bottom of the screen, 40 points
each. A colour goes on as soon as you buy it; switch between the ones you own, or back to the
free default, in the Dressing Room.

Combos sell a few matching items together for about 20% off, e.g. Pretty in Pink (Pink
cat, Hot Pink Bow, Pink-Rim Sunglasses, Hot Pink blanket and Flamingo Pink room) for 225
instead of 280, or the Eeveelution Trio (Eevee, Sylveon and Umbreon) for 720 instead of
900. Each combo lists its items with the ones you already own ticked, and you
only pay the discounted price of the items you're missing. Once you own all of them it
shows as Owned. A combo doesn't put anything on; pick its items in the Dressing Room.

## Staying up to date

All boards check GitHub for new firmware periodically and can download and install
updates automatically (toggle this at `/config/update` on the device's web UI, which
also shows the current version and lets you trigger a manual check). You can also
re-flash anytime via the web flasher above.

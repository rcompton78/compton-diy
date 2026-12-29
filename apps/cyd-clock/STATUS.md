# CYD Clock — Session Status

## What's Working

- Firmware flashes and boots successfully via WSL + usbipd (`/dev/ttyUSB0`)
- WiFiManager captive portal (`CYD-Clock` AP) connects to home WiFi on boot
- Portal includes custom fields for **Latitude**, **Longitude**, and **UTC Offset** — saved to LittleFS `/config.json`
- NTP sync working — correct time and date displayed
- Portrait layout (`rotation=0`, 240×320, USB at bottom) confirmed correct orientation
- Clock screen: `HH:MM` (font 7, large), seconds (font 4), date, weather row
- Flicker fixed — text draws with `TFT_BLACK` background (no `fillScreen` in draw loop)
- **No grey strip** — display driver was wrong (ILI9341 on an ST7789 panel). Fixed by switching to `ST7789_DRIVER=1` + `TFT_INVERSION_ON=1` + `CGRAM_OFFSET=1`

## Display Configuration (Confirmed)

- **Driver IC:** ST7789 (not ILI9341 as originally assumed — this specific board ships with ST7789)
- **Rotation:** 0 → portrait 240×320, USB at bottom
- **Key flags:** `ST7789_DRIVER=1`, `TFT_INVERSION_ON=1`, `CGRAM_OFFSET=1`
- Note: other CYD boards in this set have ILI9341 — keep separate platformio configs if flashing both

## Layout (Implemented)

Portrait 240×320, USB at bottom:

```
┌─────────────────────┐  y=0
│  12:34  ²³  18C Clear│  ← 40px header (clock + weather, always on)
├─────────────────────┤  y=40
│                     │
│    pixel cat        │  ← 225px animal zone (cat, room theme, name, badges)
│   (animated)        │
│                     │
├─────────────────────┤  y=265
│ [yarn][fish][drop][+]│  ← 55px care-button strip (play, treat, water, meds)
└─────────────────────┘  y=320
        [USB]
```

### Features
- **Header**: HH:MM + seconds + weather temp/description, redraws every second
- **Pixel cat**: white cat with ears, eyes (blink every 4s), whiskers, nose, paws, tail
  - Idle: neutral expression, slow blink
  - Celebrating (3s): bounce + sparkles after a care action
- **Care-button strip** (COM-887): four fixed buttons; meds is greyed out unless the cat is sick,
  and all four grey out and ignore taps while the cat sleeps
- Dirty-flag rendering — only redraws zones that changed, no flicker

## Freenove ESP32-S3 CYD Bring-up

- Board attaches as `/dev/ttyACM0` (native USB-Serial/JTAG) rather than `/dev/ttyUSB0`
- Colors were inverted on first flash (white background, black cat) — `tft.invertDisplay(false)` in `setup()` was unconditionally undoing the `TFT_INVERSION_ON=1` build flag needed for this panel; now guarded to `BOARD_CYD` only
- Touch, backlight, and full app (clock/weather/config UI) confirmed working
- Flash: `pnpm nx run cyd-clock:flash-freenove-s3`

## AliExpress "2.8 ESP32 240*320 V1.1" Bring-up (COM-195)

- `cyd-cap` env: purple PCB, ESP32-D0WD-V3, 4MB flash, no PSRAM, CH340 at `/dev/ttyUSB0`
- **Blank screen cause:** wrong display driver. The pins match the CYD (CLK 14, MOSI 13, MISO 12,
  CS 15, DC 2, no reset, backlight 21), but the panel is an ILI9341 that needs TFT_eSPI's
  `ILI9341_2_DRIVER` init with BGR and inversion on, not the CYD's ST7789
- **Touch:** FT6336 at I2C 0x38 (SDA 33, SCL 32), not the XPT2046 the seller lists. Reset on
  GPIO 25 is assumed
- **"Keeps restarting":** the hello-world test looped through backlight pins, leaving the screen
  dark about 15 s in every 27 s. A 100 s serial capture showed no reset
- **OTA:** `cyd` is an ESP32 too, so this board polls `manifest-cyd-cap.json`, and the release
  passes `--shared-manifest cyd` to keep deployed clocks in `manifest.json`
- **Flash:** 1,248,997 B, 95.3% of its 1.25MB app slot (`cyd` is at 94.4%), so this is now the
  tightest build: measure new features against it
- **On the board:** display and touch work, and a 30-minute serial capture showed no restart.
  Not yet checked: Wi-Fi reconnecting after a power cycle, touch at the right edge, and an OTA
  update (needs a published release with this board)
- Flash: `pnpm nx run cyd-clock:flash-cyd-cap`

## Known Issues

### Weather Not Showing
Location defaults to `0.0, 0.0` until set via the WiFiManager portal. To configure:
1. Reset WiFi credentials: power cycle while holding BOOT, or call `wm.resetSettings()` in code
2. Connect to `CYD-Clock` AP
3. Go to `192.168.4.1` in browser
4. Set WiFi credentials + latitude/longitude/UTC offset

### UTC Offset
Currently hardcoded default in `ConfigManager` — user needs to set via portal on first boot.

## Flash Usage (DIY-39, 2026-07-12)

Sizes from `pio run` on the current build:

| Board | Flash used | Partition | % used |
|---|---|---|---|
| `cyd` (esp32dev, 4MB) | 1,193,553 B | 1,310,720 B (1.25MB app slot) | **91.1%** |
| `freenove-s3` (esp32-s3, 8MB) | 1,150,389 B | 3,342,336 B (3.19MB app slot) | 34.4% |

`cyd` is the constrained board — only ~117KB of headroom left before it needs a bigger
partition scheme, and its 1.25MB app slot comes from the default esp32dev OTA-enabled
partition table (two app slots, required for the OTA/beta-push release flow).

Symbol-size breakdown of the `cyd` build (`xtensa-esp32-elf-nm --size-sort`) shows the
growth is **not** coming from our own code — the entire store/cosmetics system (all
stuffies, blanket colors, dressing room, config backup/import) is ~7KB of the 1.16MB
image. The bulk is framework/library code:

- mbedtls/TLS: ~129KB
- WiFi PHY/MAC (802.11/WPA): ~79KB
- WiFiManager + its captive-portal WebServer/DNSServer: ~55KB
- WiFi/HTTPClient: ~56KB
- lwIP TCP/IP stack: ~52KB
- libc printf/scanf family (float-capable): ~66KB
- esp-idf misc: ~46KB

The mbedtls/TLS cost traced to `libs/weather-client` using `WiFiClientSecure` +
`HTTPClient` to call the weather API over HTTPS (`client.setInsecure()` — no cert
validation, so the full TLS stack was paid for with none of the security benefit).

**Conclusions:**
- Adding more store items (stuffies, blanket colors, room themes) is cheap — each one is
  a few hundred bytes of vector-primitive draw code, not a real flash risk.
- The network/TLS stack, not the store system, was the actual lever for `cyd`'s
  headroom. Remaining candidate follow-ups if more headroom is ever needed:
  - Check whether Arduino-ESP32's newlib-nano/no-float-printf build option is available
    to shrink the printf/scanf family
  - Re-check WiFiManager's default partition table — a custom partition scheme without
    a second OTA slot would roughly double `cyd`'s available app space, at the cost of
    losing OTA updates on that board

### Update (DIY-40, 2026-07-13)

Confirmed Open-Meteo serves plain HTTP (no forced HTTPS redirect), so
`WeatherClient.cpp` was switched from `WiFiClientSecure`/`https://` to plain
`WiFiClient`/`http://`. Measured result on `cyd`:

| | Before | After | Saved |
|---|---|---|---|
| Flash used | 1,193,553 B | 1,068,401 B | ~122KB |
| Flash % | 91.1% | 81.5% | — |

`freenove-s3` also builds clean at 30.8% (1,028,985 / 3,342,336 B).

### Update (DIY-38, 2026-07-13) — Room themes

Added a third store cosmetic category, `RoomTheme`, mirroring the `Stuffy`/`BlanketColor`
catalog-driven pattern (purchase → own → equip → render). Backed by a shared
`zoneFillRect()`/`zoneBgColor()` primitive that all animal-zone erasures (cat box, sparkles,
points, name label, Zz overlay) now go through instead of a hardcoded
black fill, so the equipped theme's backdrop shows across the *entire* animal zone (240×225 since COM-887),
at all times (not just the sleep-peek scene like blankets/stuffies) — without reintroducing
the full-zone-redraw flicker bug DIY-8 originally fixed. A new one-shot `dirty.animalBg`
flag repaints the full zone only when the backdrop actually changes (boot, theme
bought/equipped/unequipped, reset, backup restore, wake-from-screensaver); routine redraws
stay as narrow as before.

Six themes shipped: five flat-color placeholders (Midnight, Twilight, Forest, Rosewood,
Amber — each paired with a blanket color, 40pts) sharing one `drawFlatThemeBackground()`
function driven by a per-theme `bgColor` field, plus "Starry Night" (200pts) — a moon and a
fixed 18-star field, the first room theme with real art. Its `drawStarryNightBackground()`
uses `tft.setViewport(x, y, w, h, false)` to clip drawing to whatever sub-rect is being
repainted while keeping absolute screen coordinates, so it can draw its whole scene
unconditionally on every call (including small per-element erasures) with only the relevant
slice reaching the display — the pattern to reuse for future real-art themes (fireplace,
etc., see `apps/cyd-clock/STORE_IDEAS.md`).

`cyd` flash: 81.7% (1,070,973 / 1,310,720 B), up from 81.5% post-DIY-40 — confirms the
"cheap" conclusion above held even with six themes including one with real art.
`freenove-s3`: 30.9% (1,031,553 / 3,342,336 B).

### Update (DIY-51, 2026-07-18) — Lifetime XP / level badges

Added a second, non-spendable progression counter (`totalXp`) on top of the existing
`points` economy — awarded 1:1 alongside points from the same 4 care actions and the
store cheat, driving a derived level via a gentle increasing curve (`xpForLevel()`/
`levelForXp()`, level `L`→`L+1` costs `20 + 10*(L-1)` XP). Every 5th level grants a bonus
to spendable points and plays a full-screen fireworks takeover on the physical device
(`triggerFireworks()`/`updateFireworksAnim()`, modeled on the sleep-screen's full-screen
ownership pattern) — this preempts the routine small in-zone Celebrate animation for that
touch rather than layering on top of it. The on-device dashboard shows the level as a
small color-coded medal (`drawLevelBadge()`) stacked above the points/sale-flash column;
its color advances through a fixed rainbow sequence every milestone (5 levels) and locks
to gold once the sequence is exhausted — the same tier logic (`medalTierForLevel()`) is
shared with the `/config/badges` web page so the two never drift out of sync. Both boards
build clean; **the milestone/fireworks decisions and the exact medal look went through
several rounds of on-device visual iteration** (badge column ordering, clipping past the
cat's head bounding box — not just its ear triangles as an earlier comment assumed,
stale-timestamp bug in the fireworks duration check, off-by-one in the color-tier
boundary) — see PR history for the specifics if similar TFT layout work comes up again.

`cyd` flash: 94.0% (1,232,417 / 1,310,720 B). This card's own cost is small — 93.5%
(1,225,389 B) measured on `master` immediately before this branch, so DIY-51 itself only
added ~7KB (0.5 points), not the jump the number suggests. The 81.7% figure two entries up
(DIY-38, 2026-07-13) is stale and no longer a useful baseline: DIY-47/48/50/52 landed
between then and now without a recorded flash entry and consumed nearly all of the
headroom DIY-40 bought back. `cyd` is now genuinely close to full — worth a flash-usage
pass (candidates from the DIY-39 entry above still apply) before the next `cyd`-side
feature, not just watching it. DIY-53 (test harness/emulator investigation) also flagged
flash-constrained iteration as
a pain point independent of this. `freenove-s3`: 35.6% (1,188,817 / 3,342,336 B), still
comfortable.

## Auto-Update Investigation (DIY-41, 2026-07-14)

Looked into whether the device can detect and install a new firmware release on its
own, instead of the user downloading a `.bin` and flashing over USB or the web
flasher.

### What already exists

- The release pipeline (`.github/workflows/release.yml` +
  `tools/esp-flasher/generate_release.py`) already builds a raw, unmerged
  `<app>-<env>-ota.bin` per board on every push to `master` and attaches it to a
  GitHub Release (tag `YYYY.MM.DD-<run>`).
- WiFiManager's captive-portal menu already includes an **`update`** entry
  (`main.cpp`, the `wm.setMenu(...)` call) — this is WiFiManager's built-in
  `/update` page (`WiFiManager.h` pulls in `<Update.h>`), which lets a user
  manually upload a `.bin` file from their browser to flash the *other* OTA app
  slot. The release notes already point at this: *"Upload the `*-ota.bin`
  matching your device via its config portal's Update page."*
- Both boards use partition tables with two OTA app slots (`ota_0`/`ota_1`), so
  the underlying `Update.h` write path (stream to inactive slot, verify, set boot
  partition) is already exercised by that manual upload flow — a self-triggered
  download-and-flash would reuse the exact same mechanism, just sourced from the
  network instead of a browser file picker.
- The firmware currently has **no embedded version string** — `main.cpp` never
  reports a build version anywhere, so there's nothing on-device to compare
  against a release tag yet.

### What "auto" would need

1. **A version to compare.** Inject the CI `RELEASE_VERSION` as a build flag
   (e.g. `-D FIRMWARE_VERSION=\"${RELEASE_VERSION}\"`) so each build knows its own
   tag; local/dev builds would fall back to `"dev"`.
2. **A way to ask "what's latest".** The natural source is the GitHub Releases
   API (`api.github.com/repos/.../releases/latest`) — but that, and the asset
   download itself (`objects.githubusercontent.com`), are **HTTPS-only**. There's
   no plain-HTTP fallback the way Open-Meteo offered for DIY-40.
3. **A way to fetch + apply the bin.** `HTTPClient` + `WiFiClientSecure` streamed
   into `Update.begin/write/end`, then reboot — same shape as the existing
   `/update` handler, just automated.

### The blocker: this undoes DIY-40's flash win, and only on one board

Re-adding `WiFiClientSecure`/mbedTLS for the version check + download reintroduces
almost exactly the ~122–129KB DIY-40 just removed. Impact differs sharply by
board:

| Board | Current (post DIY-38/40) | + TLS back (~125KB) | Headroom left |
|---|---|---|---|
| `cyd` (1.25MB app slot) | 81.7% (1,070,973 B) | **~91.2%** (~1,196,000 B) | ~114KB — back to the DIY-39 pre-fix squeeze |
| `freenove-s3` (3.19MB app slot) | 30.9% (1,031,553 B) | ~34.7% (~1,160,000 B) | ~2.1MB — plenty |

`cyd` is exactly the board DIY-40 fixed to buy back headroom; putting TLS back
for auto-update would erase that win and leave next-to-no margin for anything
else. `freenove-s3` has no such problem.

### Options considered

- **A — Full auto-update on both boards.** Rejected as-is: re-blows `cyd`'s flash
  budget for a feature that's a "nice to have," not a fix for a real constraint.
- **B — Self-hosted plain-HTTP version/asset endpoint** (e.g. a small always-on
  box on the LAN that mirrors the latest release and re-serves it over HTTP,
  the way Open-Meteo happens to). Avoids the TLS cost on-device entirely, but
  adds an infra dependency (something that has to stay running) for a hobby
  project — disproportionate for what this buys.
- **C — Board-gated: full auto-update on `freenove-s3` only, manual-only (existing
  `/update` page) on `cyd`.** Recommended. `freenove-s3` has the flash budget to
  spare and gets a real "checks GitHub, downloads, flashes, reboots" feature;
  `cyd` keeps the DIY-40 savings and stays on the existing manual upload flow
  (download `-ota.bin` from the release/web flasher, upload via the portal).
  Gate with the existing `BOARD_CYD` / `BOARD_FREENOVE_S3` build flags, same
  pattern already used to split touch/display backends.
- **D — Notify-only (no download), same board split.** A lighter version of C:
  poll the Releases API and just flag "update available" on-screen, leaving the
  download+flash manual either way. Doesn't avoid the TLS cost (the check itself
  still needs HTTPS), so it buys less for the same flash price as full C — not
  worth doing as a separate step.

### Recommendation

Implement option **C** as a follow-up card, scoped to `freenove-s3`:

1. Add `FIRMWARE_VERSION` build flag wired to `RELEASE_VERSION` (falls back to
   `"dev"` locally).
2. On `freenove-s3` only: periodic (e.g. every 12–24h, well under GitHub's
   unauthenticated 60 req/hr limit) check against
   `api.github.com/repos/rcompton78/compton-diy/releases/latest`, compare tag to
   `FIRMWARE_VERSION`, and if newer, download the `cyd-clock-freenove-s3-ota.bin`
   asset and flash it via `Update.h` — reusing the same slot-write mechanism the
   manual `/update` page already exercises.
3. Add rollback safety regardless of board: call the ESP32 OTA "mark app valid"
   step after a successful post-boot self-check (WiFi connects + first weather
   fetch succeeds), so a broken auto-update reverts to the previous slot instead
   of bricking the device. This is missing today even for the manual upload path
   and is worth adding either way.
4. Leave `cyd` alone — manual `-ota.bin` download + WiFiManager `/update` upload,
   as it already works today.
5. Revisit full auto-update on `cyd` only if its headroom is bought back first
   (e.g. the no-float printf/custom-partition follow-ups noted in the DIY-39
   section above).

**Superseded by the decision below — both boards shipped auto-update, not
just `freenove-s3`.** Left the investigation and option analysis above intact
as the record of why this was a real trade-off, not a free feature.

### Implementation (DIY-41, 2026-07-14)

After the investigation above, the decision was made to ship auto-update on
**both** boards on this card, accepting the `cyd` flash cost, rather than
board-gating to `freenove-s3` only. If `cyd`'s remaining headroom turns out
to be too tight in practice, flash-savings work is a separate follow-up card,
not a blocker for this one.

What shipped:

- `FIRMWARE_VERSION` build flag, wired from CI's `RELEASE_VERSION`
  (`scripts/pio.sh` defaults it to `"dev"` outside the release workflow;
  `.github/workflows/release.yml`'s build step now exports it so compiled
  binaries and the release tag match).
- New shared lib `libs/ota-update-client` (`OtaUpdateClient`) — checks
  `api.github.com/repos/rcompton78/compton-diy/releases/latest` over
  `WiFiClientSecure`, compares the release tag against `FIRMWARE_VERSION`
  (plain string inequality — versions are monotonically increasing
  `YYYY.MM.DD-<run>` strings, no semver needed), and if different, downloads
  the board's `-ota.bin` asset and streams it into `Update.h`. Skips
  entirely on `"dev"` builds.
- `ConfigManager` gained `autoUpdateEnabled`/`lastUpdateCheckVersion`/
  `lastUpdateCheckEpoch`, covered by the existing DIY-35 backup/restore path
  for free.
- `main.cpp`: an 18h periodic check in `loop()` (mirrors the existing weather-
  fetch interval pattern), a blocking download-and-flash with an on-screen
  progress readout (`drawOtaProgress()` — this is a synchronous operation,
  same as the weather fetch; no FreeRTOS task juggling), and a new
  `/config/update` settings page (current version, last-checked info,
  auto-update toggle, manual "check now" button) following the existing
  `/config/backup` GET-renders/POST-mutates idiom. The existing WiFiManager
  `/update` manual-upload page is untouched.
- `esp_ota_mark_app_valid_cancel_rollback()` called after the first
  successful post-boot weather fetch. **Caveat, not yet verified on real
  hardware**: PlatformIO's Arduino framework for ESP32 ships a prebuilt
  core, so whether `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` is actually baked
  into that image (i.e. whether a bad-but-bootable update truly auto-reverts)
  isn't controllable from this repo's `platformio.ini`. What's certain
  either way: `Update.h` validates the image (magic byte/size/CRC) before
  committing the new boot partition, so a corrupt/truncated download can't
  become bootable — a firmware that flashes clean and then crashes is the
  unverified case.

**Post-implementation flash sizes** (`pio run` size report, both boards
build clean):

| Board | Flash used | Partition | % used | Headroom |
|---|---|---|---|---|
| `cyd` | 1,213,757 B | 1,310,720 B | **92.6%** | ~97KB (7.4%) |
| `freenove-s3` | 1,170,089 B | 3,342,336 B | 35.0% | ~2.07MB (65.0%) |

`cyd`'s actual cost landed a bit above the ~125KB estimate — about 142.8KB
over the pre-DIY-41 baseline of 1,070,973 B, since this also adds
`HTTPClient`'s redirect handling, `Update.h`'s OTA-write path, `ArduinoJson`'s
streaming filter parse, and pinned CA certs, on top of bare `WiFiClientSecure`.

### Real-hardware validation (2026-07-14)

Flashed a `cyd` board over USB/WSL and exercised the full path against the
real GitHub release pipeline (a genuine `master` release, `2026.07.14-40`,
already existed with both boards' OTA assets attached):

- Built with a deliberately old `FIRMWARE_VERSION` (`2020.01.01-1`), flashed,
  confirmed via `strings` on the ELF that the version embedded correctly.
- Used temporary serial instrumentation (since removed) to confirm: the
  version check succeeded against the pinned-CA connection, found the real
  release as newer, and downloaded+flashed it — heap stayed healthy
  throughout (~227KB free at start, bottomed out around **163KB free**
  during the download, well clear of exhaustion). `applyResult=Success`,
  device rebooted cleanly and reconnected to WiFi.
- This resolves both risks flagged during planning: `HTTPClient` redirect
  handling to `objects.githubusercontent.com` works correctly, and heap
  headroom on `cyd` (the tighter of the two boards) is not a real concern.
- One side effect worth noting for anyone repeating this test: a *successful*
  test run **replaces the flashed build** with whatever's actually on
  `master` — by design, that's the feature working. Re-flash from this
  branch afterward (with `FIRMWARE_VERSION=dev` to avoid an immediate
  repeat) to keep testing branch-local changes.
- Iterated the UX after this test based on live feedback: the `/config/update`
  page now distinguishes "check skipped (dev build)" from "already up to
  date" from "check failed", and a found update sends an immediate "Found
  &lt;version&gt; — installing" response before blocking on the download
  (previously the manual "check now" button just dropped the connection
  mid-request with no feedback). The on-device screen also shows the found
  version before the progress bar starts.
- Bumped `UPDATE_CHECK_INTERVAL_MS` from 18h to 1h after confirming the real
  cost per check (~5.5KB, ~0.3s network time) — GitHub's 60 req/hr
  unauthenticated limit is shared across all unauthenticated API traffic
  from the same IP, and even at 1h with both boards checking independently
  that's only ~2 req/hr, nowhere near the limit.

### Security fix: TLS certificate pinning (2026-07-14)

An automated security review flagged the initial implementation's use of
`client.setInsecure()` for both the GitHub API check and the firmware
download — this skips certificate validation entirely, meaning a MITM
attacker (rogue AP, ARP/DNS spoofing on the same LAN) could serve arbitrary
firmware that the device would flash and boot. For a weather API call
(DIY-40's original use of `setInsecure()`) that's a shrug; for something
that ends in `Update.end(true)` and a reboot into attacker-controlled code,
it's a real vulnerability. Fixed by pinning the actual root CAs instead:

- **USERTrust ECC Certification Authority** (root of `api.github.com`'s
  chain, via Sectigo) — valid to 2038.
- **ISRG Root X1** (root of `objects.githubusercontent.com`'s chain, via
  Let's Encrypt — the release-asset redirect target) — valid to 2035.

Both chains were captured live (`openssl s_client -showcerts`) and verified
against these exact roots before pinning. Root-level (not leaf/intermediate)
pinning was chosen deliberately: GitHub's leaf and intermediate certs rotate
on the order of weeks to a couple of years, which would silently break this
feature; the roots above are long-lived, self-signed, and part of every
standard trust store, so this should hold for years without a firmware
update of its own. Cost: +2.9KB on `cyd` (92.3% → 92.5%).

**Residual risk, not addressed here**: this closes the network-MITM vector
but does not verify the firmware image's *authenticity* beyond "served by
something holding a cert that chains to these roots" — i.e. no code-signing.
If GitHub's account, the repo, or its release pipeline were ever compromised,
a malicious binary attached to a release would still flash and boot without
detection. Adding a detached signature check (e.g. Ed25519, public key baked
into firmware, verified before `Update.end(true)`) would close that gap too,
but is a meaningfully bigger lift (key management, a CI signing step) and
was treated as out of scope for this card. Flagging it here as a known,
accepted gap rather than silently omitting it.

## Flash Sale API Polling (DIY-79, 2026-07-22)

Replaced the compile-time `FLASH_SALES[]` table (DIY-54's fix for the earlier
daily-recurring bug) with a live poll of `cat-buddy-api` (DIY-59, a new
NestJS service in the `compton-apps` repo) — a sale can now be scheduled by
writing a `flash_sales` row, no firmware release required.

- **Polling**: `fetchFlashSale()` hits `GET /flash-sale/current` with a
  static `api-key` header on `FLASH_SALE_POLL_INTERVAL_MS` (15 min), placed
  in `loop()` right next to the OTA check for the same reason — it runs
  ahead of the sleep-window/setup-prompt early returns so neither can starve
  it. A 404 (no active sale) is treated as normal, not an error; a
  network/parse failure leaves the last-known state alone rather than
  blanking out a real sale over one flaky poll.
- **TLS**: same root-pinning approach as DIY-41's OTA fix, and it turned out
  to be the *same* root — `cat-buddy.richcompton.com`'s chain (Nginx Proxy
  Manager / Let's Encrypt) resolves to ISRG Root X1 too, just via a newer
  intermediate path (`YE2` → `Root YE` → `ISRG Root X2` → `ISRG Root X1`).
  `CAT_BUDDY_API_CA_CERT` in `Config.h` reuses that exact cert. If no CA is
  pinned, `fetchFlashSale()` refuses to poll an `https://` URL rather than
  falling back to `WiFiClientSecure::setInsecure()` — no build can send the
  token over an unverified connection.
- **Any item can go on sale**: the API only returns `{ itemId, startAt,
  endAt }` — no price, deliberately (DIY-59's scope is "what's on sale and
  when," not pricing policy). `flashSalePrice()` is now wired into every
  store category (cat colors, stuffies, blankets, room themes, accessories,
  right-arm slot), not just the original two, and computes a flat
  `FLASH_SALE_DISCOUNT_PERCENT` (50%) off whatever the matched item's own
  listed cost is — no per-item price table to keep in sync as new items are
  added.
- **Local testing**: `CAT_BUDDY_API_URL`/`CAT_BUDDY_API_TOKEN` are
  build-time values (see the new CLAUDE.md convention this introduced,
  root-level "Build-time secrets/config via env vars + local `.env`
  override") — a gitignored `apps/cyd-clock/.env` can point a dev build at
  a local/LAN `cat-buddy-api` instance over plain `http://` (skips TLS
  entirely, fine for a throwaway dev token) without touching tracked files.
  `/config/admin/flashsale` on the device shows the raw last-poll HTTP status +
  response body (not just a summary) and has a "Poll now" button, so you
  don't have to wait out the 15-minute interval to see what happened.
- **Real-hardware validation (2026-07-22)**: verified against a live,
  deployed `cat-buddy-api` (not just local dev) — WSL2 mirrored networking
  exposed a local dev instance to the physical device over LAN for initial
  testing; the CA pinning and prod token were then validated against the
  real `https://cat-buddy.richcompton.com` deployment, including inserting
  a real flash-sale row (Red Squirrel stuffy) and confirming the device
  picked it up and priced it correctly. One real bug hit along the way:
  PlatformIO's incremental build tracks build flags as part of its
  dependency signature, and a `flash-*` target's own `pio run -t upload`
  re-triggers that build — an env var exported in one shell/tool call
  doesn't survive into a separate one, so a token set via `export` (rather
  than `.env`) got silently wiped back to empty by the *next* command's
  rebuild, producing an intermittent 401 that looked like a token mismatch
  but wasn't. `.env` avoids this since it's read fresh on every invocation.
- **Cost**: `cyd` board is now at 95.4% flash usage — not much headroom
  left before the next feature needs to trim something.

## Theme Weeks — Birthday Theme (DIY-108, 2026-08-24)

Added the first "special theme week" — a date range the admin schedules from the
device's own secret admin screen, during which the cat gets birthday cosmetics
(party hat, birthday balloon sunglasses, a confetti/balloons room theme) that
auto-equip on day one and force-revert once the range ends. Meant to be a reusable
pattern for future theme weeks (Christmas, etc.), though those are expected to be
hardcoded additions later, not a generic system built now.

- **Entirely local/offline** — this went through two designs before landing here.
  The first polled a new `cat-buddy-api` `/theme-week` endpoint (mirroring
  flash-sale's pattern, with a `theme_weeks` table and a write side this time).
  The user then decided against storing theme-week schedules server-side at all,
  so that whole piece (entity/migration/controller/module) was dropped — never
  pushed, so it left no trace in `compton-apps`. The admin now enters a plain
  start/end **date** (no time-of-day — `/config/admin/themeweek`, an `<input
  type=date>` pair) directly on the device, persisted in `ConfigManager`
  (`themeWeekBirthdayStartDate`/`EndDate`, packed `YYYYMMDD`) and evaluated every
  `loop()` tick against the device's own NTP-synced clock — no network call
  involved at all, works offline, and actually *reduced* flash usage versus the
  network-polling version.
- **Theme-exclusive cosmetics** — the party hat (`ACCESSORIES[]`), birthday
  balloon sunglasses (`GLASSES[]`), and the "Birthday" room theme (`ROOM_THEMES[]`)
  are appended to the end of their catalogs but are never store-purchasable: store
  rendering, the purchase-lookup handler, and the "new store items!" badge all
  bound themselves to a `*_STORE_COUNT` constant (count of real, purchasable
  entries) rather than the catalog's full count, so the theme-exclusive entries
  never show up as buyable and never trip the badge. The dressing room needed *no*
  changes at all — it already only lists owned items, so once
  `applyThemeWeekCosmetics()` sets the owned bit, the existing equip/unequip UI
  just works, letting the user freely swap them out mid-week without any special
  casing.
- **Apply/revert transition**: `checkThemeWeekTransition()` compares the local
  date range against `activeThemeWeekKey` (what's currently applied) every tick.
  On day one it grants + force-equips the three items and snapshots whatever room
  theme was equipped beforehand (`preThemeWeekRoomTheme`). At the end of the
  range it clears the three owned bits and restores that snapshot — deliberately
  *not* touching `equippedAccessory`/`equippedGlasses` on revert, since
  `equippedAccessoryIndex()`/`equippedGlassesIndex()` already fall back once the
  owned bit clears; only the room theme needed an explicit restore, since its
  fallback picks "lowest owned theme," not "what the user had before."
- **A cupcake stuffy was tried and dropped**: the first cut of "birthday fun"
  used a 4th theme-exclusive item, a cupcake stuffy (own catalog entry in
  `STUFFIES[]`, 4 draw poses). On real hardware it was reported hard to see —
  root cause was pastel-on-pastel: the stuffy's wrapper/frosting colors were
  nearly identical to the Birthday room theme's own pale-pink backdrop
  (`0xFCF3`), since stuffies only ever render against the equipped room theme
  (the night "peek" scene's backdrop, not a fixed black). Fixed once (saturated
  colors + a `C_DARK` outline), but the user then decided to drop the cupcake
  entirely in favor of the balloon sunglasses instead — simpler (one catalog
  slot, no 4-pose art), and the same contrast lesson carried over directly into
  its design (bold single-color balloon lenses, no pastels, no fine internal
  detail).
- **Contrast is a recurring hazard for anything drawn on the animal zone**: the
  same pastel-vs-birthday-backdrop bug also hit the pre-existing "thirsty"
  water-drop indicator (drawn directly onto whatever room theme is equipped,
  same as every stuffy/accessory) — fixed the same way, a `C_DARK` outline
  added generically (not birthday-specific), so it holds up against any future
  room theme, not just this one pale one. Also had to nudge its position after
  the balloon sunglasses shipped, since the two ended up geometrically
  overlapping at the original coordinates.
- **Local testing**: no `cat-buddy-api` dependency anymore, so nothing to stand
  up — verified entirely through the device's own admin form. Real-hardware
  validation: `curl -X POST /config/admin/themeweek/set` with `start`/`end` form
  fields (same as a browser submission) → confirmed via
  `/config/backup/export`'s raw config JSON that apply/revert both fire
  correctly and immediately (no waiting on a poll interval), including edge
  cases (a same-day range, an already-past range immediately reverting on
  submit).

## Theme Weeks — Halloween Theme (COM-379, 2026-10-07)

The second theme week, built on the DIY-108 mechanism. It's on from **Oct 24 00:00 to
Nov 1 00:00 local time, every year**, with no setup, and reverts on its own afterwards.

- **Cosmetics** (all exclusive, appended past `*_STORE_COUNT`):
  - **Haunted Night** room theme: a deep purple sky with a few faint stars and a big orange
    moon top-left. The moon stays clear of the level medal and points column. Three black
    bats (one across the moon), a dark hill along the floor, and a lit jack-o'-lantern in the
    bottom-left corner.
  - **Witch Hat**: a black cone with a bent tip and an orange band with a yellow buckle. It has
    a 1px lavender outline, so it reads against the dark sky and on a black cat.
  - **Candy Corn Sunglasses**: yellow/orange/white point-down lenses with a charcoal outline.
    The eye rect is repainted with fur color first, so no sclera peeks out beside the narrow
    tip. On tabby/calico cats this covers the head pattern in that rect, the same as a blink.
  - **Jack-o'-lantern**: night-only at first, hidden behind the Play button by day. It has shown
    all day since COM-887 moved the buttons out of the scene.
  - **Oct 31 only**: a small white ghost on the left side of Haunted Night, in open sky
    below the moon. It's plain backdrop art, not an animation. It first sat on the right, but on
    hardware the Water button (in the scene until COM-887) covered it. Placement has to avoid
    every animal-zone overlay, not just the cat: the cat's name, the boredom "Zz" marks (x 48–70 on the left), the sparkle ring and the badge
    column. The moon was shrunk to r20 for the same reason, to keep it clear of the Zz.
    `checkThemeWeekTransition()` forces one backdrop repaint when it appears or disappears.
- **A stuffy was deliberately skipped.** The card offered a pumpkin or ghost stuffy, but a
  stuffy needs four poses (peeking/full/held/held-peeking). That's roughly 4× the art and
  flash, and the same complexity the cupcake was dropped for in DIY-108.
- **Admin override** on `/config/admin/themeweek`, persisted as `themeWeekHalloweenMode` and
  included in backups:
  - **Auto** (default): uses the Oct 24–31 dates.
  - **Preview**: forces the full Oct 31 look, ghost included, on any date, for on-device
    checks before the 24th. It stays on until switched back.
  - **Off**: skips Halloween entirely.
- **Overlap: Birthday wins.** `desiredThemeWeekKey()` picks birthday, then halloween, then
  none. When the desired key differs from `activeThemeWeekKey`, it reverts the old theme and
  then applies the new one. Because the revert restores `preThemeWeekRoomTheme` first, a
  Birthday→Halloween hand-off still ends on Nov 1 with the user's original room theme, not the
  Birthday backdrop.
- **Exclusive-entry indexing changed.** DIY-108 assumed one exclusive entry per catalog
  (`*_STORE_COUNT = *_COUNT - 1`, and the item index equal to `*_STORE_COUNT`). Each catalog
  now subtracts the size of its exclusive block (2), and apply/revert use named indices
  (`ACCESSORY_IDX_*`, `GLASSES_IDX_*`, `ROOM_THEME_IDX_*`) looked up by key in
  `themeWeekItems()`. The `*_STORE_COUNT` values themselves didn't change, so the "new store
  items!" badge isn't affected. Party-hat/balloon/birthday indices are unchanged too, so a
  device upgraded mid-Birthday reverts correctly.
- **Flash** (`pio run` size report):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,285,205 B | 1,289,869 B | +4,664 B | 98.1% → **98.4%** (~20.9KB left) |
| `freenove-s3` | 1,241,957 B | 1,246,597 B | +4,640 B | 37.2% → 37.3% |

  `cyd` is now very close to full. The next feature on that board will most likely need to
  trim something first.

## Legendary Items — Hogwarts Crest & Sorting Hat (COM-382, 2026-10-07)

The first two **legendary**-tier store items, and a new cosmetic slot. A mockup of both items,
on every fur colour and room theme with the store listing, is in the COM-382 Artifact.

- **Legendary tier.** `STORE_COST_LEGENDARY = 350`, shared with COM-375 to COM-378. It started
  at 1000, but the user cut it to 350 after the first device flash: still the top tier, just above
  Pikachu/Eevee at 300. No existing item costs 350 or more, so only legendary items get the tag. The new
  `storeItemTags(baseCost, cost)` helper adds a gold **★ LEGENDARY** tag to any store row priced
  at that tier or higher, plus the existing 🔥 SALE tag while a flash sale is active. It replaces
  eight copies of the SALE markup, one per store section, so the later legendary cards get the
  marker for free. Both items use `flashSalePrice()` like every other item.
- **New chest-badge category (`BADGES[]`)**, a fourth worn slot beside the head
  (`ACCESSORIES[]`), the face (`GLASSES[]`) and the right arm. It uses the same model as glasses:
  - **Config:** `ownedBadges` (uint8_t bitmask), `equippedBadge` and `seenBadgeCount`, saved as
    `badges`/`badgeEquipped`/`seenBadges`. Backups pick them up through the shared
    `toJson()`/`fromJson()`, and an older config or backup simply owns no badges.
  - **Store and dressing room:** a "Badges - Chest" section in the store, the purchase and
    rollback branch, and a dressing-room radio with None. `BADGE_STORE_COUNT` feeds
    `hasNewStoreItems()`, and the ids go into `collectStoreItemIds()`, so the uniqueness check
    and the flash-sale id check cover them.
  - **Resolver:** `equippedBadgeIndex()` works like the glasses resolver, so a new purchase is
    equipped automatically.
- **Hogwarts Crest**: a 21×25 px shield with a C_DARK outline. It is quartered red, green, blue
  and yellow around an outlined gold plate with an "H". It is drawn last in `drawCat()`, over the
  tabby/calico body pattern and with the celebration bounce, at x cx−10..+10, y cy+6..+30. That
  is clear of the paws, a held stuffy (which starts at cx+29), a held toy (which starts at
  cx+24), the sparkle ring and every button. In the sleep scene it is drawn again after the
  blanket, so it reads as pinned to the blanket (the user's choice over hiding it).
  - **Hunger lines move.** The tummy rumble lines normally sit exactly where the crest goes, and
    their fur-colour erase would punch through it. With a badge equipped, `drawHungerLines()`
    moves them below the shield (cy+33/+38/+43, 5 px apart instead of 8).
- **Sorting Hat** (`ACCESSORIES[]`): a patched charcoal hat (shipped brown, recoloured by COM-447,
  below) with a wide, droopy brim and a cone crumpled at a kink. The tip flops to the left, and a
  face is creased in (brow folds and a seam mouth). It has a 1px grey outline and no band or
  buckle, so it reads differently from the black, right-bending witch hat.
  - **Placement:** the brim sits low on the brow (cy−57), which buys extra height under the
    cy−87 apex limit. The brim's lowest row is cy−52, above the blink rect (cy−50).
  - **Size:** the user asked for it a little bigger than the first mockup. It is now 65 px
    wide, against the witch hat's 55 px, and as tall as the zone allows.
- **Accessory indexing changed again.** The Sorting Hat is **appended after** the party/witch
  hats (index 12), not inserted before them. Ownership is an index-keyed bitmask, so shifting
  the theme-week hats would hand their bits to a different item on a device, or in a backup,
  that owned one mid-theme-week.
  - The purchasable accessories are therefore no longer a contiguous prefix. Store rendering and
    purchase iterate the whole catalog and filter with `isStoreAccessory()`. Its invariant is
    **store-purchasable ⇔ cost > 0**: theme-week exclusives must be cost 0 (a `static_assert`
    checks the party and witch hats), and every real store item must cost more than 0.
  - `ACCESSORY_IDX_PARTY_HAT`/`WITCH_HAT` are now fixed at 10 and 11, rather than derived from
    `ACCESSORY_STORE_COUNT`.
  - `ACCESSORY_STORE_COUNT` is now counted from that same invariant (`countStoreAccessories()`,
    which gives 11) instead of a hand-maintained subtraction, so the "new store items!" flash
    fires once for the hat, and once for the new badge section. These two points came out of
    the pre-PR independent review.
- **Flash** (`pio run` size report):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,289,869 B | 1,293,177 B | +3,308 B | 98.4% → **98.7%** (~17.1KB left) |
| `freenove-s3` | 1,246,597 B | 1,249,869 B | +3,272 B | 37.3% → 37.4% |

  This covers the new category plumbing, both pieces of art and the marker, offset by sharing
  the SALE markup. About 17.1KB of headroom is left on `cyd` for COM-375 to COM-378. If that runs
  short, the first candidates to trim are the long per-section `String` HTML builders in
  `handleConfigStoreGet()`/`handleConfigDressGet()`, which repeat the same row markup in every
  section and could share one row builder.

## Legendary Room Theme — Hogwarts at Night (COM-378, 2026-10-07)

The third legendary item and the first legendary room theme: a navy sky with Starry Night's star
field and a small moon, and a black castle silhouette standing on the Black Lake. It has a
crenellated curtain wall, a great hall with two keep towers behind the cat, two tall towers in
the gaps on either side of the cat, and two turrets nearer the screen edges,
with 20 warm windows. A mockup with both animations is in the COM-378 Artifact.

- **Price and store.** It reuses `STORE_COST_LEGENDARY` (350), so it gets the ★ LEGENDARY tag from
  `storeItemTags()` and goes through `flashSalePrice()` like every row. The label is gold
  (`#E8B030`, the crest's gold).
- **Room theme indexing changed, same as COM-382's accessories.** The theme is appended after the
  Birthday/Haunted Night theme-week entries (index 11), so `ROOM_THEMES[]`' purchasable entries
  aren't a contiguous prefix any more. `isStoreRoomTheme()` (store-purchasable ⇔ cost > 0) now
  filters the store listing and the purchase lookup. `ROOM_THEME_STORE_COUNT` is counted from it
  (10, so the "new store items!" flash fires once), and `ROOM_THEME_IDX_BIRTHDAY`/`HAUNTED_NIGHT`
  are fixed at 9 and 10, with a `static_assert` that both cost 0. Ownership, equip, backup and
  restore already went through the full catalog and the `uint16_t` bitmask, so they needed no
  change.
- **The lake is the sky colour on purpose.** The "Zz" marks and the points text print over a box
  of the theme's `bgColor` (so did the cat's name, which sits on the lake, until COM-887). With the lake and sky
  both `C_HOGWARTS_SKY` there are no boxes. The castle art also stays out of the right-hand "Zz"
  box (x 188–210, y 164–178) and the badge column's text (x≥168, y<112).
- **Animations** (`updateHogwartsNightAnim()`, called every awake `loop()` tick):
  - *Window flicker:* every 6–15 s one of 8 windows goes dark for 1–3 s.
  - *Shooting star:* every 1–3 min a streak crosses the top-left sky in 9 frames (about 0.5 s).
  - Both repaint only their own pixels through `zoneFillRect()`, so they're limited to spots
    nothing is drawn over while they run. The flicker windows are in the tall towers
    (x 56–69 and 171–184) and in the turret tops, where no cat art or overlay is drawn. The
    right-arm clear rect does cover part of the right tower, which is safe because the backdrop
    redraw reads the window state. The star's path is above the moon and the left "Zz", left of
    the cat's main clear rect.
  - `drawHogwartsNightBackground()` reads the animation state (`hogwartsDarkWindow`,
    `hogwartsStarFrame`), so the many small erases elsewhere in the zone never bring back a dark
    window or wipe a star mid-flight.
  - The state resets while another theme is equipped. The animations pause in the sleep-window
    peek scene: a star already in flight is dropped there, with one full backdrop repaint.
- **Flash** (`pio run` size report):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,293,149 B | 1,294,077 B | +928 B | 98.7% → **98.7%** (~16.6KB left) |
| `freenove-s3` | 1,249,841 B | 1,250,781 B | +940 B | 37.4% → 37.4% |

  It's cheap because the stars reuse Starry Night's table, and the towers and windows are small
  data tables drawn by two loops.

## Build-Config Flash Diet (COM-386, 2026-10-07)

An audit of the `cyd` image found the build config, not our own code, held the easiest
headroom. The changes below are build-config only, applied to both envs in `platformio.ini`,
and nothing on screen changes:

- **Unused TFT_eSPI fonts dropped** (~12.6KB): `LOAD_FONT7`, `LOAD_FONT8`, `LOAD_GFXFF` and
  `SMOOTH_FONT`. Every `drawString`/`textWidth` call uses font 1, 2, 4 or 6 only. Re-add the
  matching flag before drawing with any other font, because an unloaded font maps to TFT_eSPI's
  empty `chrtbl_null` entry and draws nothing, rather than failing the build.
- **`CORE_DEBUG_LEVEL=0`** (~30.8KB): removes the Arduino core/WiFi/HTTP/FS `log_e` strings
  (the prebuilt default is ERROR). The firmware's own `Serial.print` output is unaffected.
- **`WM_NODEBUG`** (~18.7KB): removes WiFiManager's serial debug output.
- **`-Wl,--wrap=mbedtls_strerror` / `-Wl,--wrap=esp_err_to_name`** (~22.6KB):
  `src/link_stubs.c` replaces mbedtls' `error.c` table with a stub that prints the numeric
  code (e.g. `mbedtls error -0x7280`), and esp-idf's error-name table with one that names
  only the generic `ESP_ERR_*` codes (0x101–0x10C). Other codes read `UNKNOWN ERROR`, or the
  WiFi/flash range. The esp-idf stub returns string literals only, never a buffer, because
  callers rely on the original's static lifetime and reentrancy (two calls in one log line,
  ISRs, early boot). `ESP_ERROR_CHECK` panics still print the hex code alongside the name.

- **Flash** (`pio run` size report, dev build):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,293,557 B | 1,209,429 B | −84,128 B | 98.7% → **92.3%** (~99KB left) |
| `freenove-s3` | 1,250,189 B | 1,162,993 B | −87,196 B | 37.4% → 34.8% |

  Measured on top of COM-378 with `RELEASE_VERSION=dev` and an empty token. A release build's
  longer version and token strings add a few hundred bytes, which is why COM-378's own
  figure above reads 1,294,077 B.

The next candidates, measured in the audit but deliberately left out of this card, are a
shared row builder for the store/dress handlers (COM-387, ~4.5KB measured for the GET pages
alone), deflate-compressing the config HTML (~11KB, estimate), dropping `-fstack-protector`
(~11–14KB, at the cost of stack-overflow detection), and, as a last resort, the
`min_spiffs.csv` partition layout (a 1.875MB app slot). That last one needs a USB/web reflash
of every `cyd` device, wipes the LittleFS config unless the user backs it up first, and needs
`generate_release.py`'s LittleFS-offset lookup fixed.

## Store & Dressing Room Handlers Table-Driven (COM-387, 2026-10-07)

A flash diet from the cyd-clock flash audit (items F and H). Every page renders the same HTML and
every form submit is handled the same as before. The one deliberate behaviour change is in
`ConfigManager::save()` (see below).

- **One category layer over the eight catalogs.** `ItemCategory` (`ITEM_STUFFY` … `ITEM_TOY`, in
  store-section order) plus `catalogEntry()` (id, label, web colour, base cost), `isStoreItem()`,
  `ownedItems()`/`setItemOwned()`, `equippedItemField()` and `findCatalogIndex()`. They are plain
  switches rather than templates, so nothing gets instantiated once per catalog struct.
- **Store page:** one loop over the categories through `appendStoreRow()`/`appendStoreItemRow()`
  replaces the eight per-catalog loops and the old `storeItemTags()`/`storeItemAction()`/
  `storeItemActionStuffy()` helpers. The Right Arm Slot row goes through the same row builder.
- **Store purchase:** the eight-deep nested id lookup is one loop over the categories, and the
  purchase and save-failure rollback are one branch each (stuffy 2nd copy, right arm slot, or
  "set owned bit, auto-equip unless it's a toy").
- **Dressing room:** `appendPickRadio()` renders every radio option. `buildPickGroup()` covers
  blanket, room theme, accessory, glasses and badge, and `appendStuffyRadios()` is shared by the
  left-arm and right-arm pickers. On submit, `applyEquipField()` handles the six single-slot
  fields, and the stuffy/toy id lookups use `findCatalogIndex()`.
- **`loadPage()`** replaces the 13 copies of the `%%STYLE%%` substitution.
- **ConfigManager `load()`/`save()` go through a `String`** instead of passing ArduinoJson the
  `fs::File` stream, so only the String reader/writer (already needed by backup import/export)
  is compiled in. `save()` now also returns false on a short write, e.g. a full filesystem
  (**COM-388 correction: on device this check never fired**; see the next section).
  Before, it reported success, so a store purchase on a full filesystem now rolls back with
  "Purchase failed to save" instead of claiming success. That rollback now also restores the
  slot the purchase auto-equipped. On master it was left pointing at the unowned item, and the
  resolver then fell back to the lowest-owned one, which the next save persisted. Master had the
  same gap, but its save never reported failure, so the path was unreachable there.
- **Verified identical on a host harness** (not committed): master's and this branch's
  `main.cpp` and `ConfigManager.cpp` were both compiled for x86 against stub Arduino/WebServer/LittleFS
  headers and the real ArduinoJson, then driven through the same seeded scenario matrix. The
  matrix covers every `loadPage()` GET page, 600+ random store/dress GET states, every catalog
  entry equipped in turn (including Hogwarts at Night and the Sorting Hat), and store purchases
  of every item id from 120 states, each with and without a save failure. It also covers 6,000
  random dressing-room submits plus equip/unequip of every entry. The two 46 MB transcripts
  (status, headers, body, persisted config) were byte-identical. Five deliberately injected
  bugs were all caught. Backup export/import, save/load round-trips and files written by either
  version loading in the other all matched. The short-write check fails on master and passes here.
  After the equip-slot rollback fix, the harness also checks that every failed-save purchase leaves the
  config exactly as it was: all 2,104 do here, against 1,712 that differ on master. Those
  failed-save cases are now the only lines where the two transcripts differ.
- **Flash** (`pio run` size report, dev build, on top of COM-386):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,209,477 B | 1,196,801 B | −12,676 B | 92.3% → **91.3%** (~111KB left) |
| `freenove-s3` | 1,162,993 B | 1,150,021 B | −12,972 B | 34.8% → 34.4% |

  Measured before COM-386 landed (on COM-378), it saved about the same: −12,924 B on `cyd` and
  −12,868 B on `freenove-s3`.

  The audit estimated 6.5–8.5KB. Sharing the dressing-room radio builder with the stuffy and
  right-arm pickers, and `loadPage()`, account for the rest. Deflate-compressing the served HTML
  (about 11KB, audit item I) is still open as a follow-up.

## Atomic Config Save (COM-388, 2026-10-07)

- **COM-387's short-write detection didn't work on device.** `fs::File` on this core is a
  fully-buffered stdio `FILE*`, and config.json is ~1KB. Arduino's own 4KB `setvbuf` is skipped for
  LittleFS because esp_littlefs reports a `st_blksize`, and newlib then sizes the buffer from that
  (the 4KB block size). So `write()` only fills the buffer and always reports every byte. The real write, and its failure on a full filesystem,
  happens in `fclose()`, and `File::close()` returns `void`, so the error is lost. Before this fix,
  `save()` reported success on a full filesystem, the store and backup rollbacks never ran, and the
  file was left truncated. The host harness reproduces it on master's code: with zero free space,
  `save()` returns true, and the next boot loads defaults.
- **`save()` is now write-temp, verify, rename.**
  1. Write `/config.json.tmp`.
  2. Close it, reopen it and read it back. It must match the serialized JSON byte for byte; this
     check is what actually catches a full filesystem.
  3. `LittleFS.rename()` it over `/config.json`.

  `/config.json` is never opened for writing, so it always holds the last good save. esp_littlefs
  1.14.1 (in this Arduino core) replaces an existing destination in a single littlefs commit and
  refuses only while either file is open, so there's no remove-then-rename window. On failure the
  temp file is removed and `save()` returns false.
- **`load()` falls back to the temp file.** It only reads `/config.json.tmp` when `/config.json` is
  missing or doesn't parse. That covers a first-ever save cut before its rename, or a file
  truncated by older firmware. A partial JSON object can't parse, so a temp file that parses is
  complete. It then gets renamed into place. A stale temp file next to a good config is deleted at
  boot.
- **Free space:** a save needs room for the new copy (~1KB) alongside the old one. If it doesn't
  fit, the save fails cleanly and the old config stays.
- **Backup restore and both resets now roll back too.** `handleConfigBackupPost()` snapshots
  `AppConfig` before `importBackupJson()` and restores it if `save()` fails (`?err=save`), like the
  store purchase rollback. `handleConfigResetPost()` does the same around `resetToDefaults()`, and
  `handleConfigBadgesResetPost()` restores `totalXp`. Before, a failed save left the change live in
  memory while the page reported failure, and the next unrelated save would have persisted it.
  These error branches were effectively unreachable on device until the read-back made `save()`
  report a full filesystem.
- **Verified on a host harness** (not committed): the real `ConfigManager.cpp` and ArduinoJson,
  compiled for x86 against stub `Arduino.h`/`LittleFS.h`. The fake LittleFS commits data only at
  close, loses bytes past capacity silently at close, and renames atomically. It also injects a
  failure, a power cut before or after the operation, or a torn close at every FS operation of a
  save. That's 136 cases across saving over an existing config and a first-ever save. After each
  one plus a reboot, the config is exactly the old one or the new one. It's never defaults, and
  never the old one after `save()` returned true. The run also covers:
  - a full filesystem and zero free space
  - a stale or partial temp file at boot
  - the temp-file fallback
  - a backup import, a full reset or a badges XP reset followed by a save failure at every
    operation, which leaves both the in-memory and on-disk config unchanged

  Master's `ConfigManager.cpp` fails 19 of these checks.
- **On device (`cyd`):** the existing config loaded unchanged after flashing. Restoring a backup
  with points +1, which runs a full temp-plus-rename save over the existing file, persisted across a
  reset. Restoring the original backup then brought the config back byte-identical to the
  pre-flash export (setupComplete=true). A full filesystem wasn't reproduced on hardware.
- **Flash:** +1,672 B on `cyd` (1,196,849 → 1,198,521 B, 91.3% → 91.4%).

## Sorting Hat Recoloured Black (COM-447, 2026-10-16)

- The Sorting Hat is now charcoal instead of brown, to match the films' hat. Only its colours
  changed: `C_SORTING_HAT` 0x39E7 (~#3c3c3c body), `C_SORTING_HAT_PATCH` 0x2104 (~#202020 flank
  and brim fold) and `C_SORTING_HAT_LINE` 0x7BCF (~#787878). The store/dressing-room label colour
  went from `#C8955A` to `#A8A8A8`. Id, index, price and shape are unchanged, so owners keep it.
- **Why a grey rim:** most backdrops behind the hat are near-black (no theme, Starry Night, 6-7,
  Hogwarts at Night, Haunted Night, Midnight, Twilight), and so is the black cat. The old brown
  fill was what separated the hat from them. The existing outline pass and the crumple/face
  creases share `C_SORTING_HAT_LINE`, so making it a mid grey gives the hat a rim on dark themes
  and lighter creases that read on the charcoal. The user picked it over a darker `#5a5a5a` rim,
  whose face creases went faint at 1×, from a rendered mockup of both on every dark theme.
- It stays distinct from the witch hat (pure black, lavender rim, orange band, tip bending right).

## Gryffindor Badge (COM-448, 2026-10-16)

A second legendary chest badge, appended to `BADGES[]` after the Hogwarts Crest as
`{"gryffindor_badge", "Gryffindor Badge", STORE_COST_LEGENDARY, "#E04848", drawGryffindorBadge}`.
The user picked it from three candidates (lion rampant, lion head, roundel) in the COM-448 mockup
Artifact.

- **Art:** a 21×25 px shield in the crest's box (x cx−10..+10, y cy+6..+30). It has a C_DARK
  outline, a gold rim (`C_CREST_GOLD`, 2 px around the point), a scarlet field (`C_CREST_RED`) and
  a 13 px gold lion rampant facing left, with a dark eye pixel and a tufted tail clear of its
  back. The square-topped shield with a rounded point, one field and a big lion keep it distinct
  from the crest's quartered, sharp-pointed shield at 1×. No new colours.
- **Drawing:** `GRYFFINDOR_SHIELD_INSET[]` (each row's inset) drives one outline/rim/field
  `drawFastHLine` per row, and `GRYFFINDOR_LION[]` is one 13-bit mask per row, painted as runs.
  No bitmap asset.
- **No logic change.** This is the first slot with two badges, but every badge path was already
  catalog-driven: the store section, the purchase handler, the dressing-room radio group
  (`buildPickGroup()`), `applyEquipField()`, the "new store items!" flash (`seenBadgeCount` vs
  `BADGE_STORE_COUNT`, so crest owners see it once), the sleep-scene redraw over the blanket and
  the moved hunger lines. `equippedBadge` holds one index, so buying the badge equips it and
  picking either badge in the dressing room replaces the other. The crest keeps index 0, so its
  owners keep their bit and their choice.
- **Store label:** a lifted scarlet (`#E04848`) that reads on the dark store cards and doesn't
  match the crest's gold label. At 350 it gets the ★ LEGENDARY tag automatically.
- **Flash:** +472 B on `cyd` (1,198,865 → 1,199,337 B, 91.5%).

## Legendary Room Theme — Haunted Pumpkin Patch (COM-503, 2026-10-28)

The second legendary room theme and the first limited-time store item. The scene has a
purple-black sky with faint stars and a big orange full moon top-left, a crooked haunted house
(a leaning roof and chimney, a tower with a bent spire, three lit windows) silhouetted in front of
the lower moon, black hills along the floor with low fog wisps, and a row of jack-o'-lanterns. It
was the "flickering jack-o'-lantern eyes" idea in `STORE_IDEAS.md`.

- **Catalog.** Appended to `ROOM_THEMES[]` as
  `{"pumpkin_patch", "Haunted Pumpkin Patch", STORE_COST_LEGENDARY, C_PUMPKIN_PATCH_SKY, drawPumpkinPatchBackground, "#FF9A1F"}`.
  It's index 12 (`ROOM_THEME_IDX_PUMPKIN_PATCH`), so the ★ LEGENDARY tag comes from the price, and
  `ROOM_THEME_STORE_COUNT` becomes 11, which fires the "new store items!" flash once.
- **Sold only in October.** `isPumpkinPatchOnSale()` is true from Oct 1 to Oct 31 local time, or
  any time the Halloween theme week is in Preview mode (for on-device testing). It's false while
  the clock hasn't synced. `isStoreItem()` checks it for this one theme, which covers both the
  store listing and the purchase lookup (`findCatalogIndex(..., storeOnly=true)`), so a posted
  `item=pumpkin_patch` outside October is rejected as "Unknown item". The dressing room, the
  equip handler and backup/restore never call `isStoreItem()`, so a bought copy stays equippable
  all year. The constexpr `isStoreRoomTheme()` and its count are unchanged. Outside October, the
  "new store items!" flash on a fresh install still counts the theme, and the next store visit
  clears it even though the theme isn't listed.
- **Kept past a theme week.** It's on sale during the Halloween week (Oct 24–31), and buying it
  then equips it over Haunted Night. `revertThemeWeekCosmetics()` used to put back the pre-week
  snapshot no matter what, which would have switched it off on Nov 1. It now restores the snapshot
  only while the theme-week backdrop is still equipped, so any theme the user picked during a week
  stays.
- **No out-of-season flash sale.** `isKnownStoreItemId()` treats `pumpkin_patch` as unknown while
  `isPumpkinPatchOnSale()` is false, so a sale on it outside October is skipped, not announced
  with a "SALE!" flash for an item the store doesn't list.
- **Flat sky where text prints.** The cat's name strip (everything below `PUMPKIN_PATCH_MIST_Y`),
  both "Zz" columns and the badge column stay plain `C_PUMPKIN_PATCH_SKY` (the bgColor), for the
  same box-free text reason as Hogwarts' lake. Under the black ground the strip reads as purple
  mist. The moon and house stay left of x=48, and every hill crest is below y=134.
- **Lanterns.** `PUMPKIN_PATCH_LANTERNS[]` holds two small (15×13) lanterns in the only floor gaps
  nothing is ever drawn over (x 55–69 and 170–184, which they fill, under the side sparkles, above the name strip),
  and two big static ones in the bottom corners. The corner ones were only drawn in the sleep-window
  peek scene while the care buttons sat there; they show all day since COM-887.
- **Animations** (`updatePumpkinPatchAnim()`, called every awake `loop()` tick right after
  `updateHogwartsNightAnim()`):
  - *Flicker:* each small lantern gutters on its own timer, dim (`C_PUMPKIN_FACE_DIM`) for
    80–400 ms and then lit (`C_CANDLE_GLOW`) for 0.8–4 s. The dim and lit faces cover exactly the
    same pixels, all on the pumpkin's body, so a switch just redraws the face
    (`drawJackOLanternFace()`) without any erase, and there's nothing to tear.
  - *Bat:* every 30–60 s (the first one 10–30 s after the theme is equipped or the peek scene
    ends) a bat flaps up across the moon and out through the top of the zone. That takes 17
    frames at 120 ms each (about 2 s; 11 before COM-887's taller zone), alternating `drawBat()` and `drawBatWingsDown()`.
    Each frame repaints one rect covering the old and new bat through `zoneFillRect()`. The path
    keeps the wingtips left of x=48 while level with the left "Zz" marks, and well clear of the
    cat's clear rect.
  - `drawPumpkinPatchBackground()` reads the state (`pumpkinDimMask`, `pumpkinBatFrame`), so other
    partial erases agree with it. The state resets under any other theme, and the peek scene drops
    a bat in flight and relights every face with one full backdrop repaint.
- **Flash** (`pio run` size report):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,199,321 B | 1,201,105 B | +1,784 B | 91.5% → **91.6%** |
| `freenove-s3` | 1,152,557 B | 1,154,293 B | +1,736 B | 34.5% → 34.5% |

## Store Section Menu (COM-506, 2026-10-28)

The store was one long page with all nine sections stacked, which took a lot of scrolling on a
phone. It's now a menu plus one page per section.

- **One route.** `/config/store` is the menu: the balance, the cheat easter egg (7 taps on the
  "Store" heading, unchanged) and one `.nav` button per `STORE_SECTIONS[]` entry.
  `/config/store?s=<key>` serves that section through a single `CONFIG_STORE_SECTION_HTML`
  template, with a back link to the menu. An unknown key falls back to the menu. Keys:
  `cat_colors`, `stuffies`, `blankets`, `room_themes`, `head`, `glasses`, `badges`, `toys`,
  `right_arm`.
- **`STORE_SECTIONS[]`** replaces `STORE_ITEM_PLACEHOLDERS` and the nine `<h3>` blocks. Each entry
  is a key, title, optional note ("Night only." for blankets) and its `ItemCategory`, with
  `ITEM_RIGHT_ARM_SLOT` (a non-catalog value past `ITEM_CATEGORY_COUNT`) for the Right Arm Slot. A
  `static_assert` requires one section per catalog, and a non-catalog section such as
  Combos (COM-507, `ITEM_COMBO`) gets its own value too. Its order is the menu's order, so
  Combos comes first. Rows still come from `isStoreItem()` + `appendStoreRow()`,
  so the theme-week filters, October-only Haunted Pumpkin Patch, flash-sale price and
  ★ LEGENDARY / SALE tags are unchanged.
- **Purchases stay on their section.** The purchase form is unchanged: `handleConfigStorePost()`
  already resolves the item's category, and `redirectToStoreSection()` sends every result
  (`saved`, `err=owned|funds|save`) to that section's page. The welcome and cheat redirects still
  land on the menu.
- **SALE on the menu.** `storeSectionHasSale()` marks the section whose store items include the
  active flash sale's item, using the same store-only `findCatalogIndex()` lookup as purchases.
- **Any store page** (menu or section) still stamps the "seen" counts that clear the on-device
  "new store items!" flash.
- **Size:** flash +1,012 B on `cyd` (91.6% → 91.7%) and +1,100 B on `freenove-s3`; static RAM
  unchanged. Each request now builds one section's rows instead of all nine, so the page String
  is much smaller.

## Sylveon Stuffy (COM-268, 2026-10-28)

A ninth stuffy, appended to `STUFFIES[]` after Eevee as
`{"sylveon", "Sylveon", STORE_COST_SYLVEON, drawSylveonPeeking, drawSylveonFull, drawSylveonHeld, drawSylveonHeldPeeking}`.
`STORE_COST_SYLVEON` is 300, the same licensed-character tier as Pikachu and Eevee, so it gets no
LEGENDARY tag. The art was tuned with the user against the official artwork, the Pokémon HOME
render and the game sprite, through a pixel-accurate canvas mockup (a JS port of the draw calls)
and a device flash.

- **Shape.** Sylveon is an Eevee evolution, so it reuses Eevee's 10 px head, ear triangles, slot
  anchors and body, with all-fixed colours (no accent): white face and body (`C_SYLVEON`), pink
  ears, widow's-peak tuft, slim tail and feet (`C_SYLVEON_PINK`), blue inner ears (`C_SYLVEON_BLUE`).
- **Eyes** are tall egg-shaped blue ellipses with a 1×2 white glint and no pupil. The first pass
  had black pupils, which the user found creepy.
- **Feelers.** One per side of the face (`drawSylveonFeeler()`): a 2 px ribbon, white, then pink,
  then blue out to a round blue tip. The outer one starts under a pink head bow with a blue knot on
  the side away from the cat and trails outward; the inner one hangs almost straight down the
  cheek, between the body and the tail, because angled outward its tip landed on the tail. Both
  start at the face edge: rooted on the white face, the white stretch vanished and a feeler read
  as a floating blue dot. The head bow sits on the face edge, not the ear base, because a pink bow
  on the pink ear disappeared.
- **Neck bow.** A pink bow under the chin (`drawSylveonBow()`) replaces Eevee's ruff.
- **No logic change.** The store, dressing room and "new store items!" flash all loop over
  `STUFFY_COUNT`; nine stuffies stay inside the `uint16_t` `ownedStuffies` mask.
- **Right-arm ghosting.** In the day scene `drawAnimal()` clears only `CAT_CX ± 50` each frame,
  and the right-arm pose's outer feeler and bow wing reach x 170..183, so the Celebrate bounce
  (±3 px) left blue/pink ghost pixels beside the cat. `drawSylveonHeld()` now first repaints a
  15×24 backdrop strip there (x 170..184), covering the previous frame's bounce. The strip stays
  clear of the badge column's right-aligned text and the right-side "Zz" marks (x 188+).
- **Night-pose leftovers.** The night poses reach past that clear too (left slot to x ~55, right
  peeking to ~185), and leaving the peek scene only set `dirty.animal`, so outside Haunted Pumpkin
  Patch (which already forced a full repaint there) those feeler/bow pixels stayed on the day
  screen. Every `peekingAsleep` transition now sets `dirty.animalBg` too: one full backdrop
  repaint per transition, which also cleans up any other stuffy art past `CAT_CX ± 50`.
- **Known, accepted:** during Happy/Celebrate the right sparkle's clear box (x 171..179,
  y 113..121) clips the middle of that same outer feeler, so only its blue tip shows for those few
  seconds. Any outward feeler on that side crosses the box, and the next idle redraw restores it.
- **Flash:** +1,560 B on `cyd` (1,202,117 → 1,203,677 B, 91.8%), +1,528 B on `freenove-s3` (1,155,393 → 1,156,921 B, 34.6%), on top of COM-506.

## Store Combos (COM-507, 2026-10-28)

A Combos section is the first button on the store menu (`/config/store?s=combos`). A combo sells
several existing items in one purchase at about 20% off their combined price.

| Combo | Items | Full | Combo |
|---|---|---|---|
| Cozy Starter | Teddy Bear, Cream blanket, Cream Bow, Amber room | 190 | 150 |
| Pretty in Pink | Pink cat, Hot Pink Bow, Pink-Rim Sunglasses, Hot Pink blanket, Flamingo Pink room | 280 | 225 |
| Winter Day | Snowman, Baby Blue blanket, Baby Blue Bow, Clear Sky room | 440 | 350 |
| Pokémon Pals | Pikachu, Eevee | 600 | 480 |
| Eeveelution Trio | Eevee, Sylveon, Umbreon | 900 | 720 |
| Wizard's Kit ★ | Sorting Hat, Hogwarts Crest, Magic Wand, Right Arm Slot, Hogwarts at Night room | 1350 | 1080 |

- **No new save state.** `STORE_COMBOS[]` lists each combo's items by store id. Buying one sets
  each missing item's existing owned bit (`rightArmSlotUnlocked` for the slot, a stuffy's first
  copy only), so there's no migration. It equips nothing; the items are picked in the Dressing
  Room as usual. A failed `save()` rolls back the points and every bit it set.
- **Partly owned combos** charge the same discount on just the missing items:
  `round(price × missingFull / fullPrice)`, minimum 1 (`comboPrice()`). The button shows the
  missing items' full price struck through, then that charge. Owned items are ticked in the
  combo's item list, and a fully owned combo shows "Owned" (a forced POST gets `err=owned`).
- **Flash sales.** A sale on one item doesn't change any combo price. Combo ids are in
  `collectStoreItemIds()`, so `assertStoreIdsUnique()` covers them and a flash sale can target a
  combo id (the menu's Combos button then shows SALE).
- **★ LEGENDARY** goes on a combo that still has a legendary item to grant, not by price, since
  Winter Day (350), Pokémon Pals (480) and the Eeveelution Trio (720) would otherwise cross
  `STORE_COST_LEGENDARY`. Only the Wizard's Kit is tagged, and it drops the tag once its three
  legendary items are all owned. The
  tag markup (`STORE_TAG_LEGENDARY`/`STORE_TAG_SALE`) is shared with catalog rows and the menu.
- **Boot check.** `assertCombosValid()` (next to `assertStoreIdsUnique()` in `setup()`) halts if a
  combo item isn't a purchasable store item with cost > 0 (so never a theme-week exclusive), is
  the October-only Haunted Pumpkin Patch, or repeats, or if a combo's price isn't below its full
  price.
- **Refactor.** `handleConfigStorePost()`'s category loop moved into `findStoreItem()`, shared with
  the combo code; single-item purchases behave as before.
- **Eeveelution Trio (COM-522)** came later, once Umbreon (COM-508) shipped. It overlaps Pokémon
  Pals on Eevee on purpose: whichever is bought second charges only for the items still missing.
- **Not done:** an "equip all" button in the Dressing Room, and counting new combos in the
  on-device "new store items!" flash (that would need a new seen-count field in the save file).
- **Size:** flash +2,904 B on `cyd` (1,203,677 → 1,206,581 B, 91.8% → 92.1%), +2,936 B on
  `freenove-s3` (1,156,921 → 1,159,857 B), on top of COM-268; static RAM unchanged.

## Store All Page (COM-516, 2026-10-29)

An **All** button, first on the store menu (above Combos), opens `/config/store?s=all`: every `STORE_SECTIONS[]`
entry except Combos, in menu order, each under an `<h3>` heading and its note, like the store
before COM-506. Combos are left out because they only repackage items All already lists one by
one.

- **Same rows.** `appendStoreSectionRows()` (split out of `sendStoreSectionPage()`) builds a
  section's rows for both its own page and All, so prices, flash-sale prices, ★ LEGENDARY / SALE
  tags, owned states and the Cat - White row match. `storePurchaseMessage()` is the shared
  purchase banner. The All button shows SALE whenever a section it lists does, so a sale on a combo marks only
  the Combos button.
- **Purchases return to All.** Buy forms on All carry a hidden `from=all` (`appendBuyFormOpen()`,
  now shared by item and combo rows), and `redirectToStoreSection()` sends the result to
  `?s=all` when it sees exactly that value, otherwise to the item's own section as before. Every
  purchase path, combos and errors included, already goes through it. Section pages pass
  `fromAll = false`, so their markup is unchanged.
- **Streamed, not one String.** `sendStoreAllPage()` sends a chunked response
  (`CONTENT_LENGTH_UNKNOWN`): the template head, then one `sendContent()` per section, built and
  freed in turn, then the tail. Peak heap is one section's rows (Blankets, 3.3 KB, is the largest)
  rather than the whole page, however big the store gets.
- **Measured on a `cyd`** (with Combos still on the page; without them it's 16,930 B) with temporary `ESP.getFreeHeap()` / `getMaxAllocHeap()` logging (not
  committed): the All page is 19,177 B and takes 0.28-0.59 s, against 4.4-4.9 KB and about
  0.07 s for a section page. Free heap is about 225.5 KB before each All request, dips to
  204-221 KB mid-response (mostly Wi-Fi/TCP buffers, the same range as a section page's
  219 KB) and is back to about 225.4 KB on the next request, with no drift over repeated loads.
  The largest free block stayed at 110,580 B throughout. One String would have fit today too,
  but streaming keeps the cost flat as items are added.
- **Redirects checked on device** with unaffordable or owned items, so no points were spent:
  `from=all` returns `?s=all&err=funds` (Pikachu, Pretty in Pink combo) and `?s=all&err=owned`
  (Right Arm Slot), without it the item's section (`stuffies`, `combos`), and a bogus
  `from=//evil.com` falls back to the section. With the `from` fields stripped, every section
  page's rows appear byte-for-byte in All, LEGENDARY tags included.
- **Reserved key.** `all` isn't a `STORE_SECTIONS[]` entry, so the section count and unique-`cat`
  asserts are unchanged; a new `static_assert` (`storeSectionKeysAvoidAll()`) stops a section
  from ever using `all`.
- **Size:** flash +1,132 B on `cyd` (1,206,581 → 1,207,713 B, 92.1%), +1,292 B on `freenove-s3`
  (1,159,857 → 1,161,149 B), on top of COM-507. No new globals.

## Store NEW Badges (COM-517, 2026-10-29)

Store menu buttons and item rows show a cyan **✨ NEW** tag (`STORE_TAG_NEW`, the same cyan as the
device's points flash) for anything the user hasn't been shown yet, next to the existing SALE tag.

- **Seen per section, not per visit.** Before, any `/config/store` request, even just the menu,
  stamped every `seen*Count`, so the menu could never say which section was new. Now the menu marks
  nothing, a section page marks only its own section (`markStoreSectionSeen()`) and All marks every
  section (`markAllStoreSectionsSeen()`). The page is sent before it's marked, so its rows still show
  NEW on that visit, and `save()` only runs when a count actually changed.
- **One source of truth.** `storeSectionHasNew()` is `storeCatalogStoreCount(cat) > storeSeenCount(cat)`
  per catalog, `!seenRightArmSlot` for the Right Arm Slot and always false for Combos (they have no seen
  tracking). `hasNewStoreItems()` is now that over every section, so the **device's points flash stays
  on until every NEW section has been opened** (or All), instead of stopping at the first store visit.
- **Rows use store rank, not index.** A `seen*Count` counts store entries, and in `ACCESSORIES[]` and
  `ROOM_THEMES[]` those aren't a contiguous prefix (Sorting Hat and Hogwarts at Night sit past the
  theme-week exclusives). So `appendStoreSectionRows()` counts store entries as it walks a catalog
  (`isStoreCatalogEntry()`, split out of `isStoreItem()` without the October-only Pumpkin Patch gate,
  matching `*_STORE_COUNT`), and a row is NEW when its rank is at or past the seen count.
- **First run.** The setup wizard ends on the store menu, which used to clear everything. It now calls
  `markAllStoreSectionsSeen()` before saving, so a new clock starts with no NEW badges and no flash.
- **SALE unchanged.** `storeSectionHasSale()` already covered catalog sections, Combos (the combo itself
  on sale) and the Right Arm Slot. A sale on one item inside a combo doesn't discount the combo, so it
  deliberately doesn't mark the Combos button. NEW and SALE can show on the same button (NEW first).
- **Known edge (accepted).** Hidden seasonal entries still count toward a section's store count, as
  they did in the old stamp. A clock that last opened the store before COM-503 and updates outside
  October shows NEW on Room Themes with no NEW row (the unseen entry is the hidden Pumpkin Patch),
  and opening it marks Pumpkin Patch seen, so it isn't NEW the next October.
- **Size:** flash +488 B on `cyd` (1,207,713 → 1,208,201 B, 92.2%), +484 B on `freenove-s3`
  (1,161,149 → 1,161,633 B), on top of COM-516. No new globals or config fields.

## Umbreon Stuffy (COM-508, 2026-10-29)

A tenth stuffy, appended to `STUFFIES[]` after Sylveon as
`{"umbreon", "Umbreon", STORE_COST_UMBREON, drawUmbreonPeeking, drawUmbreonFull, drawUmbreonHeld, drawUmbreonHeldPeeking}`.
`STORE_COST_UMBREON` is 300, the licensed-character tier with Pikachu, Eevee and Sylveon, so no
LEGENDARY tag. The art was tuned with the user through a pixel-accurate canvas mockup (a JS port
of TFT_eSPI's fill routines and the draw calls) against the official artwork and the Pokémon HOME
render; the first pass was drawn from memory and got the colours, leg rings and forehead ring wrong.

- **Shape.** Another Eevee evolution, so it reuses Eevee's 10 px head, ear triangles, tail strip,
  body and slot anchors, with no neck ruff. Footprint is identical to Eevee's, so
  `drawUmbreonHeld()` needs no extra backdrop clear (unlike Sylveon's feelers).
- **Colours**, sampled from the HOME render: charcoal body `C_UMBREON` (~#3c4448), yellow rings
  `C_UMBREON_RING` (~#f8d840), red eyes `C_UMBREON_EYE` (~#f83040), near-black pupils and mouth
  (`C_UMBREON_DARK`, the black cat's 0x1082). The body isn't pure black for the black cat's
  reason: it has to show on Starry Night, 6-7 and the Hogwarts castle.
- **Rings.** `drawUmbreonRing()` cuts a band out of a triangle between two fractions of the way to
  its apex, so the ear and tail rings follow the outline (integer rounding puts a few pixels just
  outside it, mostly a 1 px strip on each ear ring's outer edge; accepted in review): one partway up each ear, one
  across the middle of the tail (and of the tail bit in the peeking poses). `drawUmbreonOval()`
  draws the forehead and leg rings as 5×7 upright ovals with a dark centre slot, the smallest
  `fillEllipse()` that reads as a ring (it draws nothing under a 2 px radius). The leg ovals sit on
  the front legs just above the feet; a first try with horizontal bars read as a belt.
- **Eyes** use Sylveon's tall egg shape and white glint, in red, with a 1×2 dark pupil as in the
  reference art. The forehead oval sits at `by - 7` so it clears the taller eyes.
- **No logic change.** Store, dressing room, combos and NEW badges all loop over `STUFFY_COUNT`;
  ten stuffies stay inside the `uint16_t` `ownedStuffies` mask.
- **Flash:** +1,440 B on `cyd` (1,208,153 → 1,209,593 B, 92.3%), +1,452 B on `freenove-s3`
  (1,161,633 → 1,163,085 B, 34.8%), on top of COM-517. Baselines were re-measured on master,
  which is why the `cyd` one is 48 B under the figure recorded in the section above.

## Theme Weeks — Christmas Theme (COM-636, 2026-11-16)

The third theme week, a copy of Halloween's (COM-379) mechanism. It's on from **Dec 1 00:00 to
Dec 27 00:00 local time, every year** (the card's suggested window), with no setup. Dec 1–26
doesn't cross New Year, so the plain MMDD range check works; a window into January would need
wrap handling (see COM-513).

- **Cosmetics** (all exclusive, cost 0 / past `GLASSES_STORE_COUNT`), each appended at a new
  index, never inserted: `ACCESSORY_IDX_SANTA_HAT` = 13 (after the Sorting Hat),
  `GLASSES_IDX_CHRISTMAS_TREE` = 3 (`GLASSES_STORE_COUNT` is now `GLASSES_COUNT - 3`; a
  `static_assert` pins all three theme-week glasses indices), `ROOM_THEME_IDX_CHRISTMAS` = 13
  (after Haunted Pumpkin Patch).
  - **Santa Hat**: a red cone flopping to the right into a white pompom, on a white fur brim.
    The white parts have a 1px grey outline so they don't vanish on a white cat.
  - **Christmas Tree Glasses**: a point-up green tree over each eye with a gold star and
    ornament dots, a gold bridge and arms. Like the candy-corn lenses, the eye rect is
    repainted with fur colour first.
  - **Christmas Night** room theme: a navy night sky with static snowflakes, a string of lights
    sagging across the top (mostly behind the cat's head, ending at x=157 so it stays out of the
    badge column), and a lit tree with a gold star on a small snow mound in the left column.
    The first version also had snowdrifts behind the buttons, but on the device they framed each
    button in a white box, so they were dropped. With the buttons out of the scene, COM-887 added
    snowy ground (`C_XMAS_DRIFT`), which also runs behind the cat's name.
  - **Dec 25 only**: three presents at the foot of the tree. Placement follows the COM-379 ghost
    lesson: the tree and presents sit at x<=46 (left of the "Zz" column) and the snow mound, which
    reaches x=52, is well below the "Zz" marks, so nothing ever covers them. They stand on the snowy ground since COM-887.
    `checkThemeWeekTransition()` repaints the backdrop once when they appear or disappear.
  - Snowflakes avoid the "Zz" boxes and the badge column, since those print text with a bgColor
    box, and the name strip.
- **Admin override**: a Christmas Auto/Preview/Off select on `/config/admin/themeweek`, posting
  to `/config/admin/themeweek/christmas`, persisted as `themeWeekChristmasMode` and included in
  backups. Preview forces the full look, presents included. The Halloween and Christmas POST
  handlers now share `handleThemeWeekModePost()`.
- **Overlap order**: Birthday, then Halloween, then Christmas. The Auto windows never overlap,
  so Halloween over Christmas only matters if both are in Preview.
- **Not done here**: December-only store items (COM-637, which will reuse the Christmas Preview
  flag). Falling snow was left static: an animated backdrop has to keep every animated pixel
  clear of every overlay.
- **Flash** (`pio run` size report):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,209,721 B | 1,214,053 B | +4,332 B | 92.3% → 92.6% (~94.3KB left) |
| `freenove-s3` | 1,163,213 B | 1,167,505 B | +4,292 B | 34.8% → 34.9% |

## December-only Christmas Store Items (COM-637, 2026-11-16)

Four Christmas items and a bundle, sold only in December by the clock's local date (or any time
the Christmas theme week, COM-636, is in Preview). It's the Haunted Pumpkin Patch model (COM-503):
only buying is limited, and anything bought stays owned and equippable all year.

- **Items** (`CHRISTMAS_STORE_ITEMS[]`, each appended at a fixed index after COM-636's entries):
  - **Cozy Fireplace** room theme, legendary (350), `ROOM_THEME_IDX_COZY_FIREPLACE` = 14: a warm
    red wall (also the bgColor) with a brick fireplace, stockings and a wreath in the left column,
    and a garland across the top. The fire flickers between three flame frames every 120–300 ms
    (`updateCozyFireplaceAnim()`), repainting only the firebox. It follows the COM-379/COM-378
    placement rules: the fireplace is at x<=46, left of the "Zz" column, and stands on the wooden floor
    COM-887 added. The garland ends at x=160, left of the badge column, so nothing is
    ever drawn over an animated pixel.
  - **Reindeer Antlers** (100), `ACCESSORY_IDX_REINDEER_ANTLERS` = 14: tan antlers with a dark
    2px outline and a holly sprig, inside drawCat()'s clear rect and above the blink rect.
  - **Candy Cane Glasses** (50), `GLASSES_IDX_CANDY_CANE` = 4: red-rimmed round lenses with
    diagonal candy-cane stripes.
  - **Reindeer** stuffy (150), `STUFFY_IDX_REINDEER` = 10, in all four poses: antlers, a red
    collar and a gold bell.
  - **Christmas Bundle**: all four for 520 (full 650, the usual ~20% off), the first combo flagged
    `christmas`. `assertCombosValid()` requires a Christmas combo to hold only Christmas items and
    every other combo to hold none.
- **Glasses store rule**: `GLASSES_STORE_COUNT` (a prefix bound) couldn't express a store entry
  after the theme-week glasses, so glasses now use `isStoreGlasses()` (cost > 0) like accessories
  and room themes. The `*_STORE_COUNT` constants are gone; `storeCatalogStoreCount()` counts
  `isStoreCatalogEntry()` entries instead, which gives the same numbers as before for every
  existing catalog, so saved seen counts stay valid.
- **Never NEW**: the Christmas items aren't counted store entries, so they never show NEW or
  start the points flash. The December-only **❄ Christmas** section at the top of the store menu
  announces them, and each row and the bundle carry a "❄ CHRISTMAS · leaves Jan 1" tag (just
  "❄ CHRISTMAS" once owned, since an owned item is kept). The items
  also appear in their usual sections and on the All page while the store is open; the Christmas
  section isn't on All (like Combos). A purchase from the section posts `from=christmas`, so
  the redirect lands back on it.
- **Flash sales**: allowed while the Christmas store is open. Any other month
  `isKnownStoreItemId()` (via `isSeasonalItemIdOffSale()`) rejects a sale on a Christmas item or
  the bundle, the same as Pumpkin Patch outside October, and `isFlashSaleActive()` now also drops
  a sale the moment its seasonal item goes off sale, so the device's "SALE!" banner doesn't keep
  flashing until the next poll (this covers Pumpkin Patch too).
- **Flash** (`pio run` size report, re-measured on COM-636's last branch commit 8a2758b, whose code
  matches the merged ee1d410 apart from a one-line refactor; hence 52 B under COM-636's own figure):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,214,001 B | 1,218,257 B | +4,256 B | 92.6% → 92.9% (~90.3KB left) |
| `freenove-s3` | 1,167,457 B | 1,171,709 B | +4,252 B | 34.9% → 35.1% |

## Advent Calendar (COM-655, 2026-11-16)

A one-year legendary store item (350): one door a day from Dec 1 to 25, opened on the device.

- **Code layout**: the first cyd-clock feature built mostly outside `main.cpp`.
  `src/AdventCalendar.h/.cpp` is pure logic (the 25-door schedule, jokes, `static_assert`s on the
  agreed mix, and the today/openable math), with no globals. `src/AdventCalendarUi.h/.cpp` is the
  full-screen overlay plus the shared art (ornaments, present, star); it gets a `TFT_eSPI&` and an
  `AdventUiHost` struct of callbacks and never touches `main.cpp` statics. `main.cpp` keeps the
  glue: date gates, rewards, store/admin handlers, touch routing and the loop takeover.
- **Ownership**: `adventYear` in ConfigManager; owned exactly while it's the current local year,
  so it lapses on Jan 1 and is sold again the next November. `adventOpened` (25 bits),
  `adventGifts` (one packed byte per gift door, so an opened door can name its item),
  `adventCoupons`, `adventVouchers` and `adventPreviewDay` are all new, default to "never
  bought", and are read with range checks, so old configs and backups load unchanged.
- **Store**: `advent_calendar`, first row of the Christmas section, which now also opens from
  Nov 15 to Dec 24 (`isAdventCalendarOnSale()`) with only the calendar until Dec 1. Flash sales
  work inside that window only (`isSeasonalItemIdOffSale()`).
- **Doors**: a present in the badge column's top row, left of the level medal, whenever the
  calendar can be opened (owned and December, or Preview; `adventIconShown()`, hidden in the
  sleep window and during the fireworks). It pulses while a door is waiting and stays steady
  otherwise, so opened doors can always be looked at again. Tapping it opens a full-screen
  takeover modelled on the fireworks: garland, 5×5 doors, a 6-frame door swing and a reveal
  card; the fireworks close it. Missed doors can be caught up until Dec 31. The touch drivers
  repeat a held press every 350 ms, so the overlay ignores taps until the finger has been lifted
  for 500 ms after each screen change. It redraws itself when the day turns while it's open.
- **Rewards** (`openAdventDoor()`): 7 points days (150 in all, no XP), 3 gifts (a random unowned
  non-legendary item on sale now, not equipped; 50 points if none), 2 coupons, 6 jokes, 6
  ornaments (drawn on the Christmas Night tree at fixed spots clear of its bulbs), and on Dec 25
  100 points plus a voucher (COM-809 changed 10 points days and 3 jokes to 7 and 6). Coupons
  (half price, not with a flash sale) and vouchers (free) are spent from any item row through
  `pay=coupon|voucher`; never combos or the calendar.
- **Admin** (theme-week page): status, a Preview day (all doors, or act as Dec N), and Reset
  (with an optional ownership clear). In Christmas Preview, tapping an opened door replays it.
- **Flash** (`pio run` size report against master 33b10fe):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,218,257 B | 1,231,293 B | +13,036 B | 92.9% → 93.9% (~77KB left) |
| `freenove-s3` | 1,171,709 B | 1,184,933 B | +13,224 B | 35.1% → 35.5% |

## Advent Calendar Admin Page (COM-804, 2026-12-10)

A read-only `/config/admin/advent` page, linked from `/config/admin`, that lists all 25 doors.

- **Table**: one row per door with its date (today's highlighted), reward (points, gift, coupon,
  the joke's question and answer, the ornament's name, or Christmas) and state (opened, ready to
  open, not yet). An opened gift door names its item, or the 50-point fallback. Above it,
  `adventStatusText()` and which day counts as today (the Preview day in Christmas Preview). A
  calendar not owned this year shows every door shut, since `adventOpened` keeps last year's
  doors until the next purchase. The Preview-day and Reset controls stay on the Theme Week page.
- **Code**: `src/AdventAdminPage.h/.cpp` builds the rows from `advent::DOORS`, `JOKES` and the
  new `ORNAMENT_NAMES`, with no Arduino types: HTML goes to an `HtmlSink` callback. `main.cpp`
  only passes in the config state and `adventGiftLabel()`.
- **Host tests**: `host-tests/` is cyd-clock's first host-side test suite, built with plain
  `g++` by `host-tests/run.sh`, run as `pnpm nx run cyd-clock:test` and by `pr-build.yml`'s
  `nx affected -t test` step. It covers every reward type, every state, the gift labels, the
  highlight and Preview, and escaping.
- **Flash** (`pio run` size report against master 6df8eb9):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,231,293 B | 1,235,397 B | +4,104 B | 93.9% → 94.3% (~74KB left) |
| `freenove-s3` | 1,184,933 B | 1,189,021 B | +4,088 B | 35.5% → 35.6% |

## Advent Calendar: Three More Joke Days (COM-809, 2026-12-10)

Points doors 14, 18 and 23 became jokes ("Santa Paws!", "A wrapper!", "He was picking his
nose!"), and their 55 points moved onto doors 12, 16 and 21 (now 30, 30 and 50), so the calendar
still gives 150 points. The mix is now 7 points days, 6 jokes, 3 gifts, 2 coupons, 6 ornaments
and Dec 25; the `static_assert`s in `AdventCalendar.cpp` check it. Saved state is unaffected:
`adventOpened` is a mask by door number and nothing stores a joke index. The new jokes' widest
line is 130 px in font 2, inside the ~212 px card. Flash: `cyd` 1,235,573 B (94.3%),
`freenove-s3` 1,189,197 B (35.6%), +176 B each.

## Admin Coupons (COM-882, 2026-12-18)

A `/config/admin/coupons` page, linked from `/config/admin`, that shows the unspent 50%-off
coupons and adds one per press of **Add a 50% coupon**, at any time of year.

- **Count**: the same saved `adventCoupons` the Advent doors add to, so spending is unchanged:
  any single item not in a flash sale, never combos or the calendar, with no need to own one.
- **Adding**: `POST /config/admin/coupons/add` saves and redirects, so a reload can't add another.
  It stops at 255 (the button is disabled and the page says so), and a failed save takes the
  coupon back and shows an error.
- **Store banner**: now "You have 1 coupon..." instead of "From your Advent calendar: ...".
- **Not yet checked on a clock** (the build was flashed to a `cyd` and boots): the page and its
  button, the count surviving a reboot, and a half-price purchase.
- **Flash** (`pio run` size report against master 494e3c5):

| Board | Before | After | Delta | % used |
|---|---|---|---|---|
| `cyd` | 1,235,573 B | 1,237,577 B | +2,004 B | 94.3% → 94.4% (~71KB left) |
| `freenove-s3` | 1,189,197 B | 1,191,185 B | +1,988 B | 35.6% → 35.6% |

## Cozy Fireplace: Mantel Tree (COM-883, 2026-12-18)

Cozy Fireplace now shows the opened Advent ornaments too, on a small tree standing on the mantel in
place of the wreath. Picked from five mockups drawn by compiling the firmware's own drawing code on
the host.

- **When**: all of December, or in Christmas Preview (`isMantelTreeShown()`, the same window as
  `isChristmasStoreOpen()`). The rest of the year the scene is unchanged, wreath included.
- **Art** (`drawMantelTree()`, `MANTEL_TREE_*`): the mantel drops 8 px (ANIMAL_Y+36 → +44) and the
  bricks and stockings follow it; the firebox and its flicker rect don't move. Each ornament spot is
  a small light until its door is opened, so without an Advent calendar it's just a lit tree. On
  Dec 25 a present sits on each side. All of it stays at x<=46, left of the "Zz".
- **Christmas Night keeps its full-size tree**: only the tier loop is shared (`drawTreeTiers()`).
  Rendered on the host, that scene and the wreath version of this one are pixel-identical to before.
- **Repaints**: `checkThemeWeekTransition()` repaints this theme when the tree, presents or
  ornaments change, and now sets `dirty.animal` as well, since `animalBg` alone waits for the cat's
  next redraw.
- **Flash** (against master f9ab876, with COM-882): `cyd` 1,237,577 → 1,238,001 B (+424 B, 94.5%),
  `freenove-s3` 1,191,185 → 1,191,657 B (+472 B, 35.7%).

## Care-Button Strip, Timer Removed (COM-887, 2026-12-18)

The countdown timer and stopwatch are gone (quick-pick buttons, timer row, `TimerWidget`,
`StopwatchWidget`, the finished-timer celebration), and the care buttons moved out of the cat scene
into a strip along the bottom. Picked from three mockups drawn by compiling the firmware's own
drawing code on the host.

- **Layout**: header 40 px, animal zone 225 px (was 175), strip 55 px. The cat is the same size,
  50 px lower. Name, level, points, sale and the Advent icon stay in the scene.
- **Strip** (`drawCareStrip()`): play, treat, water, meds, each a full 60 px wide touch target.
  `careButtonActive()` decides both whether a button is lit and whether it takes taps. It's repainted
  only when that changes, so care animations don't flicker it. `C_STRIP_BG` is its one background
  colour (COM-888 will make it buyable).
- **Themes**: ground-level art moved down to the new floor. Cozy Fireplace gained a wooden floor and
  a snowy window, Christmas Night snowy ground, 6-7 a fourth pair, and Pumpkin Patch's corner
  lanterns and Haunted Night's jack-o'-lantern now show by day.
- **Name label** is drawn without a background colour, so a theme can run its floor behind it.
- **Bounce trail fixed**: some right-arm stuffies (e.g. Eevee) and the Mini Hockey Stick left stray
  pixels beside the cat after a celebration, already the case before this change.
- **Checked on the host**: every theme × right-arm stuffy or toy × cat state redraws back to a pixel-identical scene,
  and so do the three animated themes over two simulated minutes.
- **Flash** (against master 4376eda): `cyd` 1,238,001 → 1,236,121 B (-1,880 B, 94.3%),
  `freenove-s3` 1,191,657 → 1,189,745 B (-1,912 B, 35.6%). Font 6 stays: the Advent calendar's
  reveal card uses it.

## Frosted Christmas Tree (COM-945, 2026-12-25)

A second December-only room theme: Christmas Night's scene with blue-green needles and snow on the
tree's branches. Picked from three mockups drawn by compiling the firmware's own drawing code on the
host.

- **Item**: `frosted_tree`, legendary (350), `ROOM_THEME_IDX_FROSTED_TREE` = 15, in
  `CHRISTMAS_STORE_ITEMS[]`, so it's sold only while `isChristmasStoreOpen()` and kept all year. Not
  in the Christmas Bundle. It's separate from the cost-0 `christmas_night`, which the theme week
  still lends and takes back.
- **Art**: both themes draw through `drawChristmasTreeScene()`. The snow (`drawTreeSnow()`) goes on
  after the tiers and before the bulbs, star and ornaments, a pixel clear of every bulb. Only the
  red ball and the bell touch it, and they're drawn on top. Opened Advent ornaments and the Dec 25
  presents show as on Christmas Night.
- **Bitmask**: this is the 16th room theme, so `ownedRoomThemes` is now `uint32_t` (room for 32).
  It's saved as a plain number, so older configs and backups load unchanged.
- **Checked on the host**: Christmas Night is pixel-identical to before, the new scene matches the
  chosen mockup, and 3,000 random partial redraws of each leave no stray pixels.
- **Not yet checked on a clock**: how the colours look on the panel, buying it, and it still being
  owned after a reboot.
- **Flash** (against master 99dbf70): `cyd` 1,236,121 → 1,236,673 B (+552 B, 94.4%),
  `freenove-s3` 1,189,745 → 1,190,309 B (+564 B, 35.6%).

## Cozy Fireplace: Bigger Mantel Tree (COM-944, 2026-12-26)

The mantel tree now fills its space: 63 px from the star's tip to the shelf (was 42) and 47 px wide
(was 39). All six ornaments did fit on the old tree, but the candy cane, blue ball and gingerbread
sat right on its edge.

- **Art** (`MANTEL_TREE_TIERS`, `MANTEL_TREE_SPOTS`): every ornament now has at least 2 px of green
  around it. The tree spans x 0-46, the whole column left of the "Zz". The Dec 25 presents cover only
  its lowest tips, never an ornament.
- **Window**: 8 px higher while the tree is up (`FIREPLACE_WINDOW_TREE_DY`), which leaves 4 px between
  its sill and the star. With the wreath it stays where it was.
- **Checked on the host**, by compiling the firmware's own drawing code: Christmas Night, the Frosted
  Christmas Tree and the wreath version are pixel-identical to before, and 6,000 random partial
  redraws plus the fire's flicker leave no stray pixels.
- **On a clock**: flashed to a `cyd` board, which boots and runs normally.
- **Flash** (against master 220f4b7): `cyd` 1,236,673 → 1,236,685 B (+12 B, 94.4%),
  `freenove-s3` 1,190,309 → 1,190,321 B (+12 B, 35.6%).

## Frosted Tree Sunglasses (COM-946, 2026-12-26)

December-only glasses to match the Frosted Christmas Tree backdrop: a snow-edged blue-green tree
over each eye. Picked from three mockups drawn by compiling the firmware's own drawing code on the
host.

- **Item**: `frosted_tree_sunglasses` (50), `GLASSES_IDX_FROSTED_TREE` = 5, in
  `CHRISTMAS_STORE_ITEMS[]`, so it's sold only while `isChristmasStoreOpen()` and kept all year. Not
  in the Christmas Bundle. It's the 6th of the 8 pairs `ownedGlasses` (`uint8_t`) can hold.
- **Art**: `drawFrostedTreeSunglasses()` has the Christmas Tree Glasses' shape, and shares their star
  (`drawTreeLensStar()`) and arms (`drawTreeGlassesArms()`, here in `C_XMAS_FROST`).
- **Checked on the host**, on all seven cat colours: the glasses match the chosen mockup, nothing of
  the eyes shows around them, and the Christmas Tree Glasses are pixel-identical to before.
- **On a clock**: flashed to a `cyd` board, which boots and runs normally. Buying them, and them
  still being owned after a reboot, are not confirmed yet.
- **Flash** (against master d2b61a0): `cyd` 1,236,685 → 1,237,249 B (+564 B, 94.4%),
  `freenove-s3` 1,190,321 → 1,190,885 B (+564 B, 35.6%).

## Button-Strip Colours (COM-888, 2026-12-29)

- Eight colours for the care-button strip, 40 points each, in a new "Button Strip" store section
  and Dressing Room group: Dusty Blue, Baby Blue, Lavender, Flamingo Pink, Lemon Yellow, Apple
  Green, Tangerine and Cream, matching the blankets. The black strip stays as the free default.
- The background takes the colour and the buttons a very dark shade of it. Icons straight on the
  colour were unreadable (contrast about 1.0 for the fish on Tangerine and the droplet on
  Lavender). On the dark buttons every icon is at least as readable as on the default strip, which
  `host-tests/test_strip_colors.cpp` checks for every entry of `STRIP_COLORS[]`.
- Saved as `stripColors`, `stripColorEquipped` and `seenStripColors`. Configs and backups without
  them load as the default. Restoring such a backup onto a clock that already owns colours keeps
  them, like every other missing key.
- Advent gifts save the category number, and the ninth catalog moved the Right Arm Slot's from 8 to
  9, so `adventGiftCode()` keeps its saved code at 8.
- **Flash** (against master e7caff9): `cyd` 1,237,249 → 1,238,541 B (+1,292 B, 94.5%), `cyd-cap`
  1,248,997 → 1,250,265 B (+1,268 B, 95.4%), `freenove-s3` 1,190,885 → 1,192,157 B (+1,272 B).
- Checked on a `cyd-cap`: every button is readable on all eight colours, and buying, swapping,
  restarting and restoring a backup all work. The `cyd` and `freenove-s3` screens use the same
  colour values but haven't been looked at.

## Branch & Files

- Branch: `feature/DIY-1-cyd-clock-weather-timer`
- Jira card: DIY-1
- Main firmware: `apps/cyd-clock/src/main.cpp`
- Config: `apps/cyd-clock/include/Config.h`
- PlatformIO: `apps/cyd-clock/platformio.ini` (upload_port hardcoded to `/dev/ttyUSB0` for WSL)

## Flash Commands (WSL)

```bash
# Attach device (PowerShell, run once per session)
usbipd attach --wsl --busid <busid>

# Install tooling (first time only)
pnpm setup

# Build
pnpm nx run cyd-clock:build

# Flash firmware
pnpm nx run cyd-clock:flash-cyd      # or flash-cyd-cap / flash-freenove-s3

# Flash filesystem (only needed if data/ changes)
pnpm nx run cyd-clock:flash-fs

# Serial monitor
pnpm nx run cyd-clock:monitor
```

## CI Pipeline

- Triggers on every push to `master`
- Builds and packages every project (`nx run-many`) so the web flasher index always stays complete; a GitHub Release is only created if `nx affected` finds a project with a `release` target changed since the prior commit
- `release` target builds the `cyd`, `freenove-s3` and `cyd-cap` envs and packages a `.bin`/manifest entry for each
- Deploys web flasher to GitHub Pages: `https://rcompton78.github.io/compton-diy/`
- `NPM_TOKEN` secret set on repo for Bytesafe `@compton` registry

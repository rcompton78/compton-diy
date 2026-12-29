# compton-diy

An NX monorepo for DIY ESP32 and Arduino projects — IoT firmware, tooling, and shared libraries.

## Structure

This repo uses [Nx](https://nx.dev) to manage multiple projects in a single workspace. Firmware, libraries, and supporting tools live as separate Nx projects under `apps/` and `libs/`.

## Getting Started

```bash
pnpm install
```

Run a specific project:

```bash
pnpm nx run <project>:<target>
```

## Trying a Branch on Test Devices (Beta)

Push a branch to `beta` (`/push-to-beta`) and CI builds its firmware, publishes it at
[rcompton78.github.io/compton-diy/beta/](https://rcompton78.github.io/compton-diy/beta/), and
installs it on the designated test frames. See [docs/beta.md](docs/beta.md).

## Device Setup

- [Cyd-Clock Installation/Setup](apps/cyd-clock/README.md)
- [Tamagotchi+ Installation/Setup](apps/tamagotchi-plus/README.md)

## Projects

### Apps

| Project | Board | Description |
|---|---|---|
| `cyd-clock` | ESP32-2432S028 (Cheap Yellow Display) / Freenove ESP32-S3 / AliExpress "2.8 ESP32 240\*320 V1.1" | Desk clock with a virtual pet cat. Shows NTP time and current weather (Open-Meteo), plus a gamified pet-care mode with a store for cosmetic stuffies, toys, blankets, room themes, hats, glasses, chest badges and button-strip colours (including a top "legendary" tier: a Sorting Hat and a Hogwarts crest), and seasonal theme weeks (an admin-scheduled Birthday, Halloween every Oct 24–31, and Christmas every Dec 1–26) that hand out non-buyable cosmetics, and a legendary Advent calendar sold each Nov 15 – Dec 24 that opens a door a day on the clock from Dec 1 to 25. Configures WiFi and location/timezone via a built-in web portal. See [`apps/cyd-clock/README.md`](apps/cyd-clock/README.md) for install and first-boot setup instructions. |
| `tamagotchi-plus` | Waveshare ESP32-S3-Touch-LCD-1.69 | Virtual pet for a 1.69" 240×280 touch display with an onboard IMU. Currently the base scaffold: display + CST816T touch bring-up, Wi-Fi provisioning (captive portal or Improv serial from the web flasher), OTA self-update from the GitHub Pages manifest, and battery % + USB-host status. The main screen is a 4× scaled, palette-indexed, strip-DMA pixel-art scene (sprites authored in Aseprite and converted at build time by `tools/sprites/`): it boots to an egg that cracks through six stages over a random 3–5 minutes of powered-on time, then hatches. See [`apps/tamagotchi-plus/README.md`](apps/tamagotchi-plus/README.md). |
| `bambu-status-bar` | ESP32-S3 / ESP32-C3 | NeoPixel LED status bar for Bambu Lab printers. Connects to the printer via MQTT and reflects print status as colours on an addressable LED strip. Configured via a web UI at `http://bambulights.local`. |
| `espframe` | Freenove ESP32-S3 / Guition ESP32-P4 / Waveshare ESP32-S3-Touch-LCD-7 | ESPHome-based digital photo frame for [Immich](https://immich.app/) libraries. Vendored in-tree (not a submodule); see `apps/espframe/README.md` for setup. A 10"-only copy for friends to fork lives at [rcompton78/espframe](https://github.com/rcompton78/espframe), exported from here by [`tools/espframe-public`](tools/espframe-public/README.md). |
| `espframe-stand` | Waveshare ESP32-S3-Touch-LCD-7 (7" espframe) | 3D-printable portrait desk stand, modelled in Python (build123d) at `apps/espframe/hardware/stand/`. `pnpm nx run espframe-stand:cad` rebuilds the STL/3MF/STEP print files, preview renders and fit/tip-over checks. Merges that change it attach a print-file tarball to the GitHub release. See [`apps/espframe/hardware/stand/README.md`](apps/espframe/hardware/stand/README.md). |
| `espframe-stand-10` | Guition ESP32-P4 JC8012P4A1 (10" espframe) | 3D-printable portrait and landscape desk stands for the 10", modelled in Python (build123d) at `apps/espframe/hardware/stand-10/`. `pnpm nx run espframe-stand-10:cad` rebuilds the print files, renders and fit/tip-over checks; merges that change it attach a print-file tarball to the GitHub release. See [`apps/espframe/hardware/stand-10/README.md`](apps/espframe/hardware/stand-10/README.md). |
| `media-room-dashboard` | Freenove ESP32-S3 CYD | ESPHome-based 6-button touchscreen remote for the media room, calling Home Assistant services directly (Roku power/inputs, lamps, window lights). Runs on battery with light/deep sleep tiers, shows the battery % on screen, and stays awake in a dev mode while a PC is attached. Board-specific hardware config is isolated behind a thin HAL (`boards/<name>.yaml`) so the app can be re-targeted at a different board later; see `apps/media-room-dashboard/README.md`. |
| `basement-lights-dashboard` | Elecrow CrowPanel 5.0" HMI (ESP32-S3, 800×480); Freenove ESP32-S3 2.8" CYD (320×240) | ESPHome-based touchscreen for the basement lights: Office, Board Games and All toggles, each bound to a Home Assistant light group and lit amber while any of its lights is on. The CrowPanel hangs on the wall in portrait; its screen wakes on motion (the basement PIR, via HA) or touch and turns off after an hour without either. The Freenove sits on a desk in landscape and shows a dimmed floating clock after two minutes without a touch. See [`apps/basement-lights-dashboard/README.md`](apps/basement-lights-dashboard/README.md). |
| `dollhouse-lamp` | 4 × SK6812 RGBWW LEDs | 3D-printable 1:12 dollhouse standing lamp, modelled in Python (build123d) at `apps/dollhouse-lamp/hardware/lamp/`. `pnpm nx run dollhouse-lamp:cad` rebuilds the print files, renders and fit/tip-over checks; merges that change it attach a print-file tarball to the GitHub release. See [`apps/dollhouse-lamp/hardware/lamp/README.md`](apps/dollhouse-lamp/hardware/lamp/README.md). |

### Libraries

| Library | Description |
|---|---|
| `weather-client` | Shared ESP32 library that fetches current conditions (temperature, weather code) from the Open-Meteo free API over HTTPS. Used by `cyd-clock`. |
| `touch-driver` | Touch controller abstraction for ESP32 Arduino projects, with swappable backends (XPT2046 resistive, FT6336U and CST816T capacitive) selected per board at compile time. Used by `cyd-clock` and `tamagotchi-plus`. |
| `ota-update-client` | GitHub Releases-based OTA update client for ESP32 Arduino projects — polls a project's `dist/<project>/manifest.json` on GitHub Pages for new firmware. Used by `cyd-clock` and `tamagotchi-plus`. |

### Tools

| Tool | Description |
|---|---|
| `esp-flasher` | Generates merged firmware binaries and ESP Web Tools manifests for the release workflow (`.github/workflows/release.yml`), and the browser-based flasher page served from GitHub Pages. |

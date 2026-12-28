---
title: Install Espframe on a Guition ESP32-P4 Display
description: Flash Espframe for Immich firmware to a supported Guition ESP32-P4 touchscreen directly from Chrome or Edge using Web Serial.
---

# Install Espframe on a Guition ESP32-P4 Display

Flash Espframe to a supported Guition ESP32-P4 display from your browser — no desktop toolchain or ESPHome required.

## What You'll Need

- **Supported Guition ESP32-P4 display**, **USB-C data cable** (not a charge-only cable), **Immich server** on your network ([immich.app](https://immich.app/)), and an [**Immich API key**](./api-key)

| Model | Panel | Stand |
|-------|-------|-------|
| Guition ESP32-P4 10" `JC8012P4A1` | [AliExpress](https://s.click.aliexpress.com/e/_c4LLo3rH) | [MakerWorld](https://makerworld.com/en/models/2490049-guition-p4-10inch-screen-stand#profileId-2736046) |

The same board is also sold as the **"10.1-inch ESP32P4 development board supports Xiaozhi ESP32 C6 capacitive touch screen"** ([AliExpress](https://www.aliexpress.com/item/1005009147577522.html)), panel `JC8012P4A1C_I_W_Y`. It has the same JD9365 MIPI-DSI panel, GSL3680 touch, ESP32-C6 WiFi co-processor and pinout, so use the `JC8012P4A1` firmware. Its ESP32-C6 WiFi module has no built-in antenna, so make sure the included external antenna is clipped onto the C6 module's U.FL connector — without it, WiFi signal is too weak to connect.

## Connect the Display

The device has two USB-C ports. Plug the cable into the **bottom port** (labeled **USB** on the PCB) — the one closest to the edge, next to the USB-A connector. The upper port is for the screen ribbon cable only.

<img src="/usb-plug.png" alt="USB-C cable plugged into the bottom USB-C flashing port on the Guition ESP32-P4 display" style="max-width: 100%; border-radius: 8px; margin: 1rem 0;" />

::: tip Wrong port?
If flashing fails, make sure you're using the **bottom** USB-C port as shown above. The upper port will not work for flashing.
:::

## Web Installer

Connect the display via USB-C, then click the install button below. Check the model printed in the listing or on the PCB before continuing.

<EspInstallButton />

::: warning Two builds for the 10" Guition
The button above installs only the original build. The installer at `https://rcompton78.github.io/compton-diy/espframe/` has two 10" buttons, because the board ships with two revisions of its ESP32-P4 chip and one firmware can't run on both:

- **Guition ESP32-P4 JC8012P4A1 v3 chip (10 inch):** boards bought from late 2026 onwards, which have a v3.1 or later chip. Pick this one if you're not sure and your board is new.
- **Guition ESP32-P4 JC8012P4A1 (10 inch):** earlier boards.

If the screen stays black or the board keeps rebooting after installing one, install the other. Nothing is lost by trying the wrong one first. To check a frame that already runs Espframe, tap the photo: the IP address at the top ends in `(v3)` or `(pre-v3)`. To check beforehand: `esptool` prints `ESP32-P4 (revision v3.2)` (for example) when it connects, and a serial monitor at 115200 baud shows `boot: chip revision: v3.2` when the board resets. v3.1 or later takes the v3 build, and v1.x takes the other one. A v3.0 chip isn't supported by either build. The v3 build also drives the newer LCD panel those boards ship with, and its frame shows up on the network as `immich-frame-10inch-v3`.
:::

::: info Browser
Requires **Chrome** or **Edge** on a desktop computer with [Web Serial](https://developer.mozilla.org/en-US/docs/Web/API/Web_Serial_API). Safari and Firefox not supported.
:::

## Steps

1. **Connect** — Plug in with USB-C; allow drivers if prompted.
2. **Flash** — Click **Install Espframe for Immich**, choose the device’s serial port, confirm. Takes a few minutes.
3. **WiFi** — Enter network name and password when prompted. If no prompt appears, the device creates a hotspot named **immich-frame-10inch** (**immich-frame-10inch-v3** on the v3 chip build); join it from a phone or laptop and the setup page opens by itself (if not, visit `http://192.168.4.1`). Tap your WiFi’s name, type its password and tap **Connect**. The page then says whether it worked.
4. **Immich** — Open the device IP in a browser (shown on screen), enter **Immich Server URL** and **API Key**. The URL can be an IP address such as `http://192.168.1.30:2283` or a domain such as `https://photos.example.com`. See [API Key](/api-key) for permissions. Photos start loading. Next: [Photo Sources](/photo-sources) to choose what to display.

The setup wizard defaults to **24 Hour** clock format, **Europe/London (GMT+0)** timezone, shows the clock by default, and uses **0.pool.ntp.org**, **1.pool.ntp.org**, and **2.pool.ntp.org** for time sync. Pick your timezone during setup so the clock and sunrise/sunset based brightness and night tone are calculated for your location. The on-screen clock refreshes every **60 seconds**.

Choose whether the on-screen clock uses a 24-hour or 12-hour format.

## Recent firmware notes

- **Multiple Album, Person, or Tag IDs:** Saving comma-separated UUID lists uses a POST body so long lists no longer hit **414 URI Too Long**. Album IDs, Person IDs, and Tag IDs are still limited to **255 characters** each; see [Photo Sources](/photo-sources#album-person-and-tag-id-limits).
- **Photo date filters:** The web UI now supports fixed date ranges and rolling ranges such as the last 6 months or last 2 years. See [Photo Sources](/photo-sources#date-filtering).
- **ESPHome 2026.6:** Current local builds use ESPHome `2026.6.4`; manual builds also include compatibility fixes for ESPHome 2026.3 and 2026.4 LVGL changes.

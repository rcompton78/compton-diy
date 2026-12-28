# captive_portal (our Wi-Fi setup page)

The page a phone sees on the setup hotspot. It overrides ESPHome 2026.6.4's
`captive_portal` component (MIT/GPLv3, see `LICENSE.md`), whose page hides the password,
has small text and can't be changed from YAML. Every build here lists it in
`external_components`.

```yaml
captive_portal:
  device_label: "frame"            # "Now look at the frame"
  setup_screen_text: "WiFi Setup"  # the heading on the device's own screen
```

Both options go into the page's wording. `index.html` is the whole page; `__init__.py`
gzips it into the firmware at build time.

## Differences from ESPHome's component

- **It answers `/` whenever the hotspot is up.** The handler is registered in `setup()`,
  before `web_server`. ESPHome registers it when the hotspot starts, so on a device with
  saved Wi-Fi it couldn't join, `web_server` got `/` first and showed the settings page.
  While the hotspot is up, the settings page can't be opened. Only GETs and
  `POST /wifisave` are taken: other POSTs, such as `/update` and entity controls, still
  reach `web_server`, as with ESPHome's page. When it goes down,
  `canHandle()` lets everything through again.
- **`/config.json`** escapes network names, and is built on the main loop because WiFi
  changes the scan results there.
- **`POST /wifisave`** replaces the GET form, so the password isn't in the address or the
  browser history. The password is never logged. ESPHome's version logs it at INFO, only
  hidden by a terminal colour code.
- **`/wifistatus`** tells the page how the attempt is going (`ConnectionAttempt` in
  `portal_helpers.h`), from the Wi-Fi chip's own events. Only failures of the submitted
  details count, and it takes two of the same kind before one is blamed. The reply
  carries the attempt's number (chosen by the page), network name and whether it had a
  password, so the page can tell when its details never arrived, and can pick up where it
  was when it's reopened.
- **`end()` waits up to 2 seconds** for an open page to ask for the status after a
  successful connection, because WiFi turns the hotspot off straight afterwards. The phone
  can still drop off first, so the page has a "lost contact" view too.
- No firmware upload form. ESP32 only, and always gzip (no `compression` option).

`dns_server_esp32_idf.*` are unchanged copies.

## Known limits

- The network list comes from one scan when the hotspot starts, as in ESPHome's version.
  A network that appears later has to be typed in, or the device restarted.
- A network name that isn't valid UTF-8 can't be joined, as in ESPHome's version.

## Changing it

- The page must work with no internet, so it can't load anything from elsewhere.
- Put logic that needs no page elements in the `id="logic"` script block, which
  `tests/captive_portal_page_tests.js` runs in Node. It also runs the rest of the script
  against a small fake page and frame. `portal_helpers.h` is covered by
  `tests/espframe_helper_tests.cpp`.
- After an ESPHome update, compare `captive_portal.cpp`, `dns_server_esp32_idf.*` and
  `WiFiComponent`'s calls to `start()` and `end()` with the new version.

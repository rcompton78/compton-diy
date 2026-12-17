#pragma once

// Guition P4 frames ship with two ESP32-P4 chip revisions that need separate
// firmware builds (COM-690): v3.x silicon and the older pre-v3 (v1.x)
// engineering samples. The tap-to-show IP overlay names the chip's revision
// (COM-865) so a frame's owner can tell which build it takes without a USB
// cable. `revision` is ESP-IDF's encoding, major * 100 + minor, as returned
// by esp_chip_info()'s `revision` field (v3.2 is 302).
inline const char *esp32p4_revision_label(unsigned revision) { return revision >= 300 ? "v3" : "pre-v3"; }

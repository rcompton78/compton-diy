#pragma once
#include <stdint.h>

// The care-button strip's palette and its store catalog (COM-888). No Arduino or TFT_eSPI types,
// so host-tests/test_strip_colors.cpp can check every colour's readability with plain g++.
// All colours are RGB565.

// The icons, the same on every strip colour.
static constexpr uint16_t C_FISH     = 0xFD20;  // treat button fish (orange)
static constexpr uint16_t C_YARN     = 0xF811;  // play button yarn ball (magenta/berry)
static constexpr uint16_t C_WATER    = 0x04FF;  // water button droplet (blue)
static constexpr uint16_t C_MEDS     = 0xF800;  // meds button cross (red)
static constexpr uint16_t C_MEDS_BOTTLE = 0xFFFF;  // meds button bottle (white)
static constexpr uint16_t C_MEDS_CAP = 0x7BEF;  // meds button bottle cap (grey)
static constexpr uint16_t C_ICON_OFF = 0x528A;  // any icon whose button does nothing right now

// One look for the strip. The icons sit on the buttons, never on `base`: they vanish on most of
// these colours (the fish on tangerine, the droplet on lavender), so the buttons stay a very dark
// shade of `base` instead.
struct StripPalette {
    uint16_t base;    // behind the buttons
    uint16_t btn;     // a button that does something
    uint16_t btnOff;  // a greyed-out one (see careButtonActive())
};

// The free default, used when no colour is equipped.
static constexpr StripPalette STRIP_DEFAULT = {0x0000, 0x2965, 0x10C3};

struct StripColor {
    const char* id;
    const char* label;
    StripPalette palette;
    const char* webColor;  // CSS hex approximation of `base`, for its label in the config UI
};

// Owned as a bitmask by index, so only ever append. Ids are suffixed "_strip" because store ids
// must be unique across every catalog (assertStoreIdsUnique()). Each `base` is the matching
// blanket's. A new colour's buttons must pass host-tests/test_strip_colors.cpp.
static constexpr StripColor STRIP_COLORS[] = {
    {"dusty_blue_strip",    "Dusty Blue",    {0x4BB6, 0x10E5, 0x0862}, "#6b8cae"},
    {"baby_blue_strip",     "Baby Blue",     {0x8E7E, 0x1925, 0x0882}, "#89CFF0"},
    {"lavender_strip",      "Lavender",      {0xB3FB, 0x20C5, 0x1042}, "#b57edc"},
    {"flamingo_pink_strip", "Flamingo Pink", {0xFD16, 0x28C3, 0x1061}, "#FCA3B7"},
    {"lemon_yellow_strip",  "Lemon Yellow",  {0xF6CB, 0x2922, 0x1080}, "#F7D959"},
    {"apple_green_strip",   "Apple Green",   {0xC711, 0x2163, 0x10A1}, "#C2E189"},
    {"tangerine_strip",     "Tangerine",     {0xFD2A, 0x28E1, 0x1060}, "#FFA552"},
    {"cream_strip",         "Cream",         {0xFFFA, 0x2964, 0x10A2}, "#e8d9b5"},
};
static constexpr int STRIP_COLOR_COUNT = sizeof(STRIP_COLORS) / sizeof(STRIP_COLORS[0]);
static_assert(STRIP_COLOR_COUNT <= 16, "ownedStripColors bitmask is uint16_t");

/**
 * Which strip colour to draw. Anything that isn't an owned catalog entry (nothing equipped, or an
 * index from a newer firmware's backup) falls back to the default.
 *
 * @param owned Bitmask of owned STRIP_COLORS[] entries.
 * @param equipped The saved equipped index (0xFF = none).
 * @return Index into STRIP_COLORS[], or -1 for STRIP_DEFAULT.
 */
static inline int resolveStripColor(uint16_t owned, uint8_t equipped) {
    return equipped < STRIP_COLOR_COUNT && (owned & (1u << equipped)) ? equipped : -1;
}

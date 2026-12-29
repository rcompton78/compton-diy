// Host-side checks for the care-button strip's colours (COM-888): every icon must be at least as
// readable on each colour's buttons as it is on the default strip's. Run by host-tests/run.sh.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "StripColors.h"

static int failures = 0;

static void check(bool ok, const char* color, const char* what) {
    if (ok) return;
    fprintf(stderr, "strip colour %s: %s\n", color, what);
    failures++;
}

static double linear(double c) { return c <= 0.03928 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }

// WCAG relative luminance and contrast ratio of RGB565 colours.
static double luminance(uint16_t c) {
    return 0.2126 * linear((c >> 11) / 31.0) + 0.7152 * linear(((c >> 5) & 63) / 63.0) + 0.0722 * linear((c & 31) / 31.0);
}
static double contrast(uint16_t a, uint16_t b) {
    double la = luminance(a), lb = luminance(b);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}

int main() {
    static const uint16_t LIT_ICONS[] = {C_FISH, C_YARN, C_WATER, C_MEDS_BOTTLE, C_MEDS_CAP};
    for (int i = 0; i < STRIP_COLOR_COUNT; i++) {
        const StripColor& s = STRIP_COLORS[i];
        const StripPalette& p = s.palette;
        for (uint16_t icon : LIT_ICONS) {
            check(contrast(icon, p.btn) >= contrast(icon, STRIP_DEFAULT.btn), s.id, "a lit icon is harder to read than on the default");
        }
        check(contrast(C_ICON_OFF, p.btnOff) >= contrast(C_ICON_OFF, STRIP_DEFAULT.btnOff), s.id, "the greyed-out icon is harder to read than on the default");
        check(luminance(p.btnOff) < luminance(p.btn), s.id, "a greyed-out button must be darker than a lit one");
        check(contrast(p.base, p.btn) >= 3.0, s.id, "the buttons don't stand out from the strip");
        for (int j = 0; j < i; j++) check(strcmp(s.id, STRIP_COLORS[j].id) != 0, s.id, "duplicate id");
    }

    check(resolveStripColor(0, 0xFF) == -1, "default", "nothing owned or equipped");
    check(resolveStripColor(0, 0) == -1, "default", "equipped but not owned");
    check(resolveStripColor(0x0005, 0xFF) == -1, "default", "owned but unequipped");
    check(resolveStripColor(0x0005, 2) == 2, "default", "owned and equipped");
    check(resolveStripColor(0xFFFF, STRIP_COLOR_COUNT) == -1, "default", "index past the catalog");

    if (failures) return 1;
    printf("strip colours: all checks passed\n");
    return 0;
}

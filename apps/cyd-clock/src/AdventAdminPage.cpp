#include "AdventAdminPage.h"

#include <stdio.h>

#include "AdventCalendar.h"

namespace advent {

// Appends `text` HTML-escaped. The TFT's '\n' line breaks (in the jokes) become spaces, since a
// browser wraps the text itself.
static void appendEscaped(HtmlSink sink, void* ctx, const char* text) {
    char buf[64];
    size_t n = 0;
    for (const char* p = text; *p; p++) {
        const char* rep = nullptr;
        switch (*p) {
            case '&':  rep = "&amp;";  break;
            case '<':  rep = "&lt;";   break;
            case '>':  rep = "&gt;";   break;
            case '"':  rep = "&quot;"; break;
            case '\'': rep = "&#x27;"; break;
            case '\n': rep = " ";      break;
        }
        // Flush first if the longest piece (6 chars) might not fit with the terminator.
        if (n + 7 > sizeof(buf)) {
            buf[n] = '\0';
            sink(ctx, buf);
            n = 0;
        }
        if (rep) {
            while (*rep) buf[n++] = *rep++;
        } else {
            buf[n++] = *p;
        }
    }
    buf[n] = '\0';
    if (n) sink(ctx, buf);
}

static void appendNumber(HtmlSink sink, void* ctx, unsigned long v) {
    char buf[24];  // enough for a 64-bit unsigned long (20 digits) plus the terminator
    snprintf(buf, sizeof(buf), "%lu", v);
    sink(ctx, buf);
}

int highlightDoor(int mmdd, bool preview, uint8_t previewDay) {
    if (preview) return previewDay <= DOOR_COUNT ? previewDay : 0;
    if (mmdd < 1201 || mmdd > 1200 + DOOR_COUNT) return 0;  // also -1 (clock not synced)
    return mmdd - 1200;
}

// The reward cell's contents for door `day` (1..DOOR_COUNT).
// `knowsGift` is false when there's no way to tell what an opened gift door gave.
static void appendReward(HtmlSink sink, void* ctx, int day, bool opened, bool knowsGift, const char* giftLabel) {
    const Door& door = DOORS[day - 1];
    switch (door.reward) {
        case Reward::Points:
            appendNumber(sink, ctx, door.value);
            sink(ctx, " points");
            break;
        case Reward::Gift:
            sink(ctx, "Gift: ");
            if (!opened) {
                sink(ctx, "a random store item");
            } else if (!knowsGift) {
                sink(ctx, "opened");
            } else if (giftLabel) {
                appendEscaped(sink, ctx, giftLabel);
            } else {
                appendNumber(sink, ctx, GIFT_FALLBACK_POINTS);
                sink(ctx, " points (nothing left to give)");
            }
            break;
        case Reward::Coupon:
            sink(ctx, "50%-off coupon");
            break;
        case Reward::Joke:
            if (door.value < JOKE_COUNT) {
                sink(ctx, "Joke: ");
                appendEscaped(sink, ctx, JOKES[door.value].question);
                sink(ctx, "<div class='dim'>");
                appendEscaped(sink, ctx, JOKES[door.value].answer);
                sink(ctx, "</div>");
            }
            break;
        case Reward::Ornament:
            if (door.value < ORNAMENT_COUNT) {
                sink(ctx, "Ornament: ");
                appendEscaped(sink, ctx, ORNAMENT_NAMES[door.value]);
            }
            break;
        case Reward::Christmas:
            sink(ctx, "Christmas: ");
            appendNumber(sink, ctx, CHRISTMAS_POINTS);
            sink(ctx, " points and a voucher");
            break;
    }
}

static void appendRow(HtmlSink sink, void* ctx, int day, uint32_t openedMask, int today, int highlight,
                      bool knowsGift, const char* giftLabel) {
    if (day < 1 || day > DOOR_COUNT) return;
    DoorState state = doorState(openedMask, day, today);
    bool isToday = day == highlight;

    sink(ctx, isToday ? "<tr class='today'><td>Dec " : "<tr><td>Dec ");
    appendNumber(sink, ctx, (unsigned long)day);
    if (isToday) sink(ctx, "<div class='dim'>today</div>");
    sink(ctx, "</td><td>");
    appendReward(sink, ctx, day, state == DoorState::Opened, knowsGift, giftLabel);
    switch (state) {
        case DoorState::Opened: sink(ctx, "</td><td class='opened'>Opened</td></tr>"); break;
        case DoorState::Ready:  sink(ctx, "</td><td class='ready'>Ready to open</td></tr>"); break;
        case DoorState::NotYet: sink(ctx, "</td><td class='dim'>Not yet</td></tr>"); break;
    }
}

void appendDoorRow(HtmlSink sink, void* ctx, int day, uint32_t openedMask, int today, int highlight,
                   const char* giftLabel) {
    appendRow(sink, ctx, day, openedMask, today, highlight, true, giftLabel);
}

void appendDoorTable(HtmlSink sink, void* ctx, uint32_t openedMask, int today, int highlight,
                     GiftLabelFn giftLabel) {
    sink(ctx, "<table class='doors'><tr><th>Date</th><th>Reward</th><th>State</th></tr>");
    for (int day = 1; day <= DOOR_COUNT; day++) {
        const Door& door = DOORS[day - 1];
        const char* label = nullptr;
        if (door.reward == Reward::Gift && giftLabel && isOpened(openedMask, day)) label = giftLabel(door.value);
        appendRow(sink, ctx, day, openedMask, today, highlight, giftLabel != nullptr, label);
    }
    sink(ctx, "</table>");
}

}  // namespace advent

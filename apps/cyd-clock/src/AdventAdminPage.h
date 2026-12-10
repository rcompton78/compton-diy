#pragma once
#include <stdint.h>

// The door table on the admin's Advent calendar page, /config/admin/advent (COM-804). Pure
// logic like AdventCalendar.h: no globals, no ConfigManager, no Arduino String, so the host
// tests in host-tests/ can build it with plain g++. main.cpp passes in the config state and
// appends the HTML to its page; the rows come straight from DOORS, JOKES and ORNAMENT_NAMES, so
// the table can't drift from what the clock gives.
namespace advent {

// Receives the page's HTML piece by piece: main.cpp appends to an Arduino String, the tests to a
// std::string.
using HtmlSink = void (*)(void* ctx, const char* text);

// What gift slot `slot` gave, e.g. "Blanket - Dusty Blue", or nullptr when the door gave the
// points fallback. Only asked for opened gift doors, and the result is used before the next call,
// so a static buffer is fine.
using GiftLabelFn = const char* (*)(int slot);

/**
 * The door to highlight as today's: the Preview day while Christmas is in Preview (0 = "all
 * doors", so none), else today's December date up to the 25th. 0 means no door is highlighted.
 * Unlike todayDoor() it ignores ownership and doesn't clamp Dec 26–31 to door 25, since it marks
 * a date, not the highest openable door.
 *
 * @param mmdd       Today's local MMDD, or -1 while the clock isn't synced.
 * @param preview    Whether the Christmas theme week is in Preview.
 * @param previewDay The admin's Preview day: 0 = all doors, 1–25 = that day.
 */
int highlightDoor(int mmdd, bool preview, uint8_t previewDay);

/**
 * Appends door `day`'s table row: its date, its reward (with what an opened gift door gave) and
 * its state. Text from the schedule and `giftLabel` is HTML-escaped.
 *
 * @param openedMask The opened-doors mask (bit day-1).
 * @param today      The highest door that may be opened (todayDoor()), for the state.
 * @param highlight  The door to mark as today's (highlightDoor()).
 * @param giftLabel  For an opened gift door, what it gave, or nullptr for the points fallback.
 *                   Ignored for any other door.
 */
void appendDoorRow(HtmlSink sink, void* ctx, int day, uint32_t openedMask, int today, int highlight,
                   const char* giftLabel);

// Appends the whole table, Dec 1 to Dec 25. `giftLabel` is asked only for opened gift doors. With
// none (nullptr), an opened gift door says only that it's opened, not what it gave.
void appendDoorTable(HtmlSink sink, void* ctx, uint32_t openedMask, int today, int highlight,
                     GiftLabelFn giftLabel);

}  // namespace advent

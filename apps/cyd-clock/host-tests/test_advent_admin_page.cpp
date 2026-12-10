// Host-side tests for the admin's Advent calendar door table (COM-804). Built with plain g++ by
// host-tests/run.sh (the cyd-clock:test target); no Arduino, no device.
#include <stdio.h>
#include <string.h>

#include <string>

#include "AdventAdminPage.h"
#include "AdventCalendar.h"

using namespace advent;

static int failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                 \
        }                                                               \
    } while (0)

static void contains(const std::string& html, const char* needle, int line) {
    if (html.find(needle) == std::string::npos) {
        fprintf(stderr, "%s:%d: expected to find\n  %s\nin\n  %s\n", __FILE__, line, needle, html.c_str());
        failures++;
    }
}
static void lacks(const std::string& html, const char* needle, int line) {
    if (html.find(needle) != std::string::npos) {
        fprintf(stderr, "%s:%d: did not expect\n  %s\nin\n  %s\n", __FILE__, line, needle, html.c_str());
        failures++;
    }
}
#define CONTAINS(html, s) contains(html, s, __LINE__)
#define LACKS(html, s) lacks(html, s, __LINE__)

static void appendTo(void* ctx, const char* text) {
    static_cast<std::string*>(ctx)->append(text);
}

static std::string row(int day, uint32_t mask, int today, int highlight = 0, const char* giftLabel = nullptr) {
    std::string html;
    appendDoorRow(appendTo, &html, day, mask, today, highlight, giftLabel);
    return html;
}

static uint32_t bit(int day) { return 1u << (day - 1); }

static int doorOf(Reward r, int value = -1) {
    for (int d = 1; d <= DOOR_COUNT; d++) {
        if (DOORS[d - 1].reward == r && (value < 0 || DOORS[d - 1].value == value)) return d;
    }
    return 0;
}

static void testRewardTypes() {
    // Points: door 2 is 10 points.
    CHECK(DOORS[1].reward == Reward::Points);
    CONTAINS(row(2, 0, 0), "<td>Dec 2</td><td>10 points</td>");

    // Gift, before opening.
    int gift = doorOf(Reward::Gift);
    CONTAINS(row(gift, 0, 0), "Gift: a random store item");

    // Coupon.
    CONTAINS(row(doorOf(Reward::Coupon), 0, 0), "<td>50%-off coupon</td>");

    // Joke: question and answer, line breaks as spaces, escaped.
    std::string joke = row(doorOf(Reward::Joke, 0), 0, 0);
    CONTAINS(joke, "Joke: What do you call a cat on the beach at Christmas?<div class='dim'>Sandy Claws!</div>");
    LACKS(joke, "\n");
    CONTAINS(row(doorOf(Reward::Joke, 1), 0, 0), "<div class='dim'>Deck the Halls with Balls of Yarn!</div>");

    // Ornament, by name.
    CONTAINS(row(doorOf(Reward::Ornament, 1), 0, 0), "Ornament: gold bell");
    CONTAINS(row(1, 0, 0), "Ornament: red ball");
    CONTAINS(row(24, 0, 0), "Ornament: gingerbread");

    // Christmas.
    CONTAINS(row(25, 0, 0), "<td>Dec 25</td><td>Christmas: 100 points and a voucher</td>");
}

static void testGiftDoors() {
    int gift = doorOf(Reward::Gift);
    // Opened with an item: the item, escaped.
    std::string html = row(gift, bit(gift), gift, 0, "Cat - Tom & Jerry <b>");
    CONTAINS(html, "Gift: Cat - Tom &amp; Jerry &lt;b&gt;");
    LACKS(html, "random store item");
    // Opened with nothing left to give: the fallback points.
    CONTAINS(row(gift, bit(gift), gift, 0, nullptr), "Gift: 50 points (nothing left to give)");
    // Not opened: the label is ignored.
    CONTAINS(row(gift, 0, gift, 0, "Blanket - Dusty Blue"), "Gift: a random store item");
}

static void testStates() {
    // Opened.
    CONTAINS(row(3, bit(3), 10), "<td class='opened'>Opened</td>");
    // Today's door, not opened: ready.
    CONTAINS(row(10, bit(3), 10), "<td class='ready'>Ready to open</td>");
    // A missed earlier door: ready.
    CONTAINS(row(4, bit(3), 10), "<td class='ready'>Ready to open</td>");
    // A later door: not yet.
    CONTAINS(row(11, bit(3), 10), "<td class='dim'>Not yet</td>");
    // Not owned / not December (today = 0): every door not yet.
    CONTAINS(row(1, 0, 0), "<td class='dim'>Not yet</td>");
    // Out-of-range days write nothing.
    CHECK(row(0, 0, 25).empty());
    CHECK(row(26, 0, 25).empty());

    CHECK(doorState(bit(5), 5, 0) == DoorState::Opened);
    CHECK(doorState(0, 5, 5) == DoorState::Ready);
    CHECK(doorState(0, 6, 5) == DoorState::NotYet);
}

static void testHighlight() {
    CONTAINS(row(10, 0, 10, 10), "<tr class='today'><td>Dec 10<div class='dim'>today</div></td>");
    LACKS(row(9, 0, 10, 10), "today");

    // Real dates.
    CHECK(highlightDoor(1210, false, 0) == 10);
    CHECK(highlightDoor(1201, false, 0) == 1);
    CHECK(highlightDoor(1225, false, 0) == 25);
    CHECK(highlightDoor(1226, false, 0) == 0);   // catch-up days have no door of their own
    CHECK(highlightDoor(1130, false, 0) == 0);
    CHECK(highlightDoor(-1, false, 0) == 0);     // clock not synced
    // Preview: the Preview day, whatever the real date; "all doors" highlights none.
    CHECK(highlightDoor(1130, true, 5) == 5);
    CHECK(highlightDoor(1210, true, 0) == 0);
    CHECK(highlightDoor(1210, true, 30) == 0);
    // In Preview, "today" for the states is todayDoor()'s Preview day, so the table matches the clock.
    int today = todayDoor(true, 1130, true, 5);
    CHECK(today == 5);
    CONTAINS(row(5, 0, today, highlightDoor(1130, true, 5)), "<td class='ready'>Ready to open</td>");
    CONTAINS(row(6, 0, today, highlightDoor(1130, true, 5)), "<td class='dim'>Not yet</td>");
}

static const char* giftLabels(int slot) {
    static const char* const LABELS[GIFT_COUNT] = {"Stuffy - Bear", nullptr, "Right Arm Slot"};
    return LABELS[slot];
}
static int giftCalls = 0;
static const char* countingGiftLabel(int slot) {
    giftCalls++;
    return giftLabels(slot);
}

static void testTable() {
    std::string html;
    int gift0 = doorOf(Reward::Gift, 0), gift1 = doorOf(Reward::Gift, 1), gift2 = doorOf(Reward::Gift, 2);
    uint32_t mask = bit(1) | bit(gift0) | bit(gift1);
    appendDoorTable(appendTo, &html, mask, 15, 15, countingGiftLabel);
    // A row per door, in order.
    size_t rows = 0;
    for (size_t pos = 0; (pos = html.find("<tr", pos)) != std::string::npos; pos++) rows++;
    CHECK(rows == 1 + DOOR_COUNT);
    size_t dec1 = html.find("<td>Dec 1<"), dec2 = html.find("<td>Dec 2<");
    size_t dec24 = html.find("<td>Dec 24<"), dec25 = html.find("<td>Dec 25<");
    CHECK(dec1 != std::string::npos && dec2 != std::string::npos && dec1 < dec2);
    CHECK(dec24 != std::string::npos && dec25 != std::string::npos && dec24 < dec25);
    CHECK(html.rfind("</table>") == html.size() - strlen("</table>"));
    // Only opened gift doors ask for a label.
    CHECK(giftCalls == 2);
    CONTAINS(html, "Gift: Stuffy - Bear");
    CONTAINS(html, "Gift: 50 points (nothing left to give)");
    CHECK(gift2 > 0 && !isOpened(mask, gift2));
    LACKS(html, "Right Arm Slot");  // gift slot 2's door is still shut
    // Exactly one highlighted row.
    size_t todayPos = html.find("class='today'");
    CHECK(todayPos != std::string::npos && todayPos == html.rfind("class='today'"));

    // With no label callback, an opened gift door doesn't claim the points fallback.
    std::string bare;
    appendDoorTable(appendTo, &bare, mask, 15, 0, nullptr);
    CONTAINS(bare, "Gift: opened");
    LACKS(bare, "nothing left to give");
    LACKS(bare, "class='today'");
}

static void testLongEscapedText() {
    // Longer than appendEscaped()'s buffer, with escapes landing on the flush boundary.
    std::string label(200, '&');
    int gift = doorOf(Reward::Gift);
    std::string html = row(gift, bit(gift), gift, 0, label.c_str());
    std::string expected;
    for (int i = 0; i < 200; i++) expected += "&amp;";
    CONTAINS(html, expected.c_str());
}

int main() {
    testRewardTypes();
    testGiftDoors();
    testStates();
    testHighlight();
    testTable();
    testLongEscapedText();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("advent admin page: all checks passed\n");
    return 0;
}

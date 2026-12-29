#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFiManager.h>
#include <WiFi.h>
#include <NTPClient.h>
#include <WiFiUdp.h>

#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_ota_ops.h>

#include "../include/Config.h"
#include "ConfigManager.h"
#include "WeatherClient.h"
#include "OtaUpdateClient.h"
#include "AdventAdminPage.h"
#include "AdventCalendar.h"
#include "AdventCalendarUi.h"
#include "StripColors.h"
#if defined(BOARD_FREENOVE_S3) || defined(BOARD_CYD_CAP)
#include "Ft6336uTouch.h"
#else
#include "Xpt2046Touch.h"
#endif

// ── Layout (portrait 240×320, USB at bottom) ─────────────────────────────────
static constexpr int CX        = 120;
static constexpr int HEADER_Y  = 0,   HEADER_H  = 40;
static constexpr int ANIMAL_Y  = 40,  ANIMAL_H  = 225;
static constexpr int STRIP_Y   = ANIMAL_Y + ANIMAL_H, STRIP_H = 55;  // care buttons (COM-887)
static_assert(STRIP_Y + STRIP_H == 320, "the zones must fill the screen");

static constexpr int CAT_CX = 120;
static constexpr int CAT_CY = ANIMAL_Y + ANIMAL_H - 88;  // feet just above the name label, spare height above the ears

// Care-button strip (COM-887): four equal slots across the bottom, left to right in this order.
// Meds keeps its slot while the cat is healthy, greyed out, so the other buttons never move.
enum class CareButton : uint8_t { Play, Treat, Water, Meds };
static constexpr int CARE_BTN_COUNT  = 4;
static constexpr int CARE_SLOT_W     = 240 / CARE_BTN_COUNT;  // a whole slot is the touch target
static constexpr int CARE_BTN_MARGIN = 3;
static constexpr int CARE_BTN_W      = CARE_SLOT_W - 2 * CARE_BTN_MARGIN;
static constexpr int CARE_BTN_Y      = STRIP_Y + 7, CARE_BTN_H = STRIP_H - 13;
static constexpr int CARE_ICON_CY    = CARE_BTN_Y + CARE_BTN_H / 2;

// The cat's name label, centred at the bottom of the animal zone. Cleared before each redraw.
static constexpr int NAME_LABEL_X = 55, NAME_LABEL_W = 130, NAME_LABEL_H = 27;

// Gamification: point award per care action, only when it actually addressed a real need
static constexpr uint32_t POINTS_TREAT = 5;
static constexpr uint32_t POINTS_PLAY  = 3;
static constexpr uint32_t POINTS_WATER = 3;
static constexpr uint32_t POINTS_MEDS  = 8;

// Gamification: lifetime XP / level system, layered on top of spendable `points`.
// XP is awarded 1:1 with points from the same 4 care actions and the store cheat; it
// never decreases. Level requires a gently-increasing amount of XP each step (not flat,
// not exponential): level L->L+1 costs LEVEL_XP_BASE + LEVEL_XP_STEP*(L-1) XP.
static constexpr uint32_t LEVEL_XP_BASE = 20;
static constexpr uint32_t LEVEL_XP_STEP = 10;
static constexpr uint32_t MILESTONE_LEVEL_INTERVAL = 5;   // bonus every 5 levels
static constexpr uint32_t MILESTONE_BONUS_POINTS   = 25;  // spendable points granted at each milestone

// Gamification: store item costs
static constexpr uint32_t STORE_COST_TEDDY    = 60;
static constexpr uint32_t STORE_COST_BUNNY    = 60;
static constexpr uint32_t STORE_COST_SQUIRREL = 150;
static constexpr uint32_t STORE_COST_PENGUIN  = 150;
static constexpr uint32_t STORE_COST_UNICORN  = 150;
static constexpr uint32_t STORE_COST_SNOWMAN  = 150;
static constexpr uint32_t STORE_COST_PIKACHU  = 300;  // top tier: licensed-character premium, priced above the squirrel/penguin/unicorn/snowman 150 tier
static constexpr uint32_t STORE_COST_EEVEE    = 300;  // same top tier as Pikachu — also a licensed-character premium
static constexpr uint32_t STORE_COST_SYLVEON  = 300;  // same top tier as Pikachu/Eevee — also a licensed-character premium
static constexpr uint32_t STORE_COST_UMBREON  = 300;  // same top tier as Pikachu/Eevee/Sylveon — also a licensed-character premium
static constexpr uint32_t STORE_COST_BLANKET  = 40;  // per blanket color
static constexpr uint32_t STORE_COST_ROOM_THEME = 40;  // per flat-color room theme, matches blanket pricing
static constexpr uint32_t STORE_COST_STRIP_COLOR = 40;  // per button-strip color (COM-888), matches blanket pricing
static constexpr uint32_t STORE_COST_STARRY_NIGHT = 200;  // premium: has real art (moon + stars), not just a flat fill
static constexpr uint32_t STORE_COST_SIX_SEVEN = 200;  // premium: has real art (rotated digit pairs), not just a flat fill
static constexpr uint32_t STORE_COST_SKY = 200;  // premium: has real art (clouds + rainbow), not just a flat fill
static constexpr uint32_t STORE_COST_CAT_COLOR_SOLID   = 100;  // black, grey — flat recolor
static constexpr uint32_t STORE_COST_CAT_COLOR_PATTERN = 200;  // tabby, calico — real stripe/patch art
static constexpr uint32_t STORE_COST_ACCESSORY_BOW = 50;
static constexpr uint32_t STORE_COST_ACCESSORY_GLASSES = 50;  // matches bow pricing — same "flat recolor-tier" accessory
static constexpr uint32_t STORE_COST_RIGHT_ARM_SLOT = 200;  // one-time unlock, not per-stuffy
static constexpr uint32_t STORE_COST_HOCKEY_STICK = 100;
static constexpr uint32_t STORE_COST_MAGIC_WAND = 100;
// December-only Christmas items (COM-637), priced like their everyday counterparts: the antlers
// sit with the toys (real art, not a recolor), the reindeer with the premium Snowman/Penguin tier.
// Cozy Fireplace and the Frosted Christmas Tree use STORE_COST_LEGENDARY; Candy Cane Glasses and
// Frosted Tree Sunglasses use STORE_COST_ACCESSORY_GLASSES.
static constexpr uint32_t STORE_COST_REINDEER_ANTLERS = 100;
static constexpr uint32_t STORE_COST_REINDEER = 150;
// Legendary tier (COM-382): the top-of-store price shared by every legendary item (COM-375 to
// COM-378 reuse it too), just above the Pikachu/Eevee/Sylveon/Umbreon 300 tier. Any item priced at or above it
// gets the gold "LEGENDARY" store tag — see appendStoreItemTags() — so keep every non-legendary price
// below it.
static constexpr uint32_t STORE_COST_LEGENDARY = 350;

// Touch calibration — print "Touch: x= y=" from serial to tune
static constexpr int TX_MIN = 300, TX_MAX = 3800;
static constexpr int TY_MIN = 300, TY_MAX = 3800;
static constexpr unsigned long TOUCH_DEBOUNCE_MS = 350;

// Palette
static constexpr uint16_t C_CAT   = TFT_WHITE;
static constexpr uint16_t C_PINK  = 0xFD1A;  // rose pink — also the nose color, so this brightens both
static constexpr uint16_t C_BOW_MAGENTA = 0xF81F;  // deliberately distinct from C_PINK (the
                                                    // inner-ear color) so the bow reads as a
                                                    // separate object rather than blending in
static constexpr uint16_t C_BOW_HOT_PINK  = 0xF8B2;  // brighter/truer pink than C_BOW_MAGENTA
static constexpr uint16_t C_BOW_PURPLE    = 0x939B;  // medium purple
static constexpr uint16_t C_BOW_BABY_BLUE = 0x8E7E;  // baby blue
// Below: DIY-107 bow/blanket color parity — matches the six blanket colors that didn't
// already have a bow counterpart, reusing each blanket's own `base` value (see
// BLANKET_COLORS below) so the two slots look identical when equipped together.
static constexpr uint16_t C_BOW_DUSTY_BLUE    = 0x4BB6;  // matches the Dusty Blue blanket
static constexpr uint16_t C_BOW_CREAM         = 0xFFFA;  // matches the Cream blanket
static constexpr uint16_t C_BOW_LEMON_YELLOW  = 0xF6CB;  // matches the Lemon Yellow blanket
static constexpr uint16_t C_BOW_APPLE_GREEN   = 0xC711;  // matches the Apple Green blanket
static constexpr uint16_t C_BOW_TANGERINE     = 0xFD2A;  // matches the Tangerine blanket
static constexpr uint16_t C_BOW_FLAMINGO_PINK = 0xFD16;  // matches the Flamingo Pink blanket
static constexpr uint16_t C_GLASSES_RIM  = 0xFC18;  // pink rim (same pink family as the unicorn horn)
static constexpr uint16_t C_GLASSES_LENS = 0x2945;  // dark tinted lens — same charcoal as C_DARK
static constexpr uint16_t C_DARK  = 0x2945;  // charcoal
static constexpr uint16_t C_SEP   = 0x39E7;  // separator
// The care-button strip's colors, icons included, are in StripColors.h (COM-888).
static constexpr uint16_t C_BACT  = 0x065F;  // active button
static constexpr uint16_t C_DIM   = 0x7BEF;  // dim text
static constexpr uint16_t C_RUMBLE = 0xFC98;  // hunger line animation (warm peach)
static constexpr uint16_t C_ZZZ    = 0x7BFF;  // boredom "Zz" overlay (dim blue-gray)
static constexpr uint16_t C_SLEEP_DIM = 0x632C;  // dim gray-blue, for the sleep-screen clock (~40% brightness)
static constexpr uint16_t C_SICK   = 0x9E66;  // queasy cheek blush (sickly green)
static constexpr uint16_t C_NEW_ITEM = 0x07FF;  // points balance flash color, hinting at an unseen store item (cyan)
static constexpr uint16_t C_BEAR     = 0x9A46;  // teddy bear peeking out beside the head (brown)
static constexpr uint16_t C_BUNNY    = 0xC618;  // grey bunny peeking out beside the head (grey)
static constexpr uint16_t C_SQUIRREL = 0xCA25;  // red squirrel peeking out beside the head (rust orange)
static constexpr uint16_t C_PENGUIN      = 0x0000;  // penguin peeking out beside the head (black)
static constexpr uint16_t C_PENGUIN_BEAK = 0xFD20;  // penguin beak/feet (orange)
static constexpr uint16_t C_UNICORN      = TFT_WHITE;  // unicorn peeking out beside the head (white)
static constexpr uint16_t C_UNICORN_HORN = 0xFC18;  // unicorn horn (pink) — kept as its own constant
                                                     // rather than reusing C_PINK, so retuning one
                                                     // doesn't shift the other
static constexpr uint16_t C_SNOWMAN        = 0xDEFB;  // snowman peeking out beside the head (pale snow-blue, distinct from plain TFT_WHITE)
static constexpr uint16_t C_SNOWMAN_COAL   = 0x0000;  // snowman hat/eyes/buttons (coal black)
static constexpr uint16_t C_SNOWMAN_CARROT = 0xFD20;  // snowman nose (orange) — same hex as C_FISH/C_PENGUIN_BEAK by
                                                       // coincidence, not intentional reuse; kept as its own constant
                                                       // so retuning one doesn't silently shift the other two
static constexpr uint16_t C_PIKACHU        = 0xFFE0;  // pikachu peeking out beside the head (bright yellow)
static constexpr uint16_t C_PIKACHU_CHEEK  = 0xF800;  // pikachu's red cheek patches — fixed, not accent-colored, since it's the character's signature feature
static constexpr uint16_t C_PIKACHU_MARK   = 0x0000;  // pikachu ear tips and tail-bolt tip (black)
static constexpr uint16_t C_EEVEE       = 0xC4AC;  // eevee peeking out beside the head (warm tan/brown fur, ~#c4966a)
static constexpr uint16_t C_EEVEE_DARK  = 0x8AE7;  // eevee's ear tips — a noticeably darker brown than the body fur (~#8c5d3c)
static constexpr uint16_t C_EEVEE_LIGHT = 0xEED7;  // eevee's neck ruff, inner ears, and tail tip — light beige, brightened further (~#eeddc0) so it reads as clearly distinct from the C_EEVEE body brown on-device rather than blending in; fixed like pikachu's cheeks, not accent-colored
static constexpr uint16_t C_EEVEE_BLACK = 0x0000;  // eevee's eyes, nose, and mouth (COM-266) — pure black like C_PIKACHU_MARK, distinct from the C_EEVEE_DARK ear-tip brown and from the shared charcoal C_DARK used for other stuffies' faces
static constexpr uint16_t C_SYLVEON       = 0xFFBE;  // sylveon's body and face (~#f8f4f6) — white with a faint pink tint, carried by the pink/blue trim below so it doesn't read as the snowman/unicorn
static constexpr uint16_t C_SYLVEON_PINK  = 0xF517;  // sylveon's ears, head tuft, tail, feet, and bows (~#f0a0b8); fixed like eevee's colors, not accent-colored
static constexpr uint16_t C_SYLVEON_BLUE  = 0x75DE;  // sylveon's inner ears, eyes, head-bow knot, and feeler-ribbon tips (~#70b8f0)
static constexpr uint16_t C_SYLVEON_BLACK = 0x0000;  // sylveon's nose and mouth (her eyes have no pupil) — pure black like C_EEVEE_BLACK
// Umbreon (COM-508), sampled from the Pokémon HOME render. The body is charcoal rather than
// black for the same reason as the black cat's 0x1082: it has to stay visible on the black
// Starry Night / 6-7 backdrops and the Hogwarts castle.
static constexpr uint16_t C_UMBREON      = 0x3A29;  // umbreon's body, face, ears and tail (~#3c4448)
static constexpr uint16_t C_UMBREON_DARK = 0x1082;  // umbreon's pupils and mouth — same near-black as the black cat
static constexpr uint16_t C_UMBREON_RING = 0xFEC8;  // umbreon's glowing rings (~#f8d840); fixed like eevee's colors, not accent-colored
static constexpr uint16_t C_UMBREON_EYE  = 0xF988;  // umbreon's red eyes (~#f83040)
static constexpr uint16_t C_PARTY_HAT      = 0x939B;  // party hat cone — same purple as C_BOW_PURPLE
static constexpr uint16_t C_PARTY_HAT_TRIM = 0xF6CB;  // party hat base band/pompom — same yellow as C_BOW_LEMON_YELLOW
// Bold, saturated colors rather than pastels — the birthday theme's own room-theme backdrop
// (0xFCF3, pale pink, see drawBirthdayBackground()) is what these render against once the
// theme applies both, so anything close to that pale pink washes out (learned the hard way
// from the cupcake stuffy this replaced, DIY-108).
static constexpr uint16_t C_BALLOON_GLASSES_RED  = TFT_RED;     // one balloon lens
static constexpr uint16_t C_BALLOON_GLASSES_BLUE = 0x001F;      // the other balloon lens (true blue)

// Halloween theme-week colors (COM-379). The Haunted Night backdrop is dark purple, so the
// same DIY-108 contrast lesson applies in reverse: nothing that has to read against the sky
// may be a dark purple/black without an outline (hence the witch hat's lavender rim), and the
// bright pieces (moon, pumpkin, candy corn, ghost) are saturated, flat fills with no fine detail.
static constexpr uint16_t C_HAUNTED_SKY      = 0x2888;  // deep purple sky (~#2a1245)
static constexpr uint16_t C_HAUNTED_STAR     = 0xCDDD;  // faint lavender stars (~#c8b8e8)
static constexpr uint16_t C_HAUNTED_MOON     = 0xFCC3;  // big orange moon (~#ff9a1f)
static constexpr uint16_t C_HAUNTED_CRATER   = 0xE3C2;  // darker orange moon craters (~#e07a10)
static constexpr uint16_t C_HAUNTED_HILL     = 0x1044;  // near-black hill along the floor (~#140b20)
static constexpr uint16_t C_PUMPKIN          = 0xFBC0;  // jack-o'-lantern skin, candy-corn middle band (~#ff7a00)
static constexpr uint16_t C_PUMPKIN_RIDGE    = 0xD2E0;  // jack-o'-lantern ridges (~#d45f00)
static constexpr uint16_t C_PUMPKIN_STEM     = 0x3BE5;  // jack-o'-lantern stem (~#3a7d2c)
static constexpr uint16_t C_CANDLE_GLOW      = 0xFF09;  // lit jack-o'-lantern face, witch-hat buckle (~#ffe14d)
static constexpr uint16_t C_GHOST            = 0xF79F;  // Oct 31 ghost (~#f2f2ff)

// Hogwarts at Night colors (COM-378). The sky doubles as the theme's bgColor, so the lake along
// the floor (behind the cat's name) is the same flat navy and text erases leave no boxes there.
static constexpr uint16_t C_HOGWARTS_SKY    = 0x1129;  // navy sky and lake (~#10244a)
static constexpr uint16_t C_HOGWARTS_CASTLE = 0x0000;  // black castle silhouette
static constexpr uint16_t C_HOGWARTS_WINDOW = 0xFE68;  // warm lit window (~#ffcc44)
static constexpr uint16_t C_HOGWARTS_GLINT  = 0xA3C5;  // dim gold window reflection on the lake (~#a07828)
static constexpr uint16_t C_HOGWARTS_TAIL   = 0x8DDF;  // shooting-star tail (~#8fb8ff)

// Haunted Pumpkin Patch colors (COM-503). The sky doubles as the theme's bgColor, so the strip
// under the hill (behind the cat's name) stays this flat purple, like Hogwarts' lake. The moon,
// pumpkins and candle glow reuse the Haunted Night colors above.
static constexpr uint16_t C_PUMPKIN_PATCH_SKY  = 0x2087;  // purple-black sky (~#24103c)
static constexpr uint16_t C_PUMPKIN_PATCH_LAND = 0x0000;  // black hill and haunted house
static constexpr uint16_t C_PUMPKIN_PATCH_FOG  = 0x49CC;  // low fog wisps (~#4a3a66)
static constexpr uint16_t C_PUMPKIN_FACE_DIM   = 0xA240;  // guttering jack-o'-lantern face (~#a04800)
static constexpr uint16_t C_WITCH_HAT        = 0x0000;  // witch hat cone/brim (black)
static constexpr uint16_t C_WITCH_HAT_RIM    = 0x9B5A;  // 1px lavender outline so the black hat reads on the sky and on a black cat (~#9b6bd6)
static constexpr uint16_t C_WITCH_HAT_BAND   = 0xFC40;  // witch hat band, candy-corn temple arms (~#ff8a00)
static constexpr uint16_t C_CANDY_CORN_TOP   = 0xFE83;  // candy-corn lens wide yellow band (~#ffd21f)

// Christmas theme-week colors (COM-636). Christmas Night's sky doubles as the theme's bgColor, which
// the "Zz" and badge text erase to; the ground behind the cat's name is C_XMAS_DRIFT. The Santa
// hat's white fur gets a grey outline so it doesn't vanish on a white cat.
static constexpr uint16_t C_XMAS_SKY        = 0x08A6;  // deep navy night sky (~#081430)
static constexpr uint16_t C_XMAS_SNOW       = 0xEF9F;  // the mound under the tree and the window sill's snow, a cool white (~#e8f0ff)
static constexpr uint16_t C_XMAS_DRIFT      = 0x5B72;  // snowy ground at dusk (~#5a6e94)
static constexpr uint16_t C_XMAS_TREE       = 0x1BC6;  // tree and tree-lens green (~#1f7a30)
static constexpr uint16_t C_XMAS_TREE_DARK  = 0x12C5;  // shaded tree tiers (~#145a28)
static constexpr uint16_t C_XMAS_FROST      = 0x4D13;  // Frosted Christmas Tree's and tree sunglasses' blue-green needles (~#4aa09c)
static constexpr uint16_t C_XMAS_FROST_DARK = 0x2C0D;  // the same, shaded side (~#29826b)
static constexpr uint16_t C_XMAS_SNOW_SHADE = 0xAE5C;  // shaded edge of the snow on its branches (~#adcae6)
static constexpr uint16_t C_XMAS_TRUNK      = 0x69E3;  // tree trunk (~#6b3e1e)
static constexpr uint16_t C_XMAS_GOLD       = 0xFEA0;  // tree-top star, tree-glasses stars and arms (~#ffd400)
static constexpr uint16_t C_XMAS_WIRE       = 0x2204;  // light-string wire (~#204020)
static constexpr uint16_t C_XMAS_BULB_BLUE  = 0x3D9F;  // blue light bulb (~#38b0ff)
static constexpr uint16_t C_SANTA_RED       = 0xD104;  // Santa hat, red present (~#d42020)
static constexpr uint16_t C_SANTA_FUR_LINE  = 0xA534;  // grey outline around the hat's white fur (~#a0a4a0)

// December-only Christmas store items (COM-637). The Cozy Fireplace wall doubles as that theme's
// bgColor, so every text cell over the backdrop (badge column, "Zz", the cat's name) erases to it.
static constexpr uint16_t C_FIREPLACE_WALL   = 0x48E2;  // warm deep-red wallpaper (~#4a1c14)
static constexpr uint16_t C_FIREPLACE_BRICK  = 0x89C4;  // brick (~#8c3a24)
static constexpr uint16_t C_FIREPLACE_MORTAR = 0x5943;  // mortar lines (~#5a2a1e)
static constexpr uint16_t C_FIREPLACE_HEARTH = 0x1040;  // the dark firebox (~#120806)
static constexpr uint16_t C_FIREPLACE_WOOD   = 0x3902;  // mantel shadow, log ends (~#3c2210)
static constexpr uint16_t C_FIREPLACE_FLOOR     = 0x5A46;  // floorboards (~#5a4830)
static constexpr uint16_t C_FIREPLACE_FLOOR_GAP = 0x41A4;  // the gaps between them (~#403420)
static constexpr uint16_t C_FIRE_CORE        = 0xFF94;  // pale-yellow flame core (~#fff0a0)
static constexpr uint16_t C_ANTLER           = 0xB3C8;  // antler tan (~#b07840)
static constexpr uint16_t C_ANTLER_LINE      = 0x4962;  // antler outline, so it reads on a pale or dark cat (~#4a2c14)
static constexpr uint16_t C_REINDEER         = 0x8AC6;  // reindeer stuffy fur (~#8a5a32)

// Legendary Harry Potter items (COM-382). The Sorting Hat is charcoal (COM-447, brown before), so
// its dark fill reads on pale furs and pale themes, while its mid-grey outline and creases are what
// separate it from a black cat and the dark themes (black, navy, plum) and keep the crumples and
// face legible. It stays distinct from the witch hat's pure black and lavender rim. The crest's
// house colors are saturated flat fills inside a C_DARK outline, the same contrast recipe as the
// candy-corn lenses above.
static constexpr uint16_t C_SORTING_HAT       = 0x39E7;  // charcoal hat body (~#3c3c3c)
static constexpr uint16_t C_SORTING_HAT_PATCH = 0x2104;  // darker shaded flank and brim fold (~#202020)
static constexpr uint16_t C_SORTING_HAT_LINE  = 0x7BCF;  // grey rim, crumple and face creases (~#787878)
static constexpr uint16_t C_CREST_RED    = 0xA8C4;  // Gryffindor quarter (~#ae1820)
static constexpr uint16_t C_CREST_GREEN  = 0x1BC7;  // Slytherin quarter (~#1c7a3c)
static constexpr uint16_t C_CREST_BLUE   = 0x2298;  // Ravenclaw quarter (~#2350c0)
static constexpr uint16_t C_CREST_YELLOW = 0xF623;  // Hufflepuff quarter (~#f5c518)
static constexpr uint16_t C_CREST_GOLD   = 0xED86;  // centre plate behind the "H" (~#e8b030)

// Toy catalog colors (DIY-110) — first entry is the mini hockey stick.
static constexpr uint16_t C_HOCKEY_SHAFT = 0xA145;  // wood-tone shaft (tan/brown)
static constexpr uint16_t C_HOCKEY_TAPE  = 0x0000;  // tape color on a light background (black);
                                                     // flips to white on a dark background — see
                                                     // drawHockeyStickHeld()'s tapeColor computation.
                                                     // Shared by both taped regions (grip + blade).
static constexpr uint16_t C_WAND_SHAFT = 0xA145;    // same wood-tone shaft as the hockey stick
static constexpr uint16_t C_WAND_TIP   = 0xFEA0;    // star tip (gold/yellow)

// Blanket color catalog — each color is purchased separately in the store and can be
// equipped independently in the dressing room. `id` is the stable identifier used in
// store/dressing-room form posts and persisted config; never reorder/reuse indices for
// a different color, since ownership is stored as a bitmask keyed by array index.
struct BlanketColor {
    const char* id;
    const char* label;
    uint16_t base;
    uint16_t trim;
    const char* webColor;  // CSS hex approximation of `base`, for coloring its label in the config UI
};
static constexpr BlanketColor BLANKET_COLORS[] = {
    {"dusty_blue",    "Dusty Blue",    0x4BB6, 0xD69A, "#6b8cae"},  // cozy dusty-blue blanket, warm cream fold trim
    {"cream",         "Cream",         0xFFFA, 0xCD51, "#e8d9b5"},  // soft cream blanket, tan fold trim
    {"blush_pink",    "Blush Pink",    0xF619, 0xDB92, "#e6a8bc"},  // blush pink blanket, deeper rose fold trim
    {"lavender",      "Lavender",      0xB3FB, 0xE69E, "#b57edc"},  // lavender blanket, pale lilac fold trim
    {"lemon_yellow",  "Lemon Yellow",  0xF6CB, 0xD502, "#F7D959"},  // Bambu PLA Lemon Yellow blanket, mustard-gold fold trim
    {"apple_green",   "Apple Green",   0xC711, 0x7D2A, "#C2E189"},  // Bambu PLA Apple Green blanket, deeper leaf-green fold trim
    {"tangerine",     "Tangerine",     0xFD2A, 0xD3E5, "#FFA552"},  // warm orange blanket, burnt-orange fold trim
    {"flamingo_pink", "Flamingo Pink", 0xFD16, 0xBBD1, "#FCA3B7"},  // vibrant flamingo-pink blanket, deeper rose fold trim
    // Below: DIY-107 bow/blanket color parity — matches the four bow accessory colors that
    // didn't already have a blanket counterpart, using each bow's own base color as `base`
    // (see C_BOW_* above) so the two slots look identical when equipped together.
    {"magenta",       "Magenta",       0xF81F, 0xA014, "#FF00FF"},  // matches the Magenta bow, deeper magenta fold trim
    {"hot_pink_blanket", "Hot Pink",   0xF8B2, 0xA06B, "#FF1493"},  // matches the Hot Pink bow, deeper rose fold trim; id suffixed "_blanket" since "hot_pink" is already the cat color's id (assertStoreIdsUnique() requires globally unique ids)
    {"purple",        "Purple",        0x939B, 0x5A51, "#9370DB"},  // matches the Purple bow, deeper purple fold trim
    {"baby_blue",     "Baby Blue",     0x8E7E, 0x5413, "#89CFF0"},  // matches the Baby Blue bow, deeper blue fold trim
};
static constexpr int BLANKET_COLOR_COUNT = sizeof(BLANKET_COLORS) / sizeof(BLANKET_COLORS[0]);
static_assert(BLANKET_COLOR_COUNT <= 16, "ownedBlanketColors bitmask is uint16_t");

// Pattern accent colors for the two patterned cat colors below — kept as named constants
// since both the catalog and the pattern-drawing functions reference them.
static constexpr uint16_t C_TABBY_BASE   = 0xD46A;  // warm tan/orange base fur
static constexpr uint16_t C_TABBY_STRIPE = 0x7A23;  // dark brown stripes
static constexpr uint16_t C_CALICO_ORANGE = C_FISH;  // ginger patches — reuses the treat-button orange
static constexpr uint16_t C_CALICO_BLACK  = 0x1082;  // black patches — same tone as the solid "black" cat, for the same C_DARK contrast reason

// Two solid pink shades, shipped as separate purchasable colors rather than one — kept
// as their own constants rather than reusing C_PINK/C_BOW_HOT_PINK, so retuning one doesn't
// shift the others.
static constexpr uint16_t C_CAT_PINK_SOFT = 0xFE7A;  // light pastel pink fur (~#ffd1dc)
static constexpr uint16_t C_CAT_PINK_HOT  = 0xFB56;  // hot pink fur (~#ff69b4)

// Tabby/calico pattern art, layered on top of the base fill. Split into a head pass
// (called after the head fill, before eyes/nose/whiskers/mouth so those still paint
// cleanly on top of any overlap) and a body pass (called after body/paws/tail, so
// patches sit on the finished silhouette). First-pass geometry — expect to tune after
// seeing it on real hardware. Forward-declared here (like the stuffy draw functions
// below) so CAT_COLORS[] can reference them directly; defined later alongside drawCat(),
// since they need `tft`, declared further down.
static void drawTabbyHeadPattern(int cx, int cy);
static void drawTabbyBodyPattern(int cx, int cy);
static void drawCalicoHeadPattern(int cx, int cy);
static void drawCalicoBodyPattern(int cx, int cy);

// Cat color catalog — same purchase/equip model as blanket colors. White (C_CAT) is the
// default and always available, so it's not itself a catalog entry: an unowned/unequipped
// state (equippedCatColorIndex() == -1) simply falls back to C_CAT rather than needing a
// "free" bit. `id` is the stable identifier used in store/dressing-room form posts and
// persisted config; never reorder/reuse indices for a different color, since ownership is
// stored as a bitmask keyed by array index. `drawHeadPattern`/`drawBodyPattern` are nullptr
// for flat colors; tabby/calico layer real stripe/patch art on top of `fill` via drawCat().
struct CatColor {
    const char* id;
    const char* label;
    uint16_t fill;
    const char* webColor;  // CSS hex approximation of `fill`, for coloring its label in the config UI
    bool cuteEyes;  // smaller eyes with a higher pupil-to-sclera ratio, instead of the default wide-eyed look
    uint32_t cost;
    void (*drawHeadPattern)(int cx, int cy);
    void (*drawBodyPattern)(int cx, int cy);
};
static constexpr CatColor CAT_COLORS[] = {
    // Not literal 0x0000 — C_DARK (whiskers/mouth/closed-eye lines) is a charcoal
    // 0x2945, which would nearly vanish against pure black. This dark grey keeps those
    // details visible while still reading as "black cat".
    // webColor is #fff, not the near-black fill above — that's for the store/dressing-room
    // label text, which would be nearly invisible against the page's own dark background.
    {"black",    "Black",    0x1082,          "#ffffff", false, STORE_COST_CAT_COLOR_SOLID,   nullptr,               nullptr},
    {"grey",     "Grey",     0x8410,          "#808080", true,  STORE_COST_CAT_COLOR_SOLID,   nullptr,               nullptr},
    {"tabby",    "Tabby",    C_TABBY_BASE,    "#c89050", false, STORE_COST_CAT_COLOR_PATTERN, drawTabbyHeadPattern,  drawTabbyBodyPattern},
    {"calico",   "Calico",   TFT_WHITE,       "#ffffff", false, STORE_COST_CAT_COLOR_PATTERN, drawCalicoHeadPattern, drawCalicoBodyPattern},
    {"pink",     "Pink",     C_CAT_PINK_SOFT, "#ffd1dc", false, STORE_COST_CAT_COLOR_SOLID,   nullptr,               nullptr},
    {"hot_pink", "Hot Pink", C_CAT_PINK_HOT,  "#ff69b4", false, STORE_COST_CAT_COLOR_SOLID,   nullptr,               nullptr},
};
static constexpr int CAT_COLOR_COUNT = sizeof(CAT_COLORS) / sizeof(CAT_COLORS[0]);
static_assert(CAT_COLOR_COUNT <= CAT_NAME_SLOTS, "increase ConfigManager's CAT_NAME_SLOTS to fit CAT_COLORS");

// Forward-declared for the same reason as the tabby/calico pattern functions above —
// ACCESSORIES[] needs to reference these before drawCat() (and `tft`) are declared. All four
// share one shape (drawBowShape(), defined alongside these) and differ only by color.
static void drawBowMagenta(int cx, int cy);
static void drawBowHotPink(int cx, int cy);
static void drawBowPurple(int cx, int cy);
static void drawBowBabyBlue(int cx, int cy);
static void drawBowDustyBlue(int cx, int cy);
static void drawBowCream(int cx, int cy);
static void drawBowLemonYellow(int cx, int cy);
static void drawBowAppleGreen(int cx, int cy);
static void drawBowTangerine(int cx, int cy);
static void drawBowFlamingoPink(int cx, int cy);

// Forward-declared for the same reason as the bow functions above. Unlike the bows, this one
// isn't store-purchasable — see isStoreAccessory() below.
static void drawPartyHat(int cx, int cy);
static void drawWitchHat(int cx, int cy);
static void drawSortingHat(int cx, int cy);
static void drawSantaHat(int cx, int cy);
static void drawReindeerAntlers(int cx, int cy);

// Accessory catalog — same purchase/equip model as cat colors, but layered independently
// on top of whichever cat color is equipped (an accessory works with any fur color). `id` is
// the stable identifier used in store/dressing-room form posts and persisted config; never
// reorder/reuse indices, since ownership is stored as a bitmask keyed by array index. Note
// "bow"'s label is "Magenta Bow", not "Pink Bow" — id stays as originally shipped (it's the
// persisted/bitmask key) even though the store-facing name changed once "Hot Pink" was added
// as the brighter, truer pink.
struct Accessory {
    const char* id;
    const char* label;
    uint32_t cost;
    const char* webColor;  // CSS hex approximation, for coloring its label in the config UI
    void (*draw)(int cx, int cy);  // paints the accessory onto the cat sprite
};
static constexpr Accessory ACCESSORIES[] = {
    {"bow",           "Magenta Bow",   STORE_COST_ACCESSORY_BOW, "#FF00FF", drawBowMagenta},
    {"bow_hot_pink",  "Hot Pink Bow",  STORE_COST_ACCESSORY_BOW, "#FF1493", drawBowHotPink},
    {"bow_purple",    "Purple Bow",    STORE_COST_ACCESSORY_BOW, "#9370DB", drawBowPurple},
    {"bow_baby_blue", "Baby Blue Bow", STORE_COST_ACCESSORY_BOW, "#89CFF0", drawBowBabyBlue},
    // Below: DIY-107 bow/blanket color parity — matches the six blanket colors that didn't
    // already have a bow counterpart.
    {"bow_dusty_blue",    "Dusty Blue Bow",    STORE_COST_ACCESSORY_BOW, "#6b8cae", drawBowDustyBlue},
    {"bow_cream",         "Cream Bow",         STORE_COST_ACCESSORY_BOW, "#e8d9b5", drawBowCream},
    {"bow_lemon_yellow",  "Lemon Yellow Bow",  STORE_COST_ACCESSORY_BOW, "#F7D959", drawBowLemonYellow},
    {"bow_apple_green",   "Apple Green Bow",   STORE_COST_ACCESSORY_BOW, "#C2E189", drawBowAppleGreen},
    {"bow_tangerine",     "Tangerine Bow",     STORE_COST_ACCESSORY_BOW, "#FFA552", drawBowTangerine},
    {"bow_flamingo_pink", "Flamingo Pink Bow", STORE_COST_ACCESSORY_BOW, "#FCA3B7", drawBowFlamingoPink},
    // Below: theme-week exclusives (DIY-108), at the fixed ACCESSORY_IDX_* indices below. Never
    // store-purchasable (store rendering/purchase code skips them via isStoreAccessory()); owned
    // only for the duration of an active theme week, granted/revoked by
    // applyThemeWeekCosmetics()/revertThemeWeekCosmetics().
    {"party_hat", "Party Hat", 0, "#9370DB", drawPartyHat},
    {"witch_hat", "Witch Hat", 0, "#FF8A00", drawWitchHat},  // Halloween (COM-379)
    // Below: store-purchasable again (COM-382). Appended after the theme-week block rather than
    // inserted before it: ownership is a bitmask keyed by index, so shifting the party/witch hat
    // down a slot would hand their bits to a different item on any device (or backup) that owned
    // one mid-theme-week. Store code skips the theme-week entries with isStoreAccessory() instead
    // of assuming the purchasable entries are a contiguous prefix.
    {"sorting_hat", "Sorting Hat", STORE_COST_LEGENDARY, "#A8A8A8", drawSortingHat},
    // Theme-week exclusive again (cost 0), appended after the Sorting Hat for the same
    // index-keyed-bitmask reason: never insert, only append.
    {"santa_hat", "Santa Hat", 0, "#D42020", drawSantaHat},  // Christmas (COM-636)
    // December-only store item (COM-637): sold only while isChristmasStoreOpen(); owners keep it
    // all year. See CHRISTMAS_STORE_ITEMS[].
    {"reindeer_antlers", "Reindeer Antlers", STORE_COST_REINDEER_ANTLERS, "#C8925A", drawReindeerAntlers},
};
static constexpr int ACCESSORY_COUNT = sizeof(ACCESSORIES) / sizeof(ACCESSORIES[0]);
static_assert(ACCESSORY_COUNT <= 16, "ownedAccessories bitmask is uint16_t");
// Catalog index of each theme-week-exclusive accessory, for applyThemeWeekCosmetics()/
// revertThemeWeekCosmetics(). Fixed, not derived from the catalog size, since store-purchasable
// entries now also sit after them (the Sorting Hat, COM-382). A future theme's hat is appended
// with cost 0 and gets its own fixed index here.
static constexpr int ACCESSORY_IDX_PARTY_HAT = 10;
static constexpr int ACCESSORY_IDX_WITCH_HAT = 11;
static constexpr int ACCESSORY_IDX_SANTA_HAT = 13;
static_assert(ACCESSORY_COUNT > ACCESSORY_IDX_SANTA_HAT, "theme-week accessory indices out of range");
static_assert(ACCESSORIES[ACCESSORY_IDX_PARTY_HAT].cost == 0 && ACCESSORIES[ACCESSORY_IDX_WITCH_HAT].cost == 0 &&
              ACCESSORIES[ACCESSORY_IDX_SANTA_HAT].cost == 0,
              "theme-week exclusives must be cost 0, or isStoreAccessory() would put them in the store");
// The December-only Reindeer Antlers (COM-637), at a fixed index for CHRISTMAS_STORE_ITEMS[].
static constexpr int ACCESSORY_IDX_REINDEER_ANTLERS = 14;
static_assert(ACCESSORY_COUNT > ACCESSORY_IDX_REINDEER_ANTLERS && ACCESSORIES[ACCESSORY_IDX_REINDEER_ANTLERS].cost > 0,
              "Christmas store accessory index out of range, or not priced");

/**
 * Whether an ACCESSORIES[] entry can be bought in the store. The invariant is
 * **store-purchasable ⇔ cost > 0**: theme-week exclusives must be cost 0, and every real store
 * item must cost more than 0, so a cost-0 entry is always a deliberate "not for sale". Store
 * rendering and purchase code use this rather than an index bound, since the store-purchasable
 * entries aren't a contiguous prefix: the theme-week exclusives sit in the middle of the catalog
 * (see the Sorting Hat).
 *
 * @param i Index into ACCESSORIES[].
 * @return true if the entry has a price, false for the cost-0 theme-week exclusives.
 */
static constexpr bool isStoreAccessory(int i) {
    return ACCESSORIES[i].cost > 0;
}

// Forward-declared for the same reason as the bow functions above — GLASSES[] needs this
// before drawCat() (and `tft`) are declared.
static void drawSunglassesPinkRim(int cx, int cy);

// Forward-declared for the same reason. Unlike the sunglasses above, these three aren't
// store-purchasable — see isStoreGlasses() below.
static void drawBalloonSunglasses(int cx, int cy);
static void drawCandyCornSunglasses(int cx, int cy);
static void drawChristmasTreeGlasses(int cx, int cy);
static void drawCandyCaneGlasses(int cx, int cy);
static void drawFrostedTreeSunglasses(int cx, int cy);

// Glasses catalog — a separate accessory slot from ACCESSORIES[] (own store section, own
// dressing-room control, own owned/equipped bitmask), even though the struct shape and
// purchase/equip model are identical. Kept as its own catalog rather than folded into
// ACCESSORIES[] because glasses sit on the face (drawn after the eyes) while the head
// accessories above sit on the head (drawn before the eyes) — mixing the two into one
// catalog/bitmask would mean drawCat() couldn't just draw "the equipped accessory" in one
// place, but would need to branch on which kind it is anyway.
struct Glasses {
    const char* id;
    const char* label;
    uint32_t cost;
    const char* webColor;  // CSS hex approximation, for coloring its label in the config UI
    void (*draw)(int cx, int cy);  // paints the glasses onto the cat sprite, over the eyes
};
static constexpr Glasses GLASSES[] = {
    {"sunglasses_pink", "Pink-Rim Sunglasses", STORE_COST_ACCESSORY_GLASSES, "#FF80C0", drawSunglassesPinkRim},
    // Below: theme-week exclusives (DIY-108), cost 0 so isStoreGlasses() keeps them out of the store.
    {"balloon_sunglasses", "Birthday Balloon Sunglasses", 0, "#FF0000", drawBalloonSunglasses},
    {"candy_corn_sunglasses", "Candy Corn Sunglasses", 0, "#FFD21F", drawCandyCornSunglasses},  // Halloween (COM-379)
    {"christmas_tree_glasses", "Christmas Tree Glasses", 0, "#2E9E48", drawChristmasTreeGlasses},  // Christmas (COM-636)
    // December-only store item (COM-637), appended after the theme-week block (index-keyed
    // bitmask: never insert, only append). See CHRISTMAS_STORE_ITEMS[].
    {"candy_cane_glasses", "Candy Cane Glasses", STORE_COST_ACCESSORY_GLASSES, "#FF5050", drawCandyCaneGlasses},
    // December-only as well (COM-946), matching the Frosted Christmas Tree backdrop.
    {"frosted_tree_sunglasses", "Frosted Tree Sunglasses", STORE_COST_ACCESSORY_GLASSES, "#8FD8D2", drawFrostedTreeSunglasses},
};
static constexpr int GLASSES_COUNT = sizeof(GLASSES) / sizeof(GLASSES[0]);
static_assert(GLASSES_COUNT <= 8, "ownedGlasses bitmask is uint8_t");
// Catalog index of each theme-week-exclusive pair, and of the December-only store pairs.
// Fixed, not derived from the catalog size, since a store entry now sits after the exclusives.
static constexpr int GLASSES_IDX_BALLOON        = 1;
static constexpr int GLASSES_IDX_CANDY_CORN     = 2;
static constexpr int GLASSES_IDX_CHRISTMAS_TREE = 3;
static constexpr int GLASSES_IDX_CANDY_CANE     = 4;
static constexpr int GLASSES_IDX_FROSTED_TREE   = 5;
static_assert(GLASSES_COUNT > GLASSES_IDX_FROSTED_TREE, "glasses indices out of range");
static_assert(GLASSES[GLASSES_IDX_BALLOON].cost == 0 && GLASSES[GLASSES_IDX_CANDY_CORN].cost == 0 &&
              GLASSES[GLASSES_IDX_CHRISTMAS_TREE].cost == 0,
              "theme-week exclusives must be cost 0, or isStoreGlasses() would put them in the store");

/**
 * Whether a GLASSES[] entry can be bought in the store: the same **store-purchasable ⇔ cost > 0**
 * invariant as isStoreAccessory(). Glasses used to bound the store to a prefix instead, which
 * stopped working once a store entry (Candy Cane Glasses, COM-637) was appended after the
 * theme-week block.
 *
 * @param i Index into GLASSES[].
 * @return true if the entry has a price, false for the cost-0 theme-week exclusives.
 */
static constexpr bool isStoreGlasses(int i) {
    return GLASSES[i].cost > 0;
}

// Forward-declared for the same reason as the bow functions above.
static void drawHogwartsCrest(int cx, int cy);
static void drawGryffindorBadge(int cx, int cy);

// Chest badge catalog (COM-382) — a fourth worn-cosmetic slot alongside ACCESSORIES[] (head),
// GLASSES[] (face) and the right-arm items, with its own store section, dressing-room control and
// owned/equipped bitmask. Same struct shape and purchase/equip model as GLASSES[]; kept separate
// for the same reason glasses are: it draws at its own point in drawCat() (last, over the chest).
// `id` is the persisted/form key; never reorder or reuse indices.
struct Badge {
    const char* id;
    const char* label;
    uint32_t cost;
    const char* webColor;  // CSS hex approximation, for coloring its label in the config UI
    void (*draw)(int cx, int cy);  // paints the badge onto the cat's chest
};
static constexpr Badge BADGES[] = {
    {"hogwarts_crest", "Hogwarts Crest", STORE_COST_LEGENDARY, "#E8B030", drawHogwartsCrest},
    {"gryffindor_badge", "Gryffindor Badge", STORE_COST_LEGENDARY, "#E04848", drawGryffindorBadge},  // COM-448
};
static constexpr int BADGE_COUNT = sizeof(BADGES) / sizeof(BADGES[0]);
static_assert(BADGE_COUNT <= 8, "ownedBadges bitmask is uint8_t");

// Forward declarations: each stuffy's sleep-scene art, defined further below alongside
// drawSleepingCat(). Declared here so the STUFFIES[] catalog can reference them directly —
// picking the equipped stuffy's shape is then a plain function-pointer call, no per-stuffy
// branching needed at the call site.
static void drawTeddyPeeking(int cx, int cy, uint16_t accentColor);
static void drawTeddyFull(int cx, int cy, uint16_t accentColor);
static void drawBunnyPeeking(int cx, int cy, uint16_t accentColor);
static void drawBunnyFull(int cx, int cy, uint16_t accentColor);
static void drawSquirrelPeeking(int cx, int cy, uint16_t accentColor);
static void drawSquirrelFull(int cx, int cy, uint16_t accentColor);
static void drawPenguinPeeking(int cx, int cy, uint16_t accentColor);
static void drawPenguinFull(int cx, int cy, uint16_t accentColor);
static void drawUnicornPeeking(int cx, int cy, uint16_t accentColor);
static void drawUnicornFull(int cx, int cy, uint16_t accentColor);
static void drawSnowmanPeeking(int cx, int cy, uint16_t accentColor);
static void drawSnowmanFull(int cx, int cy, uint16_t accentColor);
static void drawPikachuPeeking(int cx, int cy, uint16_t accentColor);
static void drawPikachuFull(int cx, int cy, uint16_t accentColor);
static void drawEeveePeeking(int cx, int cy, uint16_t accentColor);
static void drawEeveeFull(int cx, int cy, uint16_t accentColor);
static void drawSylveonPeeking(int cx, int cy, uint16_t accentColor);
static void drawSylveonFull(int cx, int cy, uint16_t accentColor);
static void drawUmbreonPeeking(int cx, int cy, uint16_t accentColor);
static void drawUmbreonFull(int cx, int cy, uint16_t accentColor);
static void drawTeddyHeld(int cx, int cy, uint16_t accentColor);
static void drawBunnyHeld(int cx, int cy, uint16_t accentColor);
static void drawSquirrelHeld(int cx, int cy, uint16_t accentColor);
static void drawPenguinHeld(int cx, int cy, uint16_t accentColor);
static void drawUnicornHeld(int cx, int cy, uint16_t accentColor);
static void drawSnowmanHeld(int cx, int cy, uint16_t accentColor);
static void drawPikachuHeld(int cx, int cy, uint16_t accentColor);
static void drawEeveeHeld(int cx, int cy, uint16_t accentColor);
static void drawSylveonHeld(int cx, int cy, uint16_t accentColor);
static void drawUmbreonHeld(int cx, int cy, uint16_t accentColor);
static void drawTeddyHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawBunnyHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawSquirrelHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawPenguinHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawUnicornHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawSnowmanHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawPikachuHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawEeveeHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawSylveonHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawUmbreonHeldPeeking(int cx, int cy, uint16_t accentColor);
static void drawReindeerPeeking(int cx, int cy, uint16_t accentColor);
static void drawReindeerFull(int cx, int cy, uint16_t accentColor);
static void drawReindeerHeld(int cx, int cy, uint16_t accentColor);
static void drawReindeerHeldPeeking(int cx, int cy, uint16_t accentColor);

// Stuffy catalog — same purchase/equip model as blanket colors, so more stuffies can be
// added later without changing the store/dressing-room plumbing. `id` is the stable
// identifier used in store/dressing-room form requests; ConfigManager persists ownership
// as an `ownedStuffies` bitmask and the equipped selection as a numeric `equippedStuffy`
// index (both keyed by catalog position), not the string id. `drawPeeking`/`drawFull` are
// the sleep-scene art for this stuffy — only one stuffy is ever equipped there at a time
// (see equippedStuffyIndex()), so equipping the bunny replaces the teddy bear at night
// rather than showing both. `drawHeld`/`drawHeldPeeking` are a separate pair for the
// right-arm slot (equippedStuffyRightIndex(), DIY-64), independent of the left slot above —
// the same stuffy can be drawPeeking/drawFull on the left and drawHeld on the right at once.
// `drawHeld` mirrors `drawFull` exactly (full head+body, anchored on the right instead of
// the left) and `drawHeldPeeking` mirrors `drawPeeking` (head only), so the right-arm slot
// looks exactly like the left one, just facing the other way. drawRightArmStuffy() (see
// below) picks between them: `drawHeld` for day and blanket-less night, `drawHeldPeeking`
// once a blanket would otherwise cover `drawHeld`'s body.
struct Stuffy {
    const char* id;
    const char* label;
    uint32_t cost;
    void (*drawPeeking)(int cx, int cy, uint16_t accentColor);
    void (*drawFull)(int cx, int cy, uint16_t accentColor);
    void (*drawHeld)(int cx, int cy, uint16_t accentColor);
    void (*drawHeldPeeking)(int cx, int cy, uint16_t accentColor);
};
static constexpr Stuffy STUFFIES[] = {
    {"teddy",    "Teddy Bear",   STORE_COST_TEDDY,    drawTeddyPeeking,    drawTeddyFull,    drawTeddyHeld,    drawTeddyHeldPeeking},
    {"bunny",    "Grey Bunny",   STORE_COST_BUNNY,    drawBunnyPeeking,    drawBunnyFull,    drawBunnyHeld,    drawBunnyHeldPeeking},
    {"squirrel", "Red Squirrel", STORE_COST_SQUIRREL, drawSquirrelPeeking, drawSquirrelFull, drawSquirrelHeld, drawSquirrelHeldPeeking},
    {"penguin",  "Penguin",      STORE_COST_PENGUIN,  drawPenguinPeeking,  drawPenguinFull,  drawPenguinHeld,  drawPenguinHeldPeeking},
    {"unicorn",  "White Unicorn", STORE_COST_UNICORN, drawUnicornPeeking,  drawUnicornFull,  drawUnicornHeld, drawUnicornHeldPeeking},
    {"snowman",  "Snowman",      STORE_COST_SNOWMAN,  drawSnowmanPeeking,  drawSnowmanFull,  drawSnowmanHeld, drawSnowmanHeldPeeking},
    {"pikachu",  "Pikachu",      STORE_COST_PIKACHU,  drawPikachuPeeking,  drawPikachuFull,  drawPikachuHeld, drawPikachuHeldPeeking},
    {"eevee",    "Eevee",        STORE_COST_EEVEE,    drawEeveePeeking,    drawEeveeFull,    drawEeveeHeld,   drawEeveeHeldPeeking},
    {"sylveon",  "Sylveon",      STORE_COST_SYLVEON,  drawSylveonPeeking,  drawSylveonFull,  drawSylveonHeld, drawSylveonHeldPeeking},
    {"umbreon",  "Umbreon",      STORE_COST_UMBREON,  drawUmbreonPeeking,  drawUmbreonFull,  drawUmbreonHeld, drawUmbreonHeldPeeking},
    // December-only store item (COM-637): sold only while isChristmasStoreOpen(); owners keep it
    // all year. See CHRISTMAS_STORE_ITEMS[].
    {"reindeer", "Reindeer",     STORE_COST_REINDEER, drawReindeerPeeking, drawReindeerFull, drawReindeerHeld, drawReindeerHeldPeeking},
};
static constexpr int STUFFY_COUNT = sizeof(STUFFIES) / sizeof(STUFFIES[0]);
static_assert(STUFFY_COUNT <= 16, "ownedStuffies bitmask is uint16_t");
static constexpr int STUFFY_IDX_REINDEER = 10;
static_assert(STUFFY_COUNT > STUFFY_IDX_REINDEER, "stuffy index out of range");

// Forward declaration: the mini hockey stick's art, defined further below alongside
// drawTeddyHead() and friends. Declared here so the TOYS[] catalog can reference it
// directly, same as the stuffy draw-function forward declarations above.
static void drawHockeyStickHeld(int cx, int cy);
// Forward declaration: the magic wand's art (DIY-111), same reasoning as drawHockeyStickHeld()
// above — declared here so the TOYS[] catalog can reference it directly.
static void drawMagicWandHeld(int cx, int cy);

// Toy catalog (DIY-110) — a category parallel to STUFFIES[] above, sharing the right-arm
// slot (rightArmSlotUnlocked, DIY-64) with the right-arm stuffy rather than getting a slot of
// its own: on-device testing showed the toy read better held in the same right-arm spot than
// the originally-specced left arm, but that spot is already a held item's home, so the two
// are mutually exclusive sub-categories of one slot (equippedRightArmKind picks which, if
// either) rather than each getting independent space — see equippedToyIndex() and
// drawRightArmToy(). Equipping a toy there requires the same rightArmSlotUnlocked purchase
// as a stuffy does; owning the toy itself (ownedToys) is still its own, separate purchase,
// same as owning a stuffy is separate from unlocking the slot. `id` is the stable identifier
// used in store/dressing-room form requests; ConfigManager persists ownership as an
// `ownedToys` bitmask and the equipped selection as a numeric `equippedToy` index (both
// keyed by catalog position), not the string id. Only one toy is ever equipped at a time —
// unlike stuffies there's no second-copy purchase, since a toy only ever occupies the one
// shared right-arm spot, never two at once.
struct Toy {
    const char* id;
    const char* label;
    uint32_t cost;
    void (*drawHeld)(int cx, int cy);
};
static constexpr Toy TOYS[] = {
    {"hockey_stick", "Mini Hockey Stick", STORE_COST_HOCKEY_STICK, drawHockeyStickHeld},
    {"magic_wand", "Magic Wand", STORE_COST_MAGIC_WAND, drawMagicWandHeld},
};
static constexpr int TOY_COUNT = sizeof(TOYS) / sizeof(TOYS[0]);
static_assert(TOY_COUNT <= 16, "ownedToys bitmask is uint16_t");

// Forward declaration: shared flat-color backdrop for themes with no dedicated art of their
// own, defined further below alongside drawSleepingCat(). Declared here so the ROOM_THEMES[]
// catalog can reference it directly, same as the stuffy draw-function forward declarations
// above. Reads its color from the equipped theme's own `bgColor` field — a future theme with
// real art (starry night, moon, fireplace) would instead point at its own dedicated function.
static void drawFlatThemeBackground(int x, int y, int w, int h);

// Forward declaration: Starry Night's dedicated backdrop (moon + fixed star field),
// defined further below alongside drawFlatThemeBackground().
static void drawStarryNightBackground(int x, int y, int w, int h);

// Forward declaration: "6-7" meme theme's dedicated backdrop (rotated digit pairs on
// black), defined further below alongside drawStarryNightBackground().
static void drawSixSevenBackground(int x, int y, int w, int h);

// Forward declaration: "Clear Sky" theme's dedicated backdrop (light blue sky, scattered
// clouds, small rainbow), defined further below alongside drawSixSevenBackground().
static void drawSkyBackground(int x, int y, int w, int h);

// Forward declaration: theme-week-exclusive (DIY-108) "Birthday" backdrop (confetti +
// balloons), defined further below alongside drawSkyBackground().
static void drawBirthdayBackground(int x, int y, int w, int h);

// Forward declaration: theme-week-exclusive (COM-379) "Haunted Night" backdrop (orange moon,
// bats, jack-o'-lantern, plus a ghost on Oct 31), defined further below alongside
// drawBirthdayBackground().
static void drawHauntedNightBackground(int x, int y, int w, int h);

// Forward declaration: legendary (COM-378) "Hogwarts at Night" backdrop (castle silhouette with
// lit windows under a starry sky), defined further below alongside drawHauntedNightBackground().
static void drawHogwartsNightBackground(int x, int y, int w, int h);

// Forward declaration: legendary (COM-503) "Haunted Pumpkin Patch" backdrop (moon, haunted house,
// flickering jack-o'-lanterns, a bat), defined further below alongside
// drawHogwartsNightBackground().
static void drawPumpkinPatchBackground(int x, int y, int w, int h);

// Forward declaration: theme-week-exclusive (COM-636) "Christmas Night" backdrop (lit tree,
// string of lights, snowfall, a snow mound under the tree, plus presents on Dec 25), defined
// further below alongside drawPumpkinPatchBackground().
static void drawChristmasNightBackground(int x, int y, int w, int h);

// Forward declaration: December-only legendary (COM-945) "Frosted Christmas Tree" backdrop, the
// Christmas Night scene with snow on a frosted tree, defined alongside it.
static void drawFrostedTreeBackground(int x, int y, int w, int h);

// Forward declaration: December-only legendary (COM-637) "Cozy Fireplace" backdrop (brick
// fireplace with a flickering fire, stockings, a wreath and a garland), defined further below
// alongside drawChristmasNightBackground().
static void drawCozyFireplaceBackground(int x, int y, int w, int h);

// Room theme catalog — same purchase/equip model as blanket colors and stuffies. `id` is
// the stable identifier used in store/dressing-room form requests; ConfigManager persists
// ownership as an `ownedRoomThemes` bitmask and the equipped selection as a numeric
// `equippedRoomTheme` index (both keyed by catalog position), never reorder/reuse indices.
// `drawBackground` repaints exactly the rect it's given — the shared "erase to whatever's
// behind this" primitive used throughout the animal zone (see zoneFillRect()), not just the
// cat's own box. `bgColor` is a representative solid color for cheap operations like text
// glyph background erasure, where invoking a full rect-painter call isn't practical.
struct RoomTheme {
    const char* id;
    const char* label;
    uint32_t cost;
    uint16_t bgColor;                                   // representative solid color, for cheap text-background erasure
    void (*drawBackground)(int x, int y, int w, int h);  // repaints exactly this rect of the zone's backdrop
    const char* webColor;  // CSS hex approximation of `bgColor`, brightened for legibility on the
                            // config UI's dark page background; nullptr for themes whose backdrop
                            // isn't a straight color (see DIY-42), so the label falls back to white
};
static constexpr RoomTheme ROOM_THEMES[] = {
    // Flat-color placeholders (DIY-38), picked to pair with the blanket palette. Moon /
    // fireplace themes with real art still land in a follow-up card.
    {"midnight",           "Midnight",      STORE_COST_ROOM_THEME,   0x18CE,    drawFlatThemeBackground,   "#5B7FBD"},  // deep navy — pairs with Dusty Blue
    {"twilight",           "Twilight",      STORE_COST_ROOM_THEME,   0x28C8,    drawFlatThemeBackground,   "#9B72CF"},  // deep plum — pairs with Lavender
    {"forest",             "Forest",        STORE_COST_ROOM_THEME,   0x1143,    drawFlatThemeBackground,   "#4CAF6D"},  // deep green — pairs with Apple Green
    {"rosewood",           "Rosewood",      STORE_COST_ROOM_THEME,   0x30A4,    drawFlatThemeBackground,   "#C2687D"},  // deep wine — pairs with Blush Pink
    {"amber",              "Amber",         STORE_COST_ROOM_THEME,   0x28E2,    drawFlatThemeBackground,   "#D9A441"},  // warm deep brown — pairs with Cream & Lemon Yellow
    {"flamingo_pink_room", "Flamingo Pink", STORE_COST_ROOM_THEME,   0xFD16,    drawFlatThemeBackground,   "#FCA3B7"},  // vibrant flamingo-pink — pairs with the Flamingo Pink blanket (DIY-82); id suffixed "_room" since "flamingo_pink" is already the blanket color's id (assertStoreIdsUnique() requires globally unique ids)
    {"starry_night",       "Starry Night",  STORE_COST_STARRY_NIGHT, TFT_BLACK, drawStarryNightBackground, nullptr},  // moon + stars on black — not a straight color, label stays white
    {"six_seven",          "6-7",           STORE_COST_SIX_SEVEN,    TFT_BLACK, drawSixSevenBackground,    nullptr},  // rotated "67" digit pairs on black (DIY-87) — not a straight color, label stays white
    {"clear_sky",          "Clear Sky",     STORE_COST_SKY,          0x5D9C,    drawSkyBackground,         nullptr},  // light blue sky + clouds + rainbow (DIY-90) — not a straight color, label stays white
    // Below: theme-week exclusives (DIY-108), cost 0 so isStoreRoomTheme() keeps them out of the store.
    {"birthday", "Birthday", 0, 0xFCF3, drawBirthdayBackground, nullptr},  // confetti + balloons — not a straight color, label stays white
    {"haunted_night", "Haunted Night", 0, C_HAUNTED_SKY, drawHauntedNightBackground, nullptr},  // Halloween (COM-379): moon + bats + jack-o'-lantern — label stays white
    // Below: store-purchasable again (COM-378). Appended after the theme-week block for the same
    // reason as the Sorting Hat in ACCESSORIES[]: ownership is an index-keyed bitmask, so store
    // code filters with isStoreRoomTheme() rather than assuming a contiguous prefix.
    {"hogwarts_night", "Hogwarts at Night", STORE_COST_LEGENDARY, C_HOGWARTS_SKY, drawHogwartsNightBackground, "#E8B030"},  // legendary: castle + lit windows + shooting star, gold label
    // Legendary, sold only in October (COM-503, see isPumpkinPatchOnSale()); owners keep it all year.
    {"pumpkin_patch", "Haunted Pumpkin Patch", STORE_COST_LEGENDARY, C_PUMPKIN_PATCH_SKY, drawPumpkinPatchBackground, "#FF9A1F"},  // moon + haunted house + flickering jack-o'-lanterns + bat, orange label
    // Theme-week exclusive again (cost 0), appended, never inserted (index-keyed bitmask).
    {"christmas_night", "Christmas Night", 0, C_XMAS_SKY, drawChristmasNightBackground, nullptr},  // Christmas (COM-636): tree + lights + snow — label stays white
    // Legendary, sold only in December (COM-637, see CHRISTMAS_STORE_ITEMS[]); owners keep it all year.
    {"cozy_fireplace", "Cozy Fireplace", STORE_COST_LEGENDARY, C_FIREPLACE_WALL, drawCozyFireplaceBackground, "#FF8A3C"},  // brick fireplace + fire + stockings, ember-orange label
    // Legendary, sold only in December like Cozy Fireplace (COM-945). Its own entry, so the Christmas
    // theme week lending and taking back Christmas Night never touches it.
    {"frosted_tree", "Frosted Christmas Tree", STORE_COST_LEGENDARY, C_XMAS_SKY, drawFrostedTreeBackground, "#8FD8D2"},  // Christmas Night's scene with a snowy tree, frost-teal label
};
static constexpr int ROOM_THEME_COUNT = sizeof(ROOM_THEMES) / sizeof(ROOM_THEMES[0]);
static_assert(ROOM_THEME_COUNT <= 32, "ownedRoomThemes bitmask is uint32_t");
// Catalog index of each theme-week-exclusive room theme. Fixed, not derived from the catalog
// size, since a store-purchasable theme (Hogwarts at Night, COM-378) now sits after them.
static constexpr int ROOM_THEME_IDX_BIRTHDAY       = 9;
static constexpr int ROOM_THEME_IDX_HAUNTED_NIGHT  = 10;
static constexpr int ROOM_THEME_IDX_HOGWARTS_NIGHT = 11;
static constexpr int ROOM_THEME_IDX_PUMPKIN_PATCH  = 12;
static constexpr int ROOM_THEME_IDX_CHRISTMAS      = 13;
static constexpr int ROOM_THEME_IDX_COZY_FIREPLACE = 14;  // December-only store item (COM-637)
static constexpr int ROOM_THEME_IDX_FROSTED_TREE   = 15;  // December-only store item (COM-945)
static_assert(ROOM_THEME_COUNT > ROOM_THEME_IDX_FROSTED_TREE, "room theme indices out of range");
static_assert(ROOM_THEMES[ROOM_THEME_IDX_COZY_FIREPLACE].cost > 0 && ROOM_THEMES[ROOM_THEME_IDX_FROSTED_TREE].cost > 0,
              "a Christmas store item must be priced");
static_assert(ROOM_THEMES[ROOM_THEME_IDX_BIRTHDAY].cost == 0 && ROOM_THEMES[ROOM_THEME_IDX_HAUNTED_NIGHT].cost == 0 &&
              ROOM_THEMES[ROOM_THEME_IDX_CHRISTMAS].cost == 0,
              "theme-week exclusives must be cost 0, or isStoreRoomTheme() would put them in the store");

/**
 * Whether a ROOM_THEMES[] entry can be bought in the store. Same **store-purchasable ⇔ cost > 0**
 * invariant as isStoreAccessory(): the cost-0 theme-week exclusives sit in the middle of the
 * catalog, ahead of Hogwarts at Night.
 *
 * @param i Index into ROOM_THEMES[].
 * @return true if the entry has a price, false for the cost-0 theme-week exclusives.
 */
static constexpr bool isStoreRoomTheme(int i) {
    return ROOM_THEMES[i].cost > 0;
}

// Sentinel stored in equippedBlanketColor/equippedStuffy/equippedRoomTheme to mean
// "explicitly unequipped by the user in the dressing room", as opposed to 0 which means "no
// selection made yet, fall back to the lowest-index owned item" (see
// equippedBlanketIndex()/equippedStuffyIndex()/equippedRoomThemeIndex()). Never a valid
// catalog index since all catalogs stay well under 255 entries.
static constexpr uint8_t EQUIP_NONE = 0xFF;

// Right-arm slot sub-category discriminator (DIY-110 restructure) — the right-arm slot
// (rightArmSlotUnlocked, DIY-64) can hold exactly one of a stuffy or a toy, never both,
// mutually exclusive rather than one silently hiding the other. `equippedStuffyRight` and
// `equippedToy` each keep their own catalog index regardless of which is currently active —
// only `equippedRightArmKind` says which one (if either) actually renders; see
// equippedStuffyRightIndex()/equippedToyIndex().
static constexpr uint8_t RIGHT_ARM_KIND_NONE   = 0;
static constexpr uint8_t RIGHT_ARM_KIND_STUFFY = 1;
static constexpr uint8_t RIGHT_ARM_KIND_TOY    = 2;

// ── Hardware ──────────────────────────────────────────────────────────────────
TFT_eSPI tft;
#if defined(BOARD_FREENOVE_S3) || defined(BOARD_CYD_CAP)
Ft6336uTouch touchDriver(TOUCH_SDA, TOUCH_SCL, TOUCH_RST, TOUCH_IRQ, 240, 320);
#else
Xpt2046Touch touchDriver(TOUCH_CS, TOUCH_IRQ, TOUCH_CLK, TOUCH_MISO, TOUCH_MOSI,
                         240, 320, TX_MIN, TX_MAX, TY_MIN, TY_MAX);
#endif

// Advent calendar overlay (COM-655). The host callbacks are defined in the Advent calendar
// section further down; declared here so the overlay can be a global next to the screen.
static uint32_t adventHostOpenedMask();
static int adventTodayDoor();
static bool isChristmasPreview();
static int localYear();
static bool openAdventDoor(int day);
static const char* adventGiftLabel(int slot);
static const AdventUiHost ADVENT_UI_HOST = {
    adventHostOpenedMask, adventTodayDoor, isChristmasPreview, localYear, openAdventDoor, adventGiftLabel,
};
AdventCalendarUi adventUi(tft, ADVENT_UI_HOST);

// ── Services ──────────────────────────────────────────────────────────────────
WiFiUDP       ntpUDP;
NTPClient     ntpClient(ntpUDP, NTP_SERVER);
ConfigManager configMgr;
WeatherClient weather;
OtaUpdateClient otaClient;
WiFiManager   wm;

// ── Animation ─────────────────────────────────────────────────────────────────
enum class CatMood    { Idle, Happy, Celebrate };
enum class CatStatus  { Content, Peckish, Hungry };   // Content=0-50%, Peckish=50-100%, Hungry=100%+
enum class CatBoredom { Entertained, Bored, VeryBored }; // mirrors CatStatus tiers
enum class CatHealth  { Healthy, Sick };              // random event, cleared by meds
enum class CatThirst  { Hydrated, Thirsty };          // random event, cleared by water

struct Cat {
    CatMood    mood              = CatMood::Idle;
    CatStatus  status            = CatStatus::Content;
    CatBoredom boredom           = CatBoredom::Entertained;
    CatHealth  health            = CatHealth::Healthy;
    CatThirst  thirst            = CatThirst::Hydrated;
    unsigned long since         = 0;
    bool eyeOpen                = true;
    unsigned long lastBlink     = 0;
    uint8_t frame               = 0;
    unsigned long lastFrame     = 0;
    unsigned long lastRumble    = 0;  // for tummy rumble animation
    bool rumbling               = false;
    unsigned long lastZzz       = 0;  // for boredom "Zz" toggle animation
    bool napping                = false;
    unsigned long lastSickCheck = 0;  // for the periodic sick-eligibility roll
    unsigned long lastThirstCheck = 0;  // for the periodic thirst-eligibility roll
} cat;

// ── App state ─────────────────────────────────────────────────────────────────
unsigned long lastWeatherFetch = 0;
unsigned long lastUpdateCheck  = 0;
bool lastUpdateCheckFailed     = false;  // session-only, shown on /config/update, not persisted
bool lastUpdateCheckSkipped    = false;  // session-only — check was skipped (a "dev" build), not persisted
unsigned long lastTouchMs      = 0;
unsigned long showIpUntilMs    = 0;
bool asleep                    = false;  // set each loop before handleTouch(); read by handleTouch()
unsigned long peekUntilMs      = 0;      // 0 = not peeking; mirrors the showIpUntilMs idiom
bool peekingAsleep             = false;  // true while touch-peeking during the sleep window — freezes cat state, draws the sleeping scene
bool sleepScreenActive         = false;  // true once the black sleep screen has been painted this session
bool setupPromptActive         = false;  // true once the first-run "complete setup at <ip>" screen has been painted this session
bool otaUpdatePending          = false;  // an update was found; flash+reboot deferred until awake and past setup
OtaCheckResult pendingOtaUpdate;         // valid only while otaUpdatePending is true
unsigned long forceSickDeadlineMs = 0;   // test-only: armed via /config, 0 = not armed, not persisted
unsigned long forceThirstDeadlineMs = 0; // test-only: armed via /config, 0 = not armed, not persisted

struct Dirty { bool header, animal, strip, eyesOnly, headerTick, hungerLines, zzzFx, animalBg; } dirty = {true, true, true, false, false, false, false, true};
bool pointsFlashOn = false;  // toggled every ~500ms while hasNewStoreItems(); read by drawPoints()
bool saleFlashOn = false;    // toggled every ~500ms while a flash sale is active; read by drawSaleFlash()

// Level-up fireworks: a full-screen takeover (distinct from the small in-zone Celebrate
// animation) that plays once when awardXp() crosses a level boundary, with the milestone
// bonus (if any) flashing on top. Mirrors the sleepScreenActive/setupPromptActive pattern
// of owning the screen directly rather than going through the zone-scoped dirty flags.
struct Fireworks {
    bool active            = false;
    unsigned long since     = 0;  // millis() when triggered
    unsigned long lastFrame = 0;  // millis() of last frame advance
    uint8_t frame           = 0;  // advances every FIREWORKS_FRAME_MS, drives burst radius/color
    uint32_t bonusPoints    = 0;  // milestone bonus earned this level-up, 0 if none
} fireworks;
static constexpr unsigned long FIREWORKS_DURATION_MS = 4500;
static constexpr unsigned long FIREWORKS_FRAME_MS    = 150;


// Forward declarations: resolves the cat's current equipped color index, its body/fill
// color (the equipped store color if owned, else white/C_CAT), and whether it uses the
// smaller "cute" eye style — all defined below alongside equippedBlanketIndex(). Declared
// here so drawEyes()/drawCat() can call them directly, since they're defined before the
// resolvers they depend on.
static int equippedCatColorIndex();
static uint16_t catBodyColor();
static bool catHasCuteEyes();
static int equippedAccessoryIndex();
static int equippedGlassesIndex();
static int equippedBadgeIndex();
static int equippedStuffyRightIndex();
static int equippedBlanketIndex();

// Tabby/calico pattern art bodies (declared earlier alongside CAT_COLORS[]). Head pass
// runs after the head fill but before eyes/nose/whiskers/mouth, so those still paint
// cleanly on top of any overlap; body pass runs after body/paws/tail, so patches sit on
// the finished silhouette. First-pass geometry — expect to tune after real hardware.
static void drawTabbyHeadPattern(int cx, int cy) {
    // Cheek stripes only — no forehead "M" mark
    tft.drawLine(cx - 38, cy - 55, cx - 30, cy - 50, C_TABBY_STRIPE);
    tft.drawLine(cx + 38, cy - 55, cx + 30, cy - 50, C_TABBY_STRIPE);
}
static void drawTabbyBodyPattern(int cx, int cy) {
    // Body bands
    tft.fillRect(cx - 22, cy + 12, 44, 4, C_TABBY_STRIPE);
    tft.fillRect(cx - 22, cy + 26, 44, 4, C_TABBY_STRIPE);
    // Tail rings
    tft.fillRect(cx + 26, cy + 22, 12, 3, C_TABBY_STRIPE);
    tft.fillRect(cx + 26, cy + 36, 12, 3, C_TABBY_STRIPE);
}
static void drawCalicoHeadPattern(int cx, int cy) {
    tft.fillCircle(cx + 28, cy - 50, 12, C_CALICO_ORANGE);
    tft.fillCircle(cx - 26, cy - 30, 10, C_CALICO_BLACK);
}
static void drawCalicoBodyPattern(int cx, int cy) {
    tft.fillCircle(cx - 15, cy + 20, 12, C_CALICO_ORANGE);
    tft.fillCircle(cx + 12, cy + 35, 10, C_CALICO_BLACK);
}

// Accessory art (declared earlier alongside ACCESSORIES[]). Called from drawCat() after the
// head fill/pattern but before eyes, same layering rule as the head patterns above — first-pass
// geometry, expect to tune after real hardware. Every bow color shares this one shape (only the
// fill color differs — see the three thin wrappers below), sitting at the base of the right ear
// (near where the ear triangle at (cx+32, cy-62) meets the head), angled shallowly along that
// ear-to-head edge so it reads as resting against the head rather than floating over the ear
// tip. Every point stays at y <= cy-57, a margin above drawEyes()'s partial blink-redraw rect
// (cx-28..+28, cy-50..-24 — see drawEyes() below) so blinking never erases part of the bow.
static void drawBowShape(int cx, int cy, uint16_t color) {
    // Two wings meeting at a center knot; apex is the knot, each wing's base corners are offset
    // along the ear-edge diagonal (axis) and perpendicular to it (width), mirrored to either side.
    tft.fillTriangle(cx + 25, cy - 70, cx + 16, cy - 83, cx + 10, cy - 66, color);
    tft.fillTriangle(cx + 25, cy - 70, cx + 40, cy - 74, cx + 34, cy - 57, color);
    tft.fillCircle(cx + 25, cy - 70, 5, color);
}
static void drawBowMagenta(int cx, int cy)  { drawBowShape(cx, cy, C_BOW_MAGENTA); }
static void drawBowHotPink(int cx, int cy)  { drawBowShape(cx, cy, C_BOW_HOT_PINK); }
static void drawBowPurple(int cx, int cy)   { drawBowShape(cx, cy, C_BOW_PURPLE); }
static void drawBowBabyBlue(int cx, int cy) { drawBowShape(cx, cy, C_BOW_BABY_BLUE); }
static void drawBowDustyBlue(int cx, int cy)    { drawBowShape(cx, cy, C_BOW_DUSTY_BLUE); }
static void drawBowCream(int cx, int cy)        { drawBowShape(cx, cy, C_BOW_CREAM); }
static void drawBowLemonYellow(int cx, int cy)  { drawBowShape(cx, cy, C_BOW_LEMON_YELLOW); }
static void drawBowAppleGreen(int cx, int cy)   { drawBowShape(cx, cy, C_BOW_APPLE_GREEN); }
static void drawBowTangerine(int cx, int cy)    { drawBowShape(cx, cy, C_BOW_TANGERINE); }
static void drawBowFlamingoPink(int cx, int cy) { drawBowShape(cx, cy, C_BOW_FLAMINGO_PINK); }

// Party hat art (theme-week exclusive, DIY-108). Centered on top of the head, between the
// ears, rather than off to one side like the bows above — apex tops out at cy-86, matching
// the ears' own apex height (see drawCat()'s ear triangles), so it stays inside the cat's
// zoneFillRect() clear rect (cy-88) with a couple pixels of headroom.
static void drawPartyHat(int cx, int cy) {
    tft.fillTriangle(cx - 13, cy - 63, cx + 13, cy - 63, cx, cy - 86, C_PARTY_HAT);
    tft.fillRect(cx - 13, cy - 65, 26, 4, C_PARTY_HAT_TRIM);      // base band
    tft.fillCircle(cx, cy - 86, 4, C_PARTY_HAT_TRIM);             // pompom
    tft.fillCircle(cx - 5, cy - 72, 2, C_PARTY_HAT_TRIM);         // polka dots
    tft.fillCircle(cx + 4, cy - 76, 2, C_PARTY_HAT_TRIM);
}

/**
 * Witch hat (theme-week exclusive, COM-379): a black cone whose tip bends over to the right,
 * on a wide brim, with an orange band and yellow buckle. Each black shape is first painted 1px
 * larger in lavender (C_WITCH_HAT_RIM) to form an outline, so the hat still reads against the
 * Haunted Night sky and on a black cat. The apex stops at cy-87, inside drawCat()'s cy-88
 * clear rect, the same budget as drawPartyHat().
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawWitchHat(int cx, int cy) {
    // Outline pass: the same three shapes, 1px larger.
    tft.fillEllipse(cx, cy - 63, 27, 5, C_WITCH_HAT_RIM);
    tft.fillTriangle(cx - 15, cy - 62, cx + 13, cy - 62, cx + 5, cy - 87, C_WITCH_HAT_RIM);
    tft.fillTriangle(cx + 5, cy - 87, cx + 16, cy - 81, cx + 3, cy - 79, C_WITCH_HAT_RIM);
    // Brim, cone, bent tip.
    tft.fillEllipse(cx, cy - 63, 26, 4, C_WITCH_HAT);
    tft.fillTriangle(cx - 14, cy - 63, cx + 12, cy - 63, cx + 5, cy - 85, C_WITCH_HAT);
    tft.fillTriangle(cx + 5, cy - 85, cx + 14, cy - 81, cx + 4, cy - 80, C_WITCH_HAT);
    // Band + buckle.
    tft.fillRect(cx - 12, cy - 70, 23, 4, C_WITCH_HAT_BAND);
    tft.fillRect(cx - 3, cy - 71, 6, 6, C_CANDLE_GLOW);
    tft.fillRect(cx - 1, cy - 69, 2, 2, C_WITCH_HAT);
}

/**
 * Sorting Hat (legendary, COM-382): a patched charcoal hat (COM-447, brown before) with a wide,
 * droopy brim, a cone crumpled at a kink, a tip that flops to the left, and a face creased into it.
 * It differs from the witch hat above in colour (charcoal with a grey rim, not pure black with a
 * lavender one), silhouette (the tip bends left and droops) and detail
 * (no band or buckle). It sits low over the brow (brim at cy-57), as the Sorting Hat slumps onto
 * Harry, which buys extra height under the cy-87 apex limit that drawCat()'s clear rect sets. The
 * brim outline's lowest row is cy-52, just above drawEyes()'s blink rect (cy-50), so blinking
 * never erases part of the hat. Each body shape is first painted 1px larger in the outline colour,
 * a mid grey that also draws the creases, so the hat doesn't vanish on black or navy themes.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawSortingHat(int cx, int cy) {
    // Outline pass.
    tft.fillEllipse(cx, cy - 57, 32, 5, C_SORTING_HAT_LINE);
    tft.fillTriangle(cx - 17, cy - 57, cx + 17, cy - 57, cx + 2, cy - 83, C_SORTING_HAT_LINE);
    tft.fillTriangle(cx - 6, cy - 74, cx + 7, cy - 79, cx - 10, cy - 87, C_SORTING_HAT_LINE);
    tft.fillTriangle(cx - 11, cy - 87, cx - 5, cy - 83, cx - 21, cy - 77, C_SORTING_HAT_LINE);
    // Brim, lower cone, kinked upper cone, drooping tip.
    tft.fillEllipse(cx, cy - 57, 31, 4, C_SORTING_HAT);
    tft.fillTriangle(cx - 15, cy - 58, cx + 15, cy - 58, cx + 2, cy - 81, C_SORTING_HAT);
    tft.fillTriangle(cx - 5, cy - 75, cx + 6, cy - 78, cx - 10, cy - 86, C_SORTING_HAT);
    tft.fillTriangle(cx - 10, cy - 86, cx - 6, cy - 83, cx - 20, cy - 78, C_SORTING_HAT);
    // Shaded right flank and brim fold, then the crumple line at the kink.
    tft.fillTriangle(cx + 4, cy - 58, cx + 15, cy - 58, cx + 2, cy - 81, C_SORTING_HAT_PATCH);
    tft.fillEllipse(cx + 16, cy - 56, 13, 2, C_SORTING_HAT_PATCH);
    tft.drawLine(cx - 6, cy - 75, cx + 6, cy - 78, C_SORTING_HAT_LINE);
    // Creased face: two brow folds and a seam mouth.
    tft.drawLine(cx - 9, cy - 70, cx - 4, cy - 68, C_SORTING_HAT_LINE);
    tft.drawLine(cx + 1, cy - 68, cx + 7, cy - 70, C_SORTING_HAT_LINE);
    tft.drawLine(cx - 6, cy - 62, cx - 1, cy - 61, C_SORTING_HAT_LINE);
    tft.drawLine(cx - 1, cy - 61, cx + 5, cy - 62, C_SORTING_HAT_LINE);
}

/**
 * Santa hat (theme-week exclusive, COM-636): a red cone whose tip flops over to the right and
 * ends in a white pompom, on a white fur brim. The brim and pompom are white, so each gets a 1px
 * grey outline (C_SANTA_FUR_LINE) to keep them visible on a white cat. The apex stops at cy-86,
 * inside drawCat()'s cy-88 clear rect, and the brim's lowest row (cy-62) stays above
 * drawEyes()'s blink rect (cy-50), like drawPartyHat().
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawSantaHat(int cx, int cy) {
    // Cone, then the flopped tip: apex, a point on the cone's right edge, and the tip.
    tft.fillTriangle(cx - 14, cy - 66, cx + 14, cy - 66, cx + 4, cy - 86, C_SANTA_RED);
    tft.fillTriangle(cx + 4, cy - 86, cx + 9, cy - 76, cx + 20, cy - 76, C_SANTA_RED);
    // Pompom on the tip.
    tft.fillCircle(cx + 21, cy - 75, 4, C_SANTA_FUR_LINE);
    tft.fillCircle(cx + 21, cy - 75, 3, TFT_WHITE);
    // Fur brim across the top of the head.
    tft.fillRoundRect(cx - 18, cy - 69, 36, 8, 3, C_SANTA_FUR_LINE);
    tft.fillRoundRect(cx - 17, cy - 68, 34, 6, 3, TFT_WHITE);
}

// A line `r` px thick each way: the same line redrawn at every offset within a diamond of
// radius r, which keeps diagonal strokes as solid as straight ones.
static void drawThickLine(int x0, int y0, int x1, int y1, int r, uint16_t color) {
    for (int ox = -r; ox <= r; ox++) {
        for (int oy = -r; oy <= r; oy++) {
            if (abs(ox) + abs(oy) <= r) tft.drawLine(x0 + ox, y0 + oy, x1 + ox, y1 + oy, color);
        }
    }
}

// One of drawReindeerAntlers()' antlers as a list of strokes, {x0, y0, x1, y1} relative to the
// cat's center, for the left antler (the right one mirrors x): a beam rising from the top of the
// head with an outer and an inner tine. Every point stays inside drawCat()'s clear rect (x within
// ±50, y from cy-88), counting the 2px outline.
struct AntlerStroke { int8_t x0, y0, x1, y1; };
static constexpr AntlerStroke ANTLER_STROKES[] = {
    {-8, -62, -13, -76}, {-13, -76, -11, -85},  // beam
    {-12, -72, -24, -78}, {-24, -78, -28, -85},  // outer tine
    {-13, -79, -6, -84},                          // inner tine
};

/**
 * Reindeer Antlers (December-only store item, COM-637): two branching tan antlers on top of the
 * head with a sprig of holly between them. Each stroke is drawn first 2px thick in a dark brown
 * outline, then 1px thick in tan, so the antlers read on a pale or a dark cat and on any theme.
 * The holly's lowest row (cy-62) stays above drawEyes()' blink rect (cy-50), like drawSantaHat().
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawReindeerAntlers(int cx, int cy) {
    for (int pass = 0; pass < 2; pass++) {
        int r = pass == 0 ? 2 : 1;
        uint16_t color = pass == 0 ? C_ANTLER_LINE : C_ANTLER;
        for (int side = -1; side <= 1; side += 2) {
            for (const AntlerStroke& st : ANTLER_STROKES) {
                drawThickLine(cx - side * st.x0, cy + st.y0, cx - side * st.x1, cy + st.y1, r, color);
            }
        }
    }
    // Holly: two leaves and three berries.
    tft.fillEllipse(cx - 5, cy - 64, 5, 2, C_XMAS_TREE);
    tft.fillEllipse(cx + 5, cy - 64, 5, 2, C_XMAS_TREE);
    tft.fillCircle(cx - 1, cy - 65, 1, C_SANTA_RED);
    tft.fillCircle(cx + 2, cy - 65, 1, C_SANTA_RED);
    tft.fillCircle(cx, cy - 63, 1, C_SANTA_RED);
}

// Glasses art (declared earlier alongside GLASSES[]). Called from drawCat() after the eyes
// (unlike the bow above, which is drawn before them) so the round lenses sit over the eye
// shapes drawn by drawEyeShapes() at (cx-15/+15, cy-37, r=11). Round rim + round lens per
// eye, joined by a bridge. Note: drawEyes()'s partial blink redraw only repaints the eye
// rect, not these glasses, so blinking is skipped entirely while glasses are equipped (see
// the cat-state update loop) rather than trying to keep a partial redraw path in sync here.
static void drawSunglassesPinkRim(int cx, int cy) {
    tft.fillCircle(cx - 15, cy - 37, 14, C_GLASSES_RIM);
    tft.fillCircle(cx - 15, cy - 37, 11, C_GLASSES_LENS);
    tft.fillCircle(cx + 15, cy - 37, 14, C_GLASSES_RIM);
    tft.fillCircle(cx + 15, cy - 37, 11, C_GLASSES_LENS);
    tft.fillRect(cx - 4, cy - 40, 8, 4, C_GLASSES_RIM);  // bridge
    // Temple arms — from each lens's outer edge back toward the ear/side of the head, so the
    // band reads as wrapping around toward the back rather than the lenses floating free.
    for (int w = -2; w <= 2; w++) {
        tft.drawLine(cx - 29, cy - 37 + w, cx - 43, cy - 47 + w, C_GLASSES_RIM);
        tft.drawLine(cx + 29, cy - 37 + w, cx + 43, cy - 47 + w, C_GLASSES_RIM);
    }
}

// Theme-week-exclusive glasses art (DIY-108) — same layering/temple-arm mechanics as
// drawSunglassesPinkRim() above (see its comment), but each lens is a bold single-color
// balloon silhouette (one red, one blue — see C_BALLOON_GLASSES_RED/BLUE) with a small knot
// and a string hanging down, rather than a rim+lens pair. Deliberately no internal detail on
// the balloons themselves — a flat fill reads clearly at this resolution, same lesson learned
// from the cupcake stuffy this replaced (fine detail/pastel colors don't survive the real
// screen's size and the birthday theme's own pale-pink backdrop).
static void drawBalloonSunglasses(int cx, int cy) {
    tft.fillCircle(cx - 15, cy - 37, 12, C_BALLOON_GLASSES_RED);
    tft.fillTriangle(cx - 18, cy - 26, cx - 12, cy - 26, cx - 15, cy - 22, C_BALLOON_GLASSES_RED);  // knot
    tft.drawLine(cx - 15, cy - 22, cx - 15, cy - 16, C_DARK);  // string

    tft.fillCircle(cx + 15, cy - 37, 12, C_BALLOON_GLASSES_BLUE);
    tft.fillTriangle(cx + 12, cy - 26, cx + 18, cy - 26, cx + 15, cy - 22, C_BALLOON_GLASSES_BLUE);  // knot
    tft.drawLine(cx + 15, cy - 22, cx + 15, cy - 16, C_DARK);  // string

    tft.fillRect(cx - 4, cy - 40, 8, 4, C_GLASSES_RIM);  // bridge
    for (int w = -2; w <= 2; w++) {
        tft.drawLine(cx - 27, cy - 37 + w, cx - 43, cy - 47 + w, C_GLASSES_RIM);
        tft.drawLine(cx + 27, cy - 37 + w, cx + 43, cy - 47 + w, C_GLASSES_RIM);
    }
}

/**
 * One candy-corn lens for drawCandyCornSunglasses(): a point-down triangle split into three
 * equal-height bands (yellow, orange, white tip) with a charcoal outline. The white tip needs
 * that outline to stay visible on a white cat. Each band below the top one is drawn as the
 * whole remaining triangle, and the band above is painted over it, so no trapezoid math is
 * needed.
 *
 * @param lx Lens center x (the eye's x).
 * @param top Y of the lens's wide top edge.
 * @param tip Y of the lens's bottom point.
 * @param hw Half-width of the top edge.
 */
static void drawCandyCornLens(int lx, int top, int tip, int hw) {
    int h = tip - top;
    tft.fillTriangle(lx - hw, top, lx + hw, top, lx, tip, TFT_WHITE);
    // Orange covers the top two thirds: a triangle whose bottom edge sits at the 2/3 line,
    // using the lens's own slope (half-width shrinks linearly to 0 at the tip).
    int y2 = top + h * 2 / 3, hw2 = hw / 3;
    tft.fillTriangle(lx - hw, top, lx + hw, top, lx - hw2, y2, C_PUMPKIN);
    tft.fillTriangle(lx + hw, top, lx + hw2, y2, lx - hw2, y2, C_PUMPKIN);
    int y1 = top + h / 3, hw1 = hw * 2 / 3;
    tft.fillTriangle(lx - hw, top, lx + hw, top, lx - hw1, y1, C_CANDY_CORN_TOP);
    tft.fillTriangle(lx + hw, top, lx + hw1, y1, lx - hw1, y1, C_CANDY_CORN_TOP);
    tft.drawTriangle(lx - hw, top, lx + hw, top, lx, tip, C_DARK);
}

/**
 * Theme-week-exclusive glasses (COM-379): a candy-corn lens over each eye, a charcoal bridge
 * and orange temple arms. Same layering as drawSunglassesPinkRim(): called after the eyes, and
 * the cat skips blinking while any glasses are equipped. The lens narrows to a point where
 * the round eye doesn't, so the eye rect is first repainted with fur color (the same erase
 * drawEyes() does) to keep the sclera from peeking out beside the tip. The lenses read as
 * opaque shades. Like a blink, that erase also covers a tabby/calico head pattern in this rect.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawCandyCornSunglasses(int cx, int cy) {
    tft.fillRect(cx - 28, cy - 50, 56, 26, catBodyColor());
    drawCandyCornLens(cx - 15, cy - 51, cy - 22, 15);
    drawCandyCornLens(cx + 15, cy - 51, cy - 22, 15);
    tft.fillRect(cx - 4, cy - 48, 8, 3, C_DARK);  // bridge
    for (int w = -1; w <= 1; w++) {
        tft.drawLine(cx - 30, cy - 48 + w, cx - 43, cy - 54 + w, C_WITCH_HAT_BAND);
        tft.drawLine(cx + 30, cy - 48 + w, cx + 43, cy - 54 + w, C_WITCH_HAT_BAND);
    }
}

// The gold star on top of a tree lens, shared by drawChristmasTreeLens() and drawFrostedTreeLens().
static void drawTreeLensStar(int lx, int cy) {
    tft.drawFastHLine(lx - 2, cy - 56, 5, C_XMAS_GOLD);
    tft.drawFastVLine(lx, cy - 58, 5, C_XMAS_GOLD);
    tft.drawPixel(lx, cy - 56, TFT_WHITE);
}

// The bridge and temple arms of both tree-shaped pairs, in one color.
static void drawTreeGlassesArms(int cx, int cy, uint16_t color) {
    tft.fillRect(cx - 3, cy - 34, 6, 2, color);  // bridge
    for (int w = -1; w <= 1; w++) {
        tft.drawLine(cx - 24, cy - 34 + w, cx - 43, cy - 47 + w, color);
        tft.drawLine(cx + 24, cy - 34 + w, cx + 43, cy - 47 + w, color);
    }
}

/**
 * One Christmas-tree lens for drawChristmasTreeGlasses(): a point-up green triangle with a
 * charcoal outline, a gold star on top and four ornament dots. Flat fills only, the same
 * no-fine-detail rule as the other theme-week glasses.
 *
 * @param lx Lens center x (the eye's x).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawChristmasTreeLens(int lx, int cy) {
    tft.fillTriangle(lx, cy - 54, lx - 14, cy - 24, lx + 14, cy - 24, C_XMAS_TREE);
    tft.drawTriangle(lx, cy - 54, lx - 14, cy - 24, lx + 14, cy - 24, C_DARK);
    tft.fillCircle(lx - 1, cy - 42, 1, C_XMAS_BULB_BLUE);
    tft.fillCircle(lx + 4, cy - 35, 1, C_XMAS_GOLD);
    tft.fillCircle(lx - 5, cy - 30, 1, TFT_RED);
    tft.fillCircle(lx + 6, cy - 28, 1, TFT_WHITE);
    drawTreeLensStar(lx, cy);
}

/**
 * Theme-week-exclusive glasses (COM-636): a little Christmas tree over each eye, joined by a
 * gold bridge, with gold temple arms. Same layering as drawCandyCornSunglasses(): drawn after
 * the eyes, the eye rect is first repainted with fur colour because the tree narrows to a point
 * where the round eye doesn't, and the cat skips blinking while any glasses are equipped.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawChristmasTreeGlasses(int cx, int cy) {
    tft.fillRect(cx - 28, cy - 50, 56, 26, catBodyColor());
    drawChristmasTreeLens(cx - 15, cy);
    drawChristmasTreeLens(cx + 15, cy);
    drawTreeGlassesArms(cx, cy, C_XMAS_GOLD);
}

/**
 * One candy-cane lens for drawCandyCaneGlasses(): a red rim around a white lens crossed by
 * diagonal red stripes. Each stripe is a run of 45° lines x + y = c (relative to the lens
 * center), which tile solidly for consecutive c, clipped to a chord of the lens circle.
 *
 * @param lx Lens center x (the eye's x).
 * @param ly Lens center y.
 */
static void drawCandyCaneLens(int lx, int ly) {
    static constexpr int RIM_R = 13, LENS_R = 10, STRIPE_R = 9;
    tft.fillCircle(lx, ly, RIM_R, C_SANTA_RED);
    tft.fillCircle(lx, ly, LENS_R, TFT_WHITE);
    for (int c = -12; c <= 12; c++) {
        if ((c + 12) % 8 >= 3) continue;  // 3 lines of red, then 5 of white
        float h2 = STRIPE_R * STRIPE_R - c * c / 2.0f;
        if (h2 <= 0) continue;
        float half = sqrtf(h2) / 1.41421356f;  // the chord's half-length, in x
        int xa = lroundf(c / 2.0f - half), xb = lroundf(c / 2.0f + half);
        tft.drawLine(lx + xa, ly + c - xa, lx + xb, ly + c - xb, C_SANTA_RED);
    }
}

/**
 * Candy Cane Glasses (December-only store item, COM-637): round red-rimmed lenses with candy-cane
 * stripes, a striped bridge and red temple arms with white bands. Same layering as
 * drawSunglassesPinkRim(): called after the eyes, the round rim covers the round eye entirely,
 * and the cat skips blinking while any glasses are equipped.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawCandyCaneGlasses(int cx, int cy) {
    drawCandyCaneLens(cx - 15, cy - 37);
    drawCandyCaneLens(cx + 15, cy - 37);
    tft.fillRect(cx - 4, cy - 40, 8, 4, TFT_WHITE);  // bridge
    tft.fillRect(cx - 1, cy - 40, 3, 4, C_SANTA_RED);
    for (int w = -1; w <= 1; w++) {
        tft.drawLine(cx - 27, cy - 37 + w, cx - 43, cy - 47 + w, C_SANTA_RED);
        tft.drawLine(cx + 27, cy - 37 + w, cx + 43, cy - 47 + w, C_SANTA_RED);
    }
    for (int side = -1; side <= 1; side += 2) {
        tft.fillRect(cx + side * 32 - 1, cy - 42, 3, 3, TFT_WHITE);  // white bands on each arm
        tft.fillRect(cx + side * 38 - 1, cy - 46, 3, 3, TFT_WHITE);
    }
}

/**
 * One frosted-tree lens for drawFrostedTreeSunglasses(): drawChristmasTreeLens()'s outline and star
 * around blue-green needles with a shaded right half, a thick border of snow and a few flecks. The
 * charcoal outline goes on last, so the snow still has an edge on a white cat.
 *
 * @param lx Lens center x (the eye's x).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawFrostedTreeLens(int lx, int cy) {
    static constexpr int H = 30, HALF_W = 14;
    int top = cy - 54, base = top + H;
    tft.fillTriangle(lx, top, lx - HALF_W, base, lx + HALF_W, base, C_XMAS_FROST);
    tft.fillTriangle(lx, top, lx, base, lx + HALF_W, base, C_XMAS_FROST_DARK);
    // Snow down both slopes, then a scalloped drift along the bottom.
    for (int dy = 5; dy < H; dy++) {
        int e = HALF_W * dy / H;  // the slope's distance from lx
        tft.drawFastHLine(lx - e, top + dy, 3, C_XMAS_SNOW);
        tft.drawFastHLine(lx + e - 2, top + dy, 3, C_XMAS_SNOW);
    }
    for (int dx = -10; dx <= 10; dx += 5) tft.fillCircle(lx + dx, base - 3, 2, C_XMAS_SNOW);
    tft.drawTriangle(lx, top, lx - HALF_W, base, lx + HALF_W, base, C_DARK);
    tft.drawPixel(lx, cy - 44, TFT_WHITE);  // flecks
    tft.drawPixel(lx - 2, cy - 38, TFT_WHITE);
    tft.drawPixel(lx + 3, cy - 34, TFT_WHITE);
    tft.drawPixel(lx - 4, cy - 31, TFT_WHITE);
    drawTreeLensStar(lx, cy);
}

/**
 * Frosted Tree Sunglasses (December-only store item, COM-946): a snowy blue-green tree over each
 * eye, matching the Frosted Christmas Tree backdrop, with a frosty bridge and temple arms. Same
 * geometry and layering as drawChristmasTreeGlasses(), including the fur-color erase of the eye rect.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawFrostedTreeSunglasses(int cx, int cy) {
    tft.fillRect(cx - 28, cy - 50, 56, 26, catBodyColor());
    drawFrostedTreeLens(cx - 15, cy);
    drawFrostedTreeLens(cx + 15, cy);
    drawTreeGlassesArms(cx, cy, C_XMAS_FROST);
}

// Top edge of the chest badge (COM-382), relative to the cat's center y. Shared by
// drawHogwartsCrest() and drawHungerLines(), which moves its rumble lines below the badge.
static constexpr int BADGE_TOP_DY = 6;
static constexpr int BADGE_BOTTOM_DY = BADGE_TOP_DY + 24;

/**
 * Hogwarts crest chest badge (legendary, COM-382): a 21×25 px shield with a C_DARK outline,
 * quartered red, green, blue and yellow around a gold plate with a dark "H". It sits on the upper
 * chest (cx-10..+10, cy+6..+30), clear of the paws, a held stuffy (from cx+29) and a held toy (from
 * cx+24). drawCat() draws it last, over the tabby/calico body pattern; drawSleepingCat() draws it
 * again on top of the blanket, so it reads as pinned there.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawHogwartsCrest(int cx, int cy) {
    int y = cy + BADGE_TOP_DY;
    // Shield outline: a square top and a pointed bottom.
    tft.fillRect(cx - 10, y, 21, 15, C_DARK);
    tft.fillTriangle(cx - 10, y + 14, cx + 10, y + 14, cx, y + 24, C_DARK);
    // House quarters, leaving a 1px dark cross between them.
    tft.fillRect(cx - 9, y + 1, 9, 7, C_CREST_RED);
    tft.fillRect(cx + 1, y + 1, 9, 7, C_CREST_GREEN);
    tft.fillRect(cx - 9, y + 9, 9, 5, C_CREST_BLUE);
    tft.fillTriangle(cx - 9, y + 14, cx - 1, y + 14, cx - 1, y + 22, C_CREST_BLUE);
    tft.fillRect(cx + 1, y + 9, 9, 5, C_CREST_YELLOW);
    tft.fillTriangle(cx + 1, y + 14, cx + 9, y + 14, cx + 1, y + 22, C_CREST_YELLOW);
    // Outlined gold plate with an "H".
    tft.fillRect(cx - 5, y + 4, 11, 10, C_DARK);
    tft.fillRect(cx - 4, y + 5, 9, 8, C_CREST_GOLD);
    tft.drawFastVLine(cx - 2, y + 6, 6, C_DARK);
    tft.drawFastVLine(cx + 2, y + 6, 6, C_DARK);
    tft.drawFastHLine(cx - 2, y + 8, 5, C_DARK);
}

// Gryffindor badge shield (COM-448): how far each of its 25 rows is inset from the 21px-wide box
// on each side. Square for the top 15 rows, then a rounded point. Each step is at most 1px, so the
// C_DARK outline stays unbroken and the gold rim never touches the fur.
static constexpr uint8_t GRYFFINDOR_SHIELD_INSET[] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 3, 4, 5, 6, 7, 8,
};
static_assert(sizeof(GRYFFINDOR_SHIELD_INSET) / sizeof(GRYFFINDOR_SHIELD_INSET[0]) == BADGE_BOTTOM_DY - BADGE_TOP_DY + 1,
              "GRYFFINDOR_SHIELD_INSET needs exactly one inset per badge row");

// Gold lion rampant, 13px wide, facing left: one row bitmask per row, bit 12 = leftmost pixel.
// Drawn as horizontal runs; the eye is punched out afterwards in C_DARK.
static constexpr uint16_t GRYFFINDOR_LION[] = {
    0b0000110000000,
    0b0001111000000,
    0b0011111100001,
    0b0111111100010,
    0b0000111110010,
    0b0010111111010,
    0b0110111111100,
    0b0011111111100,
    0b0000111111100,
    0b0000011111100,
    0b0000111011100,
    0b0001100001100,
    0b0011100011100,
};
static constexpr int GRYFFINDOR_LION_W = 13;

/**
 * Gryffindor chest badge (legendary, COM-448): a 21×25 px shield with a C_DARK outline, a gold
 * rim and a scarlet field, with a gold lion rampant. It sits in the same chest box as
 * drawHogwartsCrest() (cx-10..+10, cy+6..+30). The rounded point, single field and big lion
 * keep it distinct from the crest's quartered, pointed shield at 1×.
 *
 * @param cx Cat center x (CAT_CX).
 * @param cy Cat center y, including any bounce offset.
 */
static void drawGryffindorBadge(int cx, int cy) {
    int x0 = cx - 10, y = cy + BADGE_TOP_DY;
    const int rows = sizeof(GRYFFINDOR_SHIELD_INSET) / sizeof(GRYFFINDOR_SHIELD_INSET[0]);
    for (int r = 0; r < rows; r++) {
        int in = GRYFFINDOR_SHIELD_INSET[r], w = 21 - 2 * in;
        tft.drawFastHLine(x0 + in, y + r, w, C_DARK);
        if (r == 0 || r == rows - 1) continue;  // solid outline at the top edge and the tip
        tft.drawFastHLine(x0 + in + 1, y + r, w - 2, C_CREST_GOLD);
        int rim = r >= 18 ? 2 : 1;  // the rim thickens around the point
        if (r >= 2 && w - 2 - 2 * rim > 0)
            tft.drawFastHLine(x0 + in + 1 + rim, y + r, w - 2 - 2 * rim, C_CREST_RED);
    }
    int lx = x0 + 4, ly = y + 3;
    for (int r = 0; r < (int)(sizeof(GRYFFINDOR_LION) / sizeof(GRYFFINDOR_LION[0])); r++) {
        for (int c = 0; c < GRYFFINDOR_LION_W;) {
            if (!(GRYFFINDOR_LION[r] & (1u << (GRYFFINDOR_LION_W - 1 - c)))) { c++; continue; }
            int start = c;
            while (c < GRYFFINDOR_LION_W && (GRYFFINDOR_LION[r] & (1u << (GRYFFINDOR_LION_W - 1 - c)))) c++;
            tft.drawFastHLine(lx + start, ly + r, c - start, C_CREST_GOLD);
        }
    }
    tft.drawPixel(lx + 4, ly + 2, C_DARK);  // eye
}

// Draws just the eye shapes (sclera/pupil/glint, or a closed dash) into an already
// head-colored rect. Shared by drawEyes() (blink-only partial redraw) and drawCat()
// (full redraw) so the two can never drift out of sync. `cute` selects the grey cat's
// smaller eyes with a higher pupil-to-sclera ratio; the default/black look is unchanged.
static void drawEyeShapes(int cx, int cy, bool eyeOpen, bool cute) {
    if (!cute) {
        if (eyeOpen) {
            tft.fillCircle(cx - 15, cy - 37, 11, TFT_WHITE);
            tft.fillCircle(cx + 15, cy - 37, 11, TFT_WHITE);
            tft.fillCircle(cx - 14, cy - 37,  5, TFT_BLACK);
            tft.fillCircle(cx + 16, cy - 37,  5, TFT_BLACK);
            tft.fillRect(cx - 19, cy - 43, 4, 4, TFT_WHITE);
            tft.fillRect(cx + 12, cy - 43, 4, 4, TFT_WHITE);
        } else {
            tft.fillRoundRect(cx - 24, cy - 41, 20, 7, 3, C_DARK);
            tft.fillRoundRect(cx +  4, cy - 41, 20, 7, 3, C_DARK);
        }
        return;
    }
    if (eyeOpen) {
        tft.fillCircle(cx - 13, cy - 36, 7, TFT_WHITE);
        tft.fillCircle(cx + 13, cy - 36, 7, TFT_WHITE);
        tft.fillCircle(cx - 12, cy - 36, 4, TFT_BLACK);
        tft.fillCircle(cx + 14, cy - 36, 4, TFT_BLACK);
        tft.fillRect(cx - 15, cy - 40, 3, 3, TFT_WHITE);
        tft.fillRect(cx + 11, cy - 40, 3, 3, TFT_WHITE);
    } else {
        tft.fillRoundRect(cx - 21, cy - 39, 16, 6, 3, C_DARK);
        tft.fillRoundRect(cx +  5, cy - 39, 16, 6, 3, C_DARK);
    }
}

// ── Cat drawing ───────────────────────────────────────────────────────────────
static void drawEyes(int cx, int cy, bool eyeOpen) {
    tft.fillRect(cx - 28, cy - 50, 56, 26, catBodyColor());  // restore head colour before drawing eyes
    drawEyeShapes(cx, cy, eyeOpen, catHasCuteEyes());
}

// Forward declaration: paints exactly the given rect of the animal zone using whichever room
// theme is equipped (or plain black if none), defined below alongside
// equippedRoomThemeIndex(). Declared here so drawCat() can call it directly, since drawCat()
// itself is defined before the resolver it depends on.
static void zoneFillRect(int x, int y, int w, int h);

static void drawCat(int cx, int cy, CatStatus status, CatBoredom boredom, CatHealth health, CatThirst thirst, bool eyeOpen) {
    bool queasy  = (health == CatHealth::Sick);
    bool thirsty = (thirst == CatThirst::Thirsty);
    bool needy   = (status == CatStatus::Hungry || thirsty) && !queasy;
    bool happy   = !queasy && !needy && status == CatStatus::Content && thirst == CatThirst::Hydrated &&
                   boredom == CatBoredom::Entertained;
    bool sad     = needy;
    uint16_t col = catBodyColor();
    int colorIdx = equippedCatColorIndex();

    zoneFillRect(cx - 50, cy - 88, 100, 146);

    // Ears
    tft.fillTriangle(cx - 16, cy - 86, cx - 32, cy - 62, cx -  2, cy - 62, col);
    tft.fillTriangle(cx + 16, cy - 86, cx + 32, cy - 62, cx +  2, cy - 62, col);
    tft.fillTriangle(cx - 16, cy - 80, cx - 28, cy - 64, cx -  5, cy - 64, C_PINK);
    tft.fillTriangle(cx + 16, cy - 80, cx + 28, cy - 64, cx +  5, cy - 64, C_PINK);

    // Head (always the equipped cat color — hunger only affects body)
    tft.fillRoundRect(cx - 44, cy - 64, 88, 66, 20, col);
    if (colorIdx >= 0 && CAT_COLORS[colorIdx].drawHeadPattern) {
        CAT_COLORS[colorIdx].drawHeadPattern(cx, cy);
    }

    // Accessories (independent of cat color — a bow works with any fur)
    int accessoryIdx = equippedAccessoryIndex();
    if (accessoryIdx >= 0 && ACCESSORIES[accessoryIdx].draw) {
        ACCESSORIES[accessoryIdx].draw(cx, cy);
    }

    // Eyes
    drawEyeShapes(cx, cy, eyeOpen, catHasCuteEyes());

    // Glasses (drawn after the eyes, unlike the head accessories above, since they sit on
    // the face over the eyes rather than on the head)
    int glassesIdx = equippedGlassesIndex();
    if (glassesIdx >= 0 && GLASSES[glassesIdx].draw) {
        GLASSES[glassesIdx].draw(cx, cy);
    }

    // Nose
    tft.fillTriangle(cx, cy - 22, cx - 4, cy - 15, cx + 4, cy - 15, C_PINK);

    // Whiskers
    tft.drawLine(cx - 12, cy - 19, cx - 46, cy - 22, C_DARK);
    tft.drawLine(cx - 12, cy - 14, cx - 46, cy - 11, C_DARK);
    tft.drawLine(cx + 12, cy - 19, cx + 46, cy - 22, C_DARK);
    tft.drawLine(cx + 12, cy - 14, cx + 46, cy - 11, C_DARK);

    // Mouth
    if (happy) {
        tft.drawLine(cx - 10, cy - 8,  cx - 3, cy - 3, C_DARK);
        tft.drawLine(cx -  3, cy - 3,  cx,     cy - 5, C_DARK);
        tft.drawLine(cx,      cy - 5,  cx + 3, cy - 3, C_DARK);
        tft.drawLine(cx +  3, cy - 3,  cx + 10,cy - 8, C_DARK);
    } else if (queasy) {
        // Wavy zigzag — distinct from the frown, reads as "off"
        tft.drawLine(cx - 10, cy - 6,  cx - 5, cy - 3, C_DARK);
        tft.drawLine(cx -  5, cy - 3,  cx,     cy - 7, C_DARK);
        tft.drawLine(cx,      cy - 7,  cx + 5, cy - 3, C_DARK);
        tft.drawLine(cx +  5, cy - 3,  cx + 10,cy - 6, C_DARK);
    } else if (sad) {
        // Frown
        tft.drawLine(cx - 10, cy - 4,  cx - 3, cy - 9, C_DARK);
        tft.drawLine(cx -  3, cy - 9,  cx,     cy - 7, C_DARK);
        tft.drawLine(cx,      cy - 7,  cx + 3, cy - 9, C_DARK);
        tft.drawLine(cx +  3, cy - 9,  cx + 10,cy - 4, C_DARK);
    } else {
        tft.drawLine(cx - 6, cy - 9, cx,     cy - 6, C_DARK);
        tft.drawLine(cx,     cy - 6, cx + 6, cy - 9, C_DARK);
    }

    // Queasy cheek blush
    if (queasy) {
        tft.fillCircle(cx - 22, cy - 24, 5, C_SICK);
        tft.fillCircle(cx + 22, cy - 24, 5, C_SICK);
    }

    // Body
    tft.fillRoundRect(cx - 30, cy + 2, 60, 54, 15, col);

    // Paws
    tft.fillRoundRect(cx - 32, cy + 42, 24, 14, 7, col);
    tft.fillRoundRect(cx +  8, cy + 42, 24, 14, 7, col);
    for (int d = -4; d <= 4; d += 4) {
        tft.drawLine(cx - 20 + d, cy + 52, cx - 20 + d, cy + 56, C_DARK);
        tft.drawLine(cx + 20 + d, cy + 52, cx + 20 + d, cy + 56, C_DARK);
    }

    // Tail (right side)
    tft.fillRoundRect(cx + 26, cy + 18, 12, 36, 6, col);
    tft.fillRoundRect(cx + 14, cy + 50, 28, 10, 5, col);

    // Right-arm stuffy slot (DIY-64) is drawn by drawRightArmStuffy(), called separately by
    // each scene (drawAnimal() for day, drawSleepingCat() for night) rather than from here —
    // now that its pose is a full-size mirror of the left slot's drawFull()/drawPeeking(), it
    // needs to know whether a blanket is covering the body to pick the right one, which
    // drawCat() itself has no reason to know about.
    if (colorIdx >= 0 && CAT_COLORS[colorIdx].drawBodyPattern) {
        CAT_COLORS[colorIdx].drawBodyPattern(cx, cy);
    }

    // Chest badge (COM-382) — last, so it sits on top of the body pattern
    int badgeIdx = equippedBadgeIndex();
    if (badgeIdx >= 0) BADGES[badgeIdx].draw(cx, cy);
}

// Calm, static "asleep" scene for the sleep-window peek: reuses drawCat() with a
// content/closed-eyed state (no status decorations), then layers on owned store
// items — a blanket over the body/paws/tail up to the neck, and/or a teddy bear.
// Stays within drawAnimal()'s CAT_CX±50 clear-rect bounds.

// Resolves which blanket color to display: the equipped color if it's actually owned,
// otherwise the lowest-index owned color (covers stale/out-of-range equipped state), or
// -1 if no blanket color is owned at all.
static int equippedBlanketIndex() {
    uint16_t owned = configMgr.config().ownedBlanketColors;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedBlanketColor;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < BLANKET_COLOR_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < BLANKET_COLOR_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Same resolution logic as equippedBlanketIndex(), for the stuffy catalog.
static int equippedStuffyIndex() {
    uint16_t owned = configMgr.config().ownedStuffies;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedStuffy;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < STUFFY_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < STUFFY_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Resolver for the right-arm slot's stuffy sub-category (DIY-64) — deliberately does NOT
// fall back to the lowest-owned stuffy like equippedStuffyIndex() and every other
// equipped*Index() above. Unlocking the slot is a separate purchase from owning any given
// stuffy, so there's no "first purchase" moment to auto-equip from; the user always picks
// explicitly in the dressing room, and an unlocked-but-never-equipped slot just stays empty.
// Also requires equippedRightArmKind == RIGHT_ARM_KIND_STUFFY (DIY-110) — the slot holds
// exactly one of a stuffy or a toy, so a stale equippedStuffyRight index left over from
// before the user switched the slot to a toy must never render.
static int equippedStuffyRightIndex() {
    if (!configMgr.config().rightArmSlotUnlocked) return -1;
    if (configMgr.config().equippedRightArmKind != RIGHT_ARM_KIND_STUFFY) return -1;
    uint8_t eq = configMgr.config().equippedStuffyRight;
    if (eq == EQUIP_NONE) return -1;
    if (eq < STUFFY_COUNT && (configMgr.config().ownedStuffies & (1 << eq))) return eq;
    return -1;  // previously-equipped stuffy no longer owned somehow — just show nothing
}

// Same resolution logic as equippedBlanketIndex(), for the room theme catalog.
static int equippedRoomThemeIndex() {
    uint32_t owned = configMgr.config().ownedRoomThemes;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedRoomTheme;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < ROOM_THEME_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < ROOM_THEME_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Same resolution logic as equippedBlanketIndex(), for the cat color catalog.
static int equippedCatColorIndex() {
    uint8_t owned = configMgr.config().ownedCatColors;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedCatColor;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < CAT_COLOR_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < CAT_COLOR_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Same resolution logic as equippedBlanketIndex(), for the accessory catalog.
static int equippedAccessoryIndex() {
    uint16_t owned = configMgr.config().ownedAccessories;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedAccessory;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < ACCESSORY_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < ACCESSORY_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Same resolution logic as equippedBlanketIndex(), for the glasses catalog.
static int equippedGlassesIndex() {
    uint8_t owned = configMgr.config().ownedGlasses;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedGlasses;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < GLASSES_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < GLASSES_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// Same resolution logic as equippedBlanketIndex(), for the chest badge catalog (COM-382).
static int equippedBadgeIndex() {
    uint8_t owned = configMgr.config().ownedBadges;
    if (owned == 0) return -1;
    uint8_t eq = configMgr.config().equippedBadge;
    if (eq == EQUIP_NONE) return -1;  // user explicitly unequipped
    if (eq < BADGE_COUNT && (owned & (1 << eq))) return eq;
    for (int i = 0; i < BADGE_COUNT; i++) {
        if (owned & (1 << i)) return i;
    }
    return -1;
}

// The equipped button-strip color (COM-888), or -1 for the free default. Unlike the resolvers
// above it never falls back to another owned color, so one won from the Advent calendar doesn't
// put itself on.
static int equippedStripColorIndex() {
    return resolveStripColor(configMgr.config().ownedStripColors, configMgr.config().equippedStripColor);
}

// Resolver for the right-arm slot's toy sub-category (DIY-110) — mirrors
// equippedStuffyRightIndex() exactly (same rightArmSlotUnlocked gate, same "no fallback,
// user picks explicitly" behavior, same kind check so a stale index from before switching
// the slot to a stuffy never renders), since a toy occupies the very same physical slot.
static int equippedToyIndex() {
    if (!configMgr.config().rightArmSlotUnlocked) return -1;
    if (configMgr.config().equippedRightArmKind != RIGHT_ARM_KIND_TOY) return -1;
    uint8_t eq = configMgr.config().equippedToy;
    if (eq == EQUIP_NONE) return -1;
    if (eq < TOY_COUNT && (configMgr.config().ownedToys & (1 << eq))) return eq;
    return -1;  // previously-equipped toy no longer owned somehow — just show nothing
}

// Per-cat-color name lookup/assignment, keyed the same way as equippedCatColorIndex()
// (idx == -1 means the white default cat). Falls back to catNameDefault for any color
// that hasn't been individually named yet — covers both a freshly-bought color and a
// pre-migration device where only the single legacy name existed.
static String getCatName(int idx) {
    const String& n = (idx < 0) ? configMgr.config().catNameWhite : configMgr.config().catNames[idx];
    return n.length() ? n : configMgr.config().catNameDefault;
}
static void setCatName(int idx, const String& name) {
    if (idx < 0) configMgr.config().catNameWhite = name;
    else configMgr.config().catNames[idx] = name;
}

// Trims and rejects names over 16 characters or containing control characters. Leaves an
// empty name as empty rather than defaulting it — an empty per-color name is meaningful to
// setCatName()/getCatName() as "clear to fallback", so only the setup wizard (which has no
// fallback yet to clear to) should turn an empty submission into "Biscuit". Shared by the
// setup wizard and the dressing room so every per-cat-color name gets the same validation.
static bool sanitizeCatName(String& name) {
    name.trim();
    if (name.length() > 16) return false;
    for (size_t i = 0; i < name.length(); ++i) {
        if ((unsigned char)name[i] < 0x20 || (unsigned char)name[i] == 0x7F) return false;
    }
    return true;
}

// Resolves the cat's current body/fill color — the equipped catalog color if owned, else
// C_CAT (white), the always-available default. Read wherever the cat sprite is drawn or
// erased, so purchasing/equipping a new color repaints correctly everywhere at once.
static uint16_t catBodyColor() {
    int idx = equippedCatColorIndex();
    return idx >= 0 ? CAT_COLORS[idx].fill : C_CAT;
}

// Whether the equipped cat color uses the smaller "cute" eye style — false (the
// default/big-eyed look) for white and any color that doesn't opt in.
static bool catHasCuteEyes() {
    int idx = equippedCatColorIndex();
    return idx >= 0 && CAT_COLORS[idx].cuteEyes;
}

// Returns the equipped room theme's representative solid color, or TFT_BLACK if none
// equipped — used for cheap operations like text glyph background erasure, where invoking
// a full themed repaint isn't practical (TFT_eSPI's font renderer only accepts a solid
// color, not a callback).
static uint16_t zoneBgColor() {
    int idx = equippedRoomThemeIndex();
    return (idx >= 0) ? ROOM_THEMES[idx].bgColor : TFT_BLACK;
}

// Repaints exactly the given rect of the animal zone using the equipped room theme's
// backdrop, or plain black if none equipped — the shared "erase to whatever's behind this"
// primitive used everywhere in drawAnimal() and its helpers instead of a hardcoded black
// fill. Keeping these erases narrow and per-element, rather than repainting the full
// 240×225 zone on every redraw, is deliberate — DIY-8 found a full-zone fill caused visible
// flicker during the ~4Hz celebration animation. dirty.animalBg (see drawAnimal()) is the
// one exception, repainting the full zone exactly once whenever the backdrop itself changes.
//
// Clips to the zone's vertical bounds first — some callers' rects (e.g. the cat's own
// clear-rect, sized with headroom for its ear tips and the celebration bounce) extend a few
// pixels above ANIMAL_Y, which is harmless against a black background but would otherwise
// paint the theme color over the header separator line.
static void zoneFillRect(int x, int y, int w, int h) {
    int y2 = y + h;
    if (y < ANIMAL_Y) y = ANIMAL_Y;
    if (y2 > ANIMAL_Y + ANIMAL_H) y2 = ANIMAL_Y + ANIMAL_H;
    h = y2 - y;
    if (h <= 0) return;

    int idx = equippedRoomThemeIndex();
    if (idx >= 0) ROOM_THEMES[idx].drawBackground(x, y, w, h);
    else tft.fillRect(x, y, w, h, TFT_BLACK);
}

// True while any store section has an item the user hasn't seen yet; drives the points flash.
// Defined next to STORE_SECTIONS[], since it's just storeSectionHasNew() over every section.
static bool hasNewStoreItems();

// Shared ear/head/snout/eyes/nose art reused by both teddy variants below.
static void drawTeddyHead(int bx, int by, uint16_t snoutColor) {
    tft.fillCircle(bx - 6, by - 9, 4, C_BEAR);   // left ear
    tft.fillCircle(bx + 5, by - 9, 4, C_BEAR);   // right ear
    tft.fillCircle(bx,     by,     8, C_BEAR);   // head
    tft.fillCircle(bx,     by + 3, 3, snoutColor);  // snout
    tft.fillCircle(bx - 3, by - 2, 1, C_DARK);   // left eye
    tft.fillCircle(bx + 3, by - 2, 1, C_DARK);   // right eye
    tft.fillCircle(bx,     by + 1, 1, C_DARK);   // nose
}

// Teddy bear peeking out beside the head, tucked into the blanket's top edge —
// only reads correctly when the blanket is also owned to tuck behind.
static void drawTeddyPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    drawTeddyHead(bx, by, accentColor);
}

// Full-body teddy bear sitting beside the cat — used when the teddy is owned without
// the blanket, since there's no blanket edge to tuck a lone head behind.
static void drawTeddyFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawTeddyHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 9, by + 7, 18, 26, 8, C_BEAR);  // body
    tft.fillCircle(bx, by + 18, 5, accentColor);           // belly patch
    tft.fillCircle(bx - 6, by + 33, 4, C_BEAR);            // left foot
    tft.fillCircle(bx + 6, by + 33, 4, C_BEAR);            // right foot
}

// Right-arm slot pose (DIY-64) — an exact mirror of drawTeddyFull() (same size/shape, same
// bx-relative offsets — teddy's body/feet are already left-right symmetric around bx, so no
// offset needs sign-flipping), just anchored on the right (cx+38 vs. the left's cx-38).
static void drawTeddyHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawTeddyHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 9, by + 7, 18, 26, 8, C_BEAR);  // body
    tft.fillCircle(bx, by + 18, 5, accentColor);           // belly patch
    tft.fillCircle(bx - 6, by + 33, 4, C_BEAR);            // left foot
    tft.fillCircle(bx + 6, by + 33, 4, C_BEAR);            // right foot
}

// Night-only right-arm variant (DIY-64) — the blanket in drawSleepingCat() would otherwise
// cover drawTeddyHeld()'s body, so this mirrors drawTeddyPeeking() instead (head only, same
// cx+40/cy-6 vs. the left's cx-40/cy-6), drawn on top of the blanket.
static void drawTeddyHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    drawTeddyHead(bx, by, accentColor);
}

// Shared ear/head/snout/eyes/nose art reused by both bunny variants below — same layout as
// drawTeddyHead() but with tall narrow ears instead of round ones.
static void drawBunnyHead(int bx, int by, uint16_t snoutColor) {
    tft.fillEllipse(bx - 5, by - 14, 3, 8, C_BUNNY);  // left ear
    tft.fillEllipse(bx + 5, by - 14, 3, 8, C_BUNNY);  // right ear
    tft.fillCircle(bx,     by,     8, C_BUNNY);   // head
    tft.fillCircle(bx,     by + 3, 3, snoutColor);  // snout
    tft.fillCircle(bx - 3, by - 2, 1, C_DARK);   // left eye
    tft.fillCircle(bx + 3, by - 2, 1, C_DARK);   // right eye
    tft.fillCircle(bx,     by + 1, 1, C_DARK);   // nose
}

// Grey bunny peeking out beside the head, tucked into the blanket's top edge —
// only reads correctly when the blanket is also owned to tuck behind.
static void drawBunnyPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    drawBunnyHead(bx, by, accentColor);
}

// Full-body grey bunny sitting beside the cat — used when the bunny is owned without
// the blanket, since there's no blanket edge to tuck a lone head behind.
static void drawBunnyFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawBunnyHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_BUNNY);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);            // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_BUNNY);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_BUNNY);            // right foot
    tft.fillCircle(bx, by + 33, 3, TFT_WHITE);              // fluffy tail
}

// Right-arm slot pose (DIY-64) — see drawTeddyHeld() for placement rationale.
static void drawBunnyHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawBunnyHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_BUNNY);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);            // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_BUNNY);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_BUNNY);            // right foot
    tft.fillCircle(bx, by + 33, 3, TFT_WHITE);              // fluffy tail
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale.
static void drawBunnyHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    drawBunnyHead(bx, by, accentColor);
}

// Shared ear/head/snout/eyes/nose art reused by both squirrel variants below — same layout
// as drawTeddyHead() but with smaller rounded ears, sized to leave room for the bushy tail
// arcing up behind.
static void drawSquirrelHead(int bx, int by, uint16_t snoutColor) {
    tft.fillCircle(bx - 5, by - 8, 3, C_SQUIRREL);  // left ear
    tft.fillCircle(bx + 5, by - 8, 3, C_SQUIRREL);  // right ear
    tft.fillCircle(bx,     by,     8, C_SQUIRREL);  // head
    tft.fillCircle(bx,     by + 3, 3, snoutColor);  // snout
    tft.fillCircle(bx - 3, by - 2, 1, C_DARK);   // left eye
    tft.fillCircle(bx + 3, by - 2, 1, C_DARK);   // right eye
    tft.fillCircle(bx,     by + 1, 1, C_DARK);   // nose
}

// Red squirrel peeking out beside the head, tucked into the blanket's top edge — only the
// tip and a sliver of orange show above the blanket's edge, the rest of the tail tucked
// behind it, matching the full-body pose's shoulder-poke silhouette.
static void drawSquirrelPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    tft.fillCircle(bx + 12, by + 2, 5, C_SQUIRREL);   // bit of orange poking over the shoulder
    tft.fillCircle(bx + 13, by - 4, 4, accentColor);  // white tip
    drawSquirrelHead(bx, by, accentColor);
}

// Full-body red squirrel sitting beside the cat — used when the squirrel is owned without
// the blanket, since there's no blanket edge to tuck a lone head behind. The bushy tail
// stays tucked mostly behind the body, with just its tip and a bit of orange curling up
// over the shoulder — the premium stuffy's distinguishing silhouette.
static void drawSquirrelFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    tft.fillCircle(bx + 10, by + 12, 6, C_SQUIRREL);   // tail base, tucked behind the body
    tft.fillCircle(bx + 13, by + 4,  5, C_SQUIRREL);   // a bit of orange curling up
    tft.fillCircle(bx + 14, by - 2,  4, accentColor);  // white tip poking over the shoulder
    drawSquirrelHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_SQUIRREL);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);               // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_SQUIRREL);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_SQUIRREL);            // right foot
}

// Right-arm slot pose (DIY-64) — an exact mirror of drawSquirrelFull(). Unlike teddy/bunny,
// the tail-tip poke is a one-sided feature (not a symmetric pair), so its x offsets are
// sign-flipped (bx+10 → bx-10 etc.) to poke toward the body on this side too, rather than
// literally translating drawSquirrelFull()'s art and having the tail poke away from the cat.
static void drawSquirrelHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    tft.fillCircle(bx - 10, by + 12, 6, C_SQUIRREL);   // tail base, tucked behind the body
    tft.fillCircle(bx - 13, by + 4,  5, C_SQUIRREL);   // a bit of orange curling up
    tft.fillCircle(bx - 14, by - 2,  4, accentColor);  // white tip poking over the shoulder
    drawSquirrelHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_SQUIRREL);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);               // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_SQUIRREL);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_SQUIRREL);            // right foot
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale. Tail bump
// mirrored to poke toward the body (leftward) rather than drawSquirrelPeeking()'s rightward
// poke, keeping the same "over the near shoulder" silhouette on this side.
static void drawSquirrelHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    tft.fillCircle(bx - 12, by + 2, 5, C_SQUIRREL);   // bit of orange poking over the shoulder
    tft.fillCircle(bx - 13, by - 4, 4, accentColor);  // white tip
    drawSquirrelHead(bx, by, accentColor);
}

// Shared head art reused by both penguin variants below — unlike the other stuffies'
// snout-and-fur-color heads, the penguin's face patch is always the blanket accent color
// (its distinguishing white-face silhouette) while eyes sit on top as white-with-pupil
// dots, since a plain dark dot wouldn't show against the penguin's black head.
static void drawPenguinHead(int bx, int by, uint16_t faceColor) {
    tft.fillCircle(bx,     by,     10, C_PENGUIN);      // head
    tft.fillCircle(bx,     by + 4, 5,  faceColor);      // white face patch
    tft.fillCircle(bx - 4, by - 2, 2,  TFT_WHITE);      // left eye white
    tft.fillCircle(bx + 4, by - 2, 2,  TFT_WHITE);      // right eye white
    tft.fillCircle(bx - 4, by - 2, 1,  C_DARK);         // left pupil
    tft.fillCircle(bx + 4, by - 2, 1,  C_DARK);         // right pupil
    tft.fillTriangle(bx - 3, by + 3, bx + 3, by + 3, bx, by + 8, C_PENGUIN_BEAK);  // beak
}

// Penguin peeking out beside the head, tucked into the blanket's top edge —
// only reads correctly when the blanket is also owned to tuck behind.
static void drawPenguinPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    drawPenguinHead(bx, by, accentColor);
}

// Full-body penguin sitting beside the cat — used when the penguin is owned without the
// blanket, since there's no blanket edge to tuck a lone head behind. Flippers and
// orange feet stay fixed to C_PENGUIN/C_PENGUIN_BEAK rather than the accent color, so the
// premium stuffy's silhouette reads the same regardless of which blanket is equipped.
static void drawPenguinFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawPenguinHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 9, by + 7, 18, 26, 9, C_PENGUIN);      // body
    tft.fillRoundRect(bx - 5, by + 10, 10, 20, 5, accentColor);   // white belly patch
    tft.fillTriangle(bx - 9, by + 15, bx - 11, by + 23, bx - 6, by + 24, C_PENGUIN);  // left flipper
    tft.fillTriangle(bx + 9, by + 15, bx + 11, by + 23, bx + 6, by + 24, C_PENGUIN);  // right flipper
    tft.fillTriangle(bx - 6, by + 33, bx - 9, by + 37, bx - 2, by + 37, C_PENGUIN_BEAK);  // left foot
    tft.fillTriangle(bx + 6, by + 33, bx + 9, by + 37, bx + 2, by + 37, C_PENGUIN_BEAK);  // right foot
}

// Right-arm slot pose (DIY-64) — see drawTeddyHeld() for placement rationale. Flippers/feet
// dropped to keep the pose compact; head + body silhouette is enough to read as a penguin.
static void drawPenguinHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawPenguinHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 9, by + 7, 18, 26, 9, C_PENGUIN);      // body
    tft.fillRoundRect(bx - 5, by + 10, 10, 20, 5, accentColor);   // white belly patch
    tft.fillTriangle(bx - 9, by + 15, bx - 11, by + 23, bx - 6, by + 24, C_PENGUIN);  // left flipper
    tft.fillTriangle(bx + 9, by + 15, bx + 11, by + 23, bx + 6, by + 24, C_PENGUIN);  // right flipper
    tft.fillTriangle(bx - 6, by + 33, bx - 9, by + 37, bx - 2, by + 37, C_PENGUIN_BEAK);  // left foot
    tft.fillTriangle(bx + 6, by + 33, bx + 9, by + 37, bx + 2, by + 37, C_PENGUIN_BEAK);  // right foot
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale.
static void drawPenguinHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    drawPenguinHead(bx, by, accentColor);
}

// Shared ear/horn/head/snout/eyes/nose art reused by both unicorn variants below — same
// layout as drawTeddyHead() but with a pink horn between the ears, the unicorn's
// distinguishing feature. Horn is centered in x so it never overlaps the ears on either
// side, so draw order relative to them doesn't matter.
static void drawUnicornHead(int bx, int by, uint16_t snoutColor) {
    tft.fillCircle(bx - 6, by - 9, 4, C_UNICORN);   // left ear
    tft.fillCircle(bx + 6, by - 9, 4, C_UNICORN);   // right ear
    tft.fillCircle(bx,     by,     8, C_UNICORN);   // head
    tft.fillTriangle(bx - 2, by - 6, bx + 2, by - 6, bx, by - 18, C_UNICORN_HORN);  // horn
    tft.fillCircle(bx,     by + 3, 3, snoutColor);  // snout
    tft.fillCircle(bx - 3, by - 2, 1, C_DARK);   // left eye
    tft.fillCircle(bx + 3, by - 2, 1, C_DARK);   // right eye
    tft.fillCircle(bx,     by + 1, 1, C_DARK);   // nose
}

// White unicorn peeking out beside the head, tucked into the blanket's top edge —
// only reads correctly when the blanket is also owned to tuck behind.
static void drawUnicornPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    drawUnicornHead(bx, by, accentColor);
}

// Full-body white unicorn sitting beside the cat — used when the unicorn is owned without
// the blanket, since there's no blanket edge to tuck a lone head behind. Tail matches the
// horn's pink rather than the white body, so the silhouette still reads as distinct from
// the plain white body/belly patch.
static void drawUnicornFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawUnicornHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_UNICORN);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);              // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_UNICORN);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_UNICORN);            // right foot
    tft.fillCircle(bx, by + 33, 3, C_UNICORN_HORN);           // pink tail
}

// Right-arm slot pose (DIY-64) — see drawTeddyHeld() for placement rationale.
static void drawUnicornHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawUnicornHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_UNICORN);  // body
    tft.fillCircle(bx, by + 17, 4, accentColor);              // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_UNICORN);            // left foot
    tft.fillCircle(bx + 5, by + 31, 4, C_UNICORN);            // right foot
    tft.fillCircle(bx, by + 33, 3, C_UNICORN_HORN);           // pink tail
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale.
static void drawUnicornHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    drawUnicornHead(bx, by, accentColor);
}

// Shared hat/head/face art reused by both snowman variants below (DIY-89). Body stays a
// fixed C_SNOWMAN (snow-blue) regardless of blanket, same as C_UNICORN/C_PENGUIN — the
// scarf is the one detail that takes the accent color, so the snowman doesn't visually
// vanish into a matching white/pale blanket the way an all-fixed-white silhouette would.
static void drawSnowmanHead(int bx, int by, uint16_t scarfColor) {
    tft.fillRect(bx - 8, by - 13, 16, 5, C_SNOWMAN_COAL);        // hat brim — bottom edge overlaps into the head circle below so there's no gap between hat and head
    tft.fillRect(bx - 5, by - 21, 10, 8, C_SNOWMAN_COAL);        // hat body
    tft.fillCircle(bx, by, 9, C_SNOWMAN);                        // head — painted after the hat, so it cleanly covers the brim's center while leaving the brim's edges visible as a rim
    tft.fillRect(bx - 9, by + 6, 18, 4, scarfColor);              // scarf
    tft.fillCircle(bx - 3, by - 2, 1, C_SNOWMAN_COAL);            // left eye
    tft.fillCircle(bx + 3, by - 2, 1, C_SNOWMAN_COAL);            // right eye
    tft.fillTriangle(bx, by + 1, bx, by + 3, bx + 5, by + 2, C_SNOWMAN_CARROT);  // carrot nose
    tft.fillCircle(bx - 3, by + 3, 1, C_SNOWMAN_COAL);            // left mouth coal
    tft.fillCircle(bx,     by + 4, 1, C_SNOWMAN_COAL);            // center mouth coal
    tft.fillCircle(bx + 3, by + 3, 1, C_SNOWMAN_COAL);            // right mouth coal
}

// Snowman peeking out beside the head, tucked into the blanket's top edge —
// only reads correctly when the blanket is also owned to tuck behind.
static void drawSnowmanPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    drawSnowmanHead(bx, by, accentColor);
}

// Body + buttons shared by drawSnowmanFull()/drawSnowmanHeld() below — unlike teddy (whose
// feet differ by side), the snowman's body is radially symmetric, so left and right poses
// need no mirroring beyond the (bx, by) anchor drawSnowmanHead() already receives.
static void drawSnowmanBody(int bx, int by) {
    tft.fillCircle(bx, by + 21, 12, C_SNOWMAN);                   // body
    tft.fillCircle(bx, by + 15, 1, C_SNOWMAN_COAL);               // top button
    tft.fillCircle(bx, by + 21, 1, C_SNOWMAN_COAL);               // middle button
    tft.fillCircle(bx, by + 27, 1, C_SNOWMAN_COAL);               // bottom button
}

// Full-body snowman sitting beside the cat — used when the snowman is owned without the
// blanket, since there's no blanket edge to tuck a lone head behind. Buttons stay fixed to
// C_SNOWMAN_COAL rather than the accent color, matching the fixed-detail convention the
// other stuffies use for their non-accent features.
static void drawSnowmanFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawSnowmanHead(bx, by, accentColor);
    drawSnowmanBody(bx, by);
}

// Right-arm slot pose (DIY-64) — see drawTeddyHeld() for placement rationale.
static void drawSnowmanHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawSnowmanHead(bx, by, accentColor);
    drawSnowmanBody(bx, by);
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale.
static void drawSnowmanHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    drawSnowmanHead(bx, by, accentColor);
}

// Shared ear/head/cheek/eyes/nose art reused by both pikachu variants below (DIY-112). Ears
// are pointed triangles with black tips rather than the round/oval ears the other stuffies
// use, and the red cheek patches are pikachu's signature feature so they stay fixed to
// C_PIKACHU_CHEEK rather than taking the accent color — only the small chin patch takes
// `chinColor` (accentColor), matching the other stuffies' one-accented-detail convention.
static void drawPikachuHead(int bx, int by, uint16_t chinColor) {
    tft.fillTriangle(bx - 11, by - 8, bx - 4, by - 8, bx - 8, by - 25, C_PIKACHU);       // left ear
    tft.fillTriangle(bx - 9,  by - 18, bx - 6, by - 18, bx - 8, by - 25, C_PIKACHU_MARK); // left ear tip
    tft.fillTriangle(bx + 4,  by - 8, bx + 11, by - 8, bx + 8, by - 25, C_PIKACHU);       // right ear
    tft.fillTriangle(bx + 6,  by - 18, bx + 9, by - 18, bx + 8, by - 25, C_PIKACHU_MARK); // right ear tip
    tft.fillCircle(bx,     by,     10, C_PIKACHU);        // head
    tft.fillCircle(bx - 8, by + 3, 4, C_PIKACHU_CHEEK);   // left cheek
    tft.fillCircle(bx + 8, by + 3, 4, C_PIKACHU_CHEEK);   // right cheek
    tft.fillCircle(bx,     by + 5, 3, chinColor);         // chin patch
    tft.fillCircle(bx - 4, by - 3, 1, C_DARK);   // left eye
    tft.fillCircle(bx + 4, by - 3, 1, C_DARK);   // right eye
    tft.fillCircle(bx,     by + 2, 1, C_DARK);   // nose
}

// Lightning-bolt tail zigzag shared by the full-body pikachu poses below — drawn as two
// offset triangles for the bolt's angular kink, with a black tip mirroring the ear tips.
// `dir` is +1 for the left-slot poses (bolt kinks rightward, over the near shoulder) and -1
// for the right-arm slot (kinks leftward), matching drawSquirrelHeld()'s sign-flip approach
// so the tail always pokes toward the cat's body rather than away from it — needed to stay
// inside drawAnimal()'s CAT_CX ± 50 redraw clear rect, which an away-pointing tail overshoots.
static void drawPikachuTail(int bx, int by, int dir) {
    tft.fillTriangle(bx + dir * 10, by + 20, bx + dir * 20, by + 13, bx + dir * 14, by + 8, C_PIKACHU);       // tail lower half
    tft.fillTriangle(bx + dir * 14, by + 8,  bx + dir * 23, by + 3,  bx + dir * 16, by - 8, C_PIKACHU);       // tail upper half
    tft.fillTriangle(bx + dir * 19, by - 3,  bx + dir * 23, by + 3,  bx + dir * 16, by - 8, C_PIKACHU_MARK);  // dark tip
}

// Pikachu peeking out beside the head, tucked into the blanket's top edge — only reads
// correctly when the blanket is also owned to tuck behind. A bit of the lightning-bolt tail
// pokes over the shoulder, matching drawSquirrelPeeking()'s partial-tail treatment.
static void drawPikachuPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    tft.fillTriangle(bx + 13, by + 5, bx + 20, by - 3, bx + 14, by - 8, C_PIKACHU);      // bit of tail poking over the shoulder
    tft.fillTriangle(bx + 16, by - 5, bx + 20, by - 3, bx + 14, by - 8, C_PIKACHU_MARK); // dark tip
    drawPikachuHead(bx, by, accentColor);
}

// Full-body pikachu sitting beside the cat — used when pikachu is owned without the
// blanket, since there's no blanket edge to tuck a lone head behind.
static void drawPikachuFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawPikachuTail(bx, by, 1);
    drawPikachuHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_PIKACHU);  // body
    tft.fillCircle(bx, by + 21, 5, accentColor);                // chest patch
    tft.fillCircle(bx - 6, by + 39, 5, C_PIKACHU);              // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_PIKACHU);              // right foot
}

// Right-arm slot pose (DIY-64) — an exact mirror of drawPikachuFull(), with the tail's `dir`
// flipped (see drawPikachuTail()) so it still pokes toward the cat's body on this side.
static void drawPikachuHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawPikachuTail(bx, by, -1);
    drawPikachuHead(bx, by, accentColor);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_PIKACHU);  // body
    tft.fillCircle(bx, by + 21, 5, accentColor);                // chest patch
    tft.fillCircle(bx - 6, by + 39, 5, C_PIKACHU);              // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_PIKACHU);              // right foot
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale. Tail bit
// mirrored to poke toward the body (leftward) rather than drawPikachuPeeking()'s rightward
// poke, keeping the same "over the near shoulder" silhouette on this side.
static void drawPikachuHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    tft.fillTriangle(bx - 13, by + 5, bx - 20, by - 3, bx - 14, by - 8, C_PIKACHU);      // bit of tail poking over the shoulder
    tft.fillTriangle(bx - 16, by - 5, bx - 20, by - 3, bx - 14, by - 8, C_PIKACHU_MARK); // dark tip
    drawPikachuHead(bx, by, accentColor);
}

// Shared ear/head/ruff/face art reused by both eevee variants (DIY-113). Scaled to match
// Pikachu's proportions (10px head) rather than the smaller teddy/bunny/squirrel scale. Ears
// are large and pointed with a darker-brown outer tip and light-beige inner sliver near the
// base (fox-like, per reference — not Pikachu's plain black-tipped ear), and the light-beige
// neck ruff is a wide U-shaped collar below the jaw (several overlapping circles), not a
// small chest patch. Both C_EEVEE_DARK/C_EEVEE_LIGHT are fixed, pikachu-cheeks-style, since
// they're breed-defining traits, not customizable — so unlike drawTeddyHead()/
// drawPikachuHead() this helper takes no accent parameter, and Eevee's full-body poses have
// no accent-colored belly patch at all (see drawEeveeFull()). Eyes are bigger/rounder than
// the other stuffies' single-pixel dots; eyes, nose, and mouth are all black (COM-266),
// distinct from the ear-tip brown; a small smile is added below the nose, unlike any other stuffy.
static void drawEeveeHead(int bx, int by) {
    tft.fillTriangle(bx - 13, by - 6, bx - 3, by - 6, bx - 9, by - 28, C_EEVEE);        // left ear
    tft.fillTriangle(bx - 10, by - 19, bx - 6, by - 19, bx - 9, by - 28, C_EEVEE_DARK); // left ear darker-brown tip
    tft.fillTriangle(bx - 9,  by - 8,  bx - 5, by - 8,  bx - 7, by - 16, C_EEVEE_LIGHT); // left ear inner
    tft.fillTriangle(bx + 3,  by - 6, bx + 13, by - 6, bx + 9, by - 28, C_EEVEE);       // right ear
    tft.fillTriangle(bx + 6,  by - 19, bx + 10, by - 19, bx + 9, by - 28, C_EEVEE_DARK); // right ear darker-brown tip
    tft.fillTriangle(bx + 5,  by - 8,  bx + 9, by - 8,  bx + 7, by - 16, C_EEVEE_LIGHT); // right ear inner
    tft.fillCircle(bx,      by,      10, C_EEVEE);        // head
    // Neck ruff — a U-shaped collar sitting below the jawline, dipping lowest at the center,
    // rather than a solid blob against the chin — keeps it from reading as a beard covering
    // the muzzle. Drawn before the face features below, which sit on top of/above it.
    tft.fillCircle(bx - 9, by + 9,  4, C_EEVEE_LIGHT);  // neck ruff, left jaw
    tft.fillCircle(bx + 9, by + 9,  4, C_EEVEE_LIGHT);  // neck ruff, right jaw
    tft.fillCircle(bx - 4, by + 12, 4, C_EEVEE_LIGHT);  // neck ruff, left dip connector
    tft.fillCircle(bx + 4, by + 12, 4, C_EEVEE_LIGHT);  // neck ruff, right dip connector
    tft.fillCircle(bx,     by + 15, 5, C_EEVEE_LIGHT);  // neck ruff, lowest center point
    // Face — eyes, nose, and a small smile on the muzzle, clearly above the ruff.
    tft.fillCircle(bx - 4, by - 2, 2, C_EEVEE_BLACK);   // left eye (black, big and round)
    tft.fillCircle(bx + 4, by - 2, 2, C_EEVEE_BLACK);   // right eye (black, big and round)
    tft.fillCircle(bx,     by + 3, 1, C_EEVEE_BLACK);   // nose
    tft.drawLine(bx - 2, by + 5, bx,     by + 6, C_EEVEE_BLACK);  // mouth, left half of smile
    tft.drawLine(bx,     by + 6, bx + 2, by + 5, C_EEVEE_BLACK);  // mouth, right half of smile
}

// Tapered fox-tail shape shared by the full-body eevee poses below — a 3-triangle strip
// (base outer/inner, a shared mid edge, then a single triangle collapsing to a point) rather
// than pikachu's zigzag-bolt geometry, which left the light-beige tip as a near-degenerate
// sliver (barely visible) not reliably joined to the brown segment (a visible gap at the
// bend, from the two pieces only sharing a single vertex rather than a full edge). Here the
// beige tip triangle shares its entire base edge (O1-I1) with the brown trapezoid's last
// triangle, guaranteeing no gap, and tapers from that full-width edge down to a single point,
// giving the tip real visible area instead of a sliver. `dir` is +1 for the left-slot poses
// (tail kinks rightward, over the near shoulder) and -1 for the right-arm slot.
static void drawEeveeTail(int bx, int by, int dir) {
    tft.fillTriangle(bx + dir * 11, by + 20, bx + dir * 6,  by + 16, bx + dir * 20, by + 10, C_EEVEE);       // tail base, outer half
    tft.fillTriangle(bx + dir * 6,  by + 16, bx + dir * 20, by + 10, bx + dir * 14, by + 7,  C_EEVEE);       // tail base, inner half — shares the O1-I1 edge below with the tip
    tft.fillTriangle(bx + dir * 20, by + 10, bx + dir * 14, by + 7,  bx + dir * 23, by - 6,  C_EEVEE_LIGHT); // tapered light-beige tip, joined along the full O1-I1 edge
}

// Eevee peeking out beside the head, tucked into the blanket's top edge — only reads
// correctly when the blanket is also owned to tuck behind. A bit of the bushy tail pokes
// over the shoulder, matching drawSquirrelPeeking()'s/drawPikachuPeeking()'s partial-tail
// treatment.
static void drawEeveePeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    tft.fillTriangle(bx + 13, by + 3, bx + 9,  by,     bx + 19, by - 5,  C_EEVEE);       // bit of tail poking over the shoulder
    tft.fillTriangle(bx + 9,  by,     bx + 19, by - 5,  bx + 22, by - 10, C_EEVEE_LIGHT); // tapered light-beige tip, joined along the shared edge above
    drawEeveeHead(bx, by);
}

// Full-body eevee sitting beside the cat — used when eevee is owned without the blanket,
// since there's no blanket edge to tuck a lone head behind. No belly patch — unlike the
// other stuffies, Eevee's real silhouette has no separate lighter patch on the stomach, so
// the body is a plain, uninterrupted fur color (accentColor goes unused here). Body/feet are
// drawn *before* the head so the head's neck ruff isn't overpainted — the body's corner
// radius (10) is half its width, so its top is a full semicircle that would otherwise cover
// most of the ruff. Drawing it first still leaves no gap, since the head circle's bottom
// (by+10) overlaps the body dome's apex (by+8).
static void drawEeveeFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawEeveeTail(bx, by, 1);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_EEVEE);  // body
    tft.fillCircle(bx - 6, by + 39, 5, C_EEVEE);              // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_EEVEE);              // right foot
    drawEeveeHead(bx, by);
}

// Right-arm slot pose (DIY-64) — an exact mirror of drawEeveeFull(), with the tail's `dir`
// flipped (see drawEeveeTail()) so it still pokes toward the cat's body on this side.
static void drawEeveeHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawEeveeTail(bx, by, -1);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_EEVEE);  // body
    tft.fillCircle(bx - 6, by + 39, 5, C_EEVEE);              // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_EEVEE);              // right foot
    drawEeveeHead(bx, by);
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale. Tail bit
// mirrored to poke toward the body (leftward) rather than drawEeveePeeking()'s rightward poke,
// keeping the same "over the near shoulder" silhouette on this side.
static void drawEeveeHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    tft.fillTriangle(bx - 13, by + 3, bx - 9,  by,     bx - 19, by - 5,  C_EEVEE);       // bit of tail poking over the shoulder
    tft.fillTriangle(bx - 9,  by,     bx - 19, by - 5,  bx - 22, by - 10, C_EEVEE_LIGHT); // tapered light-beige tip, joined along the shared edge above
    drawEeveeHead(bx, by);
}

// One of sylveon's ribbon feelers (COM-268): a 2px-wide ribbon from (x0,y0) to (x1,y1), white
// for its first half, then a pink band, then blue out to a round blue tip, matching the official
// art's banding. Thickened by redrawing the line at a 1px offset in both axes, since TFT_eSPI
// has no wide line. The white stretch has to land on the background, not the white face, or the
// feeler shrinks to a floating blue dot, which is why drawSylveonHead() roots it at the face edge.
static void drawSylveonFeeler(int x0, int y0, int x1, int y1) {
    int bandX = x0 + (x1 - x0) * 5 / 10, bandY = y0 + (y1 - y0) * 5 / 10;  // white -> pink
    int tipX  = x0 + (x1 - x0) * 7 / 10, tipY  = y0 + (y1 - y0) * 7 / 10;  // pink -> blue
    for (int ox = 0; ox <= 1; ox++) {
        for (int oy = 0; oy <= 1; oy++) {
            tft.drawLine(x0 + ox, y0 + oy, bandX + ox, bandY + oy, C_SYLVEON);
            tft.drawLine(bandX + ox, bandY + oy, tipX + ox, tipY + oy, C_SYLVEON_PINK);
            tft.drawLine(tipX + ox, tipY + oy, x1 + ox, y1 + oy, C_SYLVEON_BLUE);
        }
    }
    tft.fillCircle(x1, y1, 2, C_SYLVEON_BLUE);  // blue ribbon tip
}

// A small pink bow, two wing triangles meeting at a knot at (x,y). `knotColor` is blue for the
// head bow, where it echoes the feelers' blue, and pink for the neck bow, which is all pink.
static void drawSylveonBow(int x, int y, int halfW, uint16_t knotColor) {
    tft.fillTriangle(x, y, x - halfW, y - 3, x - halfW, y + 3, C_SYLVEON_PINK);  // left wing
    tft.fillTriangle(x, y, x + halfW, y - 3, x + halfW, y + 3, C_SYLVEON_PINK);  // right wing
    tft.fillCircle(x, y, 1, knotColor);                                          // knot
}

// Shared ear/head/bow/feeler/face art reused by every sylveon pose (COM-268), at Eevee's
// proportions (10px head, same ear triangles) since it's an Eevee evolution. Colors follow the
// official art: pink ears with a blue inner sliver, a white face under a pink widow's-peak
// tuft, big blue eyes, and a pink bow at the neck in place of Eevee's ruff. One ribbon feeler
// hangs off each side of the face. The head bow sits on the outer side, away from the cat, with
// its feeler trailing outward; the inner one drapes straight down the cheek so it stays clear of
// the cat. `dir` is +1 for the left-slot poses (cat to the right, so the bow goes on the left)
// and -1 for the right-arm slot. The bow sits on the face edge rather than the ear base, because
// a pink bow on the pink ear disappeared. All colors are fixed, Eevee-style, so this helper
// takes no accent color.
static void drawSylveonHead(int bx, int by, int dir) {
    tft.fillTriangle(bx - 13, by - 6, bx - 3, by - 6, bx - 9, by - 28, C_SYLVEON_PINK);  // left ear
    tft.fillTriangle(bx - 9,  by - 8, bx - 5, by - 8, bx - 7, by - 17, C_SYLVEON_BLUE);  // left ear inner
    tft.fillTriangle(bx + 3,  by - 6, bx + 13, by - 6, bx + 9, by - 28, C_SYLVEON_PINK); // right ear
    tft.fillTriangle(bx + 5,  by - 8, bx + 9, by - 8, bx + 7, by - 17, C_SYLVEON_BLUE);  // right ear inner
    tft.fillCircle(bx, by, 10, C_SYLVEON);                                               // head
    tft.fillTriangle(bx - 6, by - 9, bx + 6, by - 9, bx, by - 4, C_SYLVEON_PINK);        // pink widow's-peak tuft
    tft.fillRect(bx - 4, by - 10, 9, 2, C_SYLVEON_PINK);                                 // tuft top, filling the head circle's crown
    // One feeler per side of the face, drawn before the head bow so the bow covers the outer root.
    int ox = bx - dir * 11, oy = by - 4;               // outer side, under the head bow
    int ix = bx + dir * 10, iy = by - 3;               // inner side, the cheek nearest the cat
    drawSylveonFeeler(ox, oy, ox - dir * 12, oy + 6);  // outer feeler, trailing outward and down
    drawSylveonFeeler(ix, iy, ix + dir * 1,  iy + 14); // inner feeler, hanging almost straight down the cheek, inside the tail
    drawSylveonBow(ox, oy, 3, C_SYLVEON_BLUE);
    drawSylveonBow(bx, by + 10, 4, C_SYLVEON_PINK);     // neck bow, under the chin
    // Face — tall egg-shaped blue eyes with a white highlight in the upper corner, a nose, and a
    // small smile. No black pupil: a black centre dot read as a creepy stare, where the official
    // art's eyes are all blue with a white glint.
    tft.fillEllipse(bx - 4, by - 1, 2, 3, C_SYLVEON_BLUE);  // left eye
    tft.fillEllipse(bx + 4, by - 1, 2, 3, C_SYLVEON_BLUE);  // right eye
    tft.fillRect(bx - 5, by - 2, 1, 2, TFT_WHITE);          // left eye highlight
    tft.fillRect(bx + 3, by - 2, 1, 2, TFT_WHITE);          // right eye highlight
    tft.drawPixel(bx,     by + 3, C_SYLVEON_BLACK);         // nose
    tft.drawLine(bx - 2, by + 5, bx,     by + 6, C_SYLVEON_BLACK);  // mouth, left half of smile
    tft.drawLine(bx,     by + 6, bx + 2, by + 5, C_SYLVEON_BLACK);  // mouth, right half of smile
}

// Sylveon's tail: the same shared-edge 3-triangle strip as drawEeveeTail(), but all pink (no
// contrasting tip) and slimmer, since sylveon's tail is a narrow ribbon-like curl rather than
// Eevee's bushy fox tail. `dir` is +1 for the left-slot poses, -1 for the right-arm slot.
static void drawSylveonTail(int bx, int by, int dir) {
    tft.fillTriangle(bx + dir * 10, by + 20, bx + dir * 7,  by + 17, bx + dir * 17, by + 9, C_SYLVEON_PINK);  // tail base, outer half
    tft.fillTriangle(bx + dir * 7,  by + 17, bx + dir * 17, by + 9,  bx + dir * 14, by + 7, C_SYLVEON_PINK);  // tail base, inner half
    tft.fillTriangle(bx + dir * 17, by + 9,  bx + dir * 14, by + 7,  bx + dir * 21, by - 4, C_SYLVEON_PINK);  // tapered tip
}

// Sylveon peeking out beside the head, tucked into the blanket's top edge, with a bit of the
// pink tail over the shoulder, same as drawEeveePeeking().
static void drawSylveonPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    tft.fillTriangle(bx + 13, by + 3, bx + 10, by + 1, bx + 18, by - 4, C_SYLVEON_PINK);  // bit of slim tail poking over the shoulder
    tft.fillTriangle(bx + 10, by + 1, bx + 18, by - 4, bx + 20, by - 9, C_SYLVEON_PINK);  // tapered tip
    drawSylveonHead(bx, by, 1);
}

// Full-body sylveon sitting beside the cat, used when it's owned without the blanket. A plain
// white body with pink feet (sylveon's lower legs are pink) and no belly patch, so accentColor
// goes unused, as with Eevee. Body before head, so the neck bow isn't overpainted (see
// drawEeveeFull()).
static void drawSylveonFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawSylveonTail(bx, by, 1);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_SYLVEON);  // body
    tft.fillCircle(bx - 6, by + 39, 5, C_SYLVEON_PINK);         // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_SYLVEON_PINK);         // right foot
    drawSylveonHead(bx, by, 1);
}

// Right-arm slot pose (DIY-64): an exact mirror of drawSylveonFull(), with the tail and the
// head bow flipped so the tail still pokes toward the cat and the feelers still trail away.
static void drawSylveonHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    // The outer feeler and the head bow's outer wing reach x bx+12..bx+25, past the
    // CAT_CX ± 50 rect drawAnimal() clears each frame (the rule drawPikachuTail() points its tail
    // inward for). Erase that strip here first, tall enough to cover the previous frame's
    // ±3 px Celebrate bounce, or the bounce smears blue/pink ghost pixels beside the cat until
    // the next full backdrop repaint. The strip ends at x 184, clear of the badge column's
    // right-aligned text and the right-side "Zz" marks (x 188+).
    zoneFillRect(bx + 12, by - 13, 15, 24);
    drawSylveonTail(bx, by, -1);
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_SYLVEON);  // body
    tft.fillCircle(bx - 6, by + 39, 5, C_SYLVEON_PINK);         // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_SYLVEON_PINK);         // right foot
    drawSylveonHead(bx, by, -1);
}

// Night-only right-arm variant (DIY-64), see drawTeddyHeldPeeking(). The tail bit is mirrored
// to poke toward the body, as in drawEeveeHeldPeeking().
static void drawSylveonHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    tft.fillTriangle(bx - 13, by + 3, bx - 10, by + 1, bx - 18, by - 4, C_SYLVEON_PINK);  // bit of slim tail poking over the shoulder
    tft.fillTriangle(bx - 10, by + 1, bx - 18, by - 4, bx - 20, by - 9, C_SYLVEON_PINK);  // tapered tip
    drawSylveonHead(bx, by, -1);
}

// One of umbreon's yellow rings across a triangle (COM-508): a band from `t0` to `t1` tenths of
// the way from the base edge (ax,ay)-(bx,by) toward the apex (tx,ty), filled as two triangles.
// Cutting the band out of the triangle's own edges keeps it about as wide as the ear or tail at
// that height. Integer rounding puts a few pixels just outside the outline (a 1 px strip on
// each ear ring's outer edge, one pixel on the tail ring), as in the approved mockup.
static void drawUmbreonRing(int ax, int ay, int bx, int by, int tx, int ty, int t0, int t1) {
    int a0x = ax + (tx - ax) * t0 / 10, a0y = ay + (ty - ay) * t0 / 10;
    int b0x = bx + (tx - bx) * t0 / 10, b0y = by + (ty - by) * t0 / 10;
    int a1x = ax + (tx - ax) * t1 / 10, a1y = ay + (ty - ay) * t1 / 10;
    int b1x = bx + (tx - bx) * t1 / 10, b1y = by + (ty - by) * t1 / 10;
    tft.fillTriangle(a0x, a0y, b0x, b0y, b1x, b1y, C_UMBREON_RING);
    tft.fillTriangle(a0x, a0y, b1x, b1y, a1x, a1y, C_UMBREON_RING);
}

// A small upright yellow oval ring with a dark centre slot, centred on (x,y): 5×7 px, the
// forehead and leg rings from the official art. fillEllipse() draws nothing below a 2 px radius,
// which is why this is the smallest oval that still reads as a ring.
static void drawUmbreonOval(int x, int y) {
    tft.fillEllipse(x, y, 2, 3, C_UMBREON_RING);
    tft.fillRect(x, y - 1, 1, 3, C_UMBREON);
}

// Shared ear/head/face art reused by every umbreon pose (COM-508), at Eevee's proportions
// (10px head, same ear triangles) since it's an Eevee evolution. Matched to the official art and
// the Pokémon HOME render: solid charcoal ears with one yellow ring partway up, a yellow oval on
// the forehead, and red eyes. No neck ruff, since umbreon's neck is smooth. The eyes copy
// Sylveon's tall egg shape and white glint, plus a dark pupil as in the reference art. The
// forehead oval sits at by-7, not by-6, so it clears the tops of those taller eyes. Fixed
// colors, so no accent parameter, as with Eevee and Sylveon.
static void drawUmbreonHead(int bx, int by) {
    tft.fillTriangle(bx - 13, by - 6, bx - 3, by - 6, bx - 9, by - 28, C_UMBREON);       // left ear
    drawUmbreonRing(bx - 13, by - 6, bx - 3, by - 6, bx - 9, by - 28, 5, 7);              // left ear ring
    tft.fillTriangle(bx + 3, by - 6, bx + 13, by - 6, bx + 9, by - 28, C_UMBREON);       // right ear
    drawUmbreonRing(bx + 3, by - 6, bx + 13, by - 6, bx + 9, by - 28, 5, 7);              // right ear ring
    tft.fillCircle(bx, by, 10, C_UMBREON);                                                // head
    drawUmbreonOval(bx, by - 7);                                                          // forehead ring
    tft.fillEllipse(bx - 4, by - 1, 2, 3, C_UMBREON_EYE);  // left eye
    tft.fillEllipse(bx + 4, by - 1, 2, 3, C_UMBREON_EYE);  // right eye
    tft.fillRect(bx - 4, by - 1, 1, 2, C_UMBREON_DARK);    // left pupil
    tft.fillRect(bx + 4, by - 1, 1, 2, C_UMBREON_DARK);    // right pupil
    tft.fillRect(bx - 5, by - 2, 1, 2, TFT_WHITE);         // left eye highlight
    tft.fillRect(bx + 3, by - 2, 1, 2, TFT_WHITE);         // right eye highlight
    tft.drawLine(bx - 2, by + 5, bx,     by + 6, C_UMBREON_DARK);  // mouth, left half of smile
    tft.drawLine(bx,     by + 6, bx + 2, by + 5, C_UMBREON_DARK);  // mouth, right half of smile
}

// Umbreon's tail: drawEeveeTail()'s 3-triangle strip, all charcoal, with one yellow ring across
// the middle of the tapered part. `dir` is +1 for the left-slot poses, -1 for the right-arm slot.
static void drawUmbreonTail(int bx, int by, int dir) {
    tft.fillTriangle(bx + dir * 11, by + 20, bx + dir * 6,  by + 16, bx + dir * 20, by + 10, C_UMBREON);  // tail base, outer half
    tft.fillTriangle(bx + dir * 6,  by + 16, bx + dir * 20, by + 10, bx + dir * 14, by + 7,  C_UMBREON);  // tail base, inner half
    tft.fillTriangle(bx + dir * 20, by + 10, bx + dir * 14, by + 7,  bx + dir * 23, by - 6,  C_UMBREON);  // tapered tip
    drawUmbreonRing(bx + dir * 20, by + 10, bx + dir * 14, by + 7, bx + dir * 23, by - 6, 3, 6);           // tail ring
}

// Body and feet shared by the full-body poses: Eevee's body, all charcoal, with a yellow oval
// ring on each front leg just above the feet.
static void drawUmbreonBody(int bx, int by) {
    tft.fillRoundRect(bx - 10, by + 8, 20, 30, 10, C_UMBREON);  // body
    tft.fillCircle(bx - 6, by + 39, 5, C_UMBREON);              // left foot
    tft.fillCircle(bx + 6, by + 39, 5, C_UMBREON);              // right foot
    drawUmbreonOval(bx - 5, by + 30);                           // left leg ring
    drawUmbreonOval(bx + 5, by + 30);                           // right leg ring
}

// Umbreon peeking out beside the head, tucked into the blanket's top edge, with a bit of the
// ringed tail over the shoulder, same as drawEeveePeeking().
static void drawUmbreonPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 40, by = cy - 6;
    tft.fillTriangle(bx + 13, by + 3, bx + 9,  by,     bx + 19, by - 5,  C_UMBREON);  // bit of tail poking over the shoulder
    tft.fillTriangle(bx + 9,  by,     bx + 19, by - 5,  bx + 22, by - 10, C_UMBREON);  // tapered tip
    drawUmbreonRing(bx + 9, by, bx + 19, by - 5, bx + 22, by - 10, 0, 4);              // tail ring
    drawUmbreonHead(bx, by);
}

// Full-body umbreon sitting beside the cat, used when it's owned without the blanket.
// accentColor goes unused, as with Eevee. Body before head, as in drawEeveeFull().
static void drawUmbreonFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawUmbreonTail(bx, by, 1);
    drawUmbreonBody(bx, by);
    drawUmbreonHead(bx, by);
}

// Right-arm slot pose (DIY-64): an exact mirror of drawUmbreonFull(), with the tail's `dir`
// flipped so it still pokes toward the cat. Same footprint as drawEeveeHeld(), so unlike
// drawSylveonHeld() it needs no extra backdrop strip cleared.
static void drawUmbreonHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawUmbreonTail(bx, by, -1);
    drawUmbreonBody(bx, by);
    drawUmbreonHead(bx, by);
}

// Night-only right-arm variant (DIY-64), see drawTeddyHeldPeeking(). The tail bit is mirrored
// to poke toward the body, as in drawEeveeHeldPeeking().
static void drawUmbreonHeldPeeking(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 40, by = cy - 6;
    tft.fillTriangle(bx - 13, by + 3, bx - 9,  by,     bx - 19, by - 5,  C_UMBREON);  // bit of tail poking over the shoulder
    tft.fillTriangle(bx - 9,  by,     bx - 19, by - 5,  bx - 22, by - 10, C_UMBREON);  // tapered tip
    drawUmbreonRing(bx - 9, by, bx - 19, by - 5, bx - 22, by - 10, 0, 4);              // tail ring
    drawUmbreonHead(bx, by);
}

// Shared antler/ear/head/snout/face art for every reindeer pose (December-only, COM-637): the
// teddy's layout with a pair of small 2px tan antlers (each with one tine) rising from the top of
// the head, and small oval ears out to the sides. The snout takes the accent colour, like the
// other stuffies' snouts. Everything stays within bx±9, the teddy's footprint, and the antlers
// within bx±7: in the right-arm poses (bx = cx+38 by day, cx+40 at night) that keeps the head
// inside drawAnimal()'s cat clear rect (x 70–169).
static void drawReindeerHead(int bx, int by, uint16_t snoutColor) {
    for (int side = -1; side <= 1; side += 2) {
        for (int t = 0; t < 2; t++) {
            tft.drawLine(bx + side * (2 + t), by - 7, bx + side * (5 + t), by - 19, C_ANTLER);    // beam
            tft.drawLine(bx + side * 4, by - 12 - t, bx + side * 7, by - 15 - t, C_ANTLER);      // tine
        }
        tft.fillEllipse(bx + side * 7, by - 4, 2, 2, C_REINDEER);  // ear, peeking out past the head
    }
    tft.fillCircle(bx, by, 9, C_REINDEER);                   // head
    tft.fillEllipse(bx, by + 4, 5, 3, snoutColor);           // snout
    tft.fillCircle(bx, by + 2, 2, C_DARK);                   // nose
    tft.fillCircle(bx - 3, by - 3, 1, C_DARK);               // left eye
    tft.fillCircle(bx + 3, by - 3, 1, C_DARK);               // right eye
}

// Body shared by the reindeer's full-body poses: the teddy's body with a red collar and a gold
// bell at the neck, a belly patch in the accent colour and dark hooves. Symmetric, so the left
// and right poses need no mirroring.
static void drawReindeerBody(int bx, int by, uint16_t accentColor) {
    tft.fillRoundRect(bx - 8, by + 7, 16, 24, 8, C_REINDEER);  // body
    tft.fillCircle(bx, by + 21, 4, accentColor);               // belly patch
    tft.fillCircle(bx - 5, by + 31, 4, C_FIREPLACE_WOOD);      // left hoof
    tft.fillCircle(bx + 5, by + 31, 4, C_FIREPLACE_WOOD);      // right hoof
    tft.fillRect(bx - 7, by + 10, 14, 2, C_SANTA_RED);         // collar, just below the head
    tft.fillCircle(bx, by + 13, 2, C_XMAS_GOLD);               // bell
}

// Reindeer peeking out beside the head, tucked into the blanket's top edge.
static void drawReindeerPeeking(int cx, int cy, uint16_t accentColor) {
    drawReindeerHead(cx - 40, cy - 6, accentColor);
}

// Full-body reindeer sitting beside the cat, used when it's owned without the blanket.
static void drawReindeerFull(int cx, int cy, uint16_t accentColor) {
    int bx = cx - 38, by = cy - 8;
    drawReindeerBody(bx, by, accentColor);
    drawReindeerHead(bx, by, accentColor);
}

// Right-arm slot pose (DIY-64): drawReindeerFull() on the other side.
static void drawReindeerHeld(int cx, int cy, uint16_t accentColor) {
    int bx = cx + 38, by = cy - 8;
    drawReindeerBody(bx, by, accentColor);
    drawReindeerHead(bx, by, accentColor);
}

// Night-only right-arm variant (DIY-64) — see drawTeddyHeldPeeking() for rationale.
static void drawReindeerHeldPeeking(int cx, int cy, uint16_t accentColor) {
    drawReindeerHead(cx + 40, cy - 6, accentColor);
}

// Deeply-closed, sleepy eyes for the sleep-window peek — thinner and gently curled at
// the outer corners than drawEyes()'s blink-style dash, so the cat reads as actually
// asleep rather than mid-blink.
static void drawSleepyEyes(int cx, int cy) {
    tft.fillRect(cx - 28, cy - 50, 56, 26, catBodyColor());  // restore head colour before drawing eyes
    tft.fillRoundRect(cx - 24, cy - 39, 20, 3, 1, C_DARK);
    tft.fillRoundRect(cx +  4, cy - 39, 20, 3, 1, C_DARK);
    tft.drawLine(cx - 24, cy - 39, cx - 27, cy - 42, C_DARK);  // outer curl, left eye
    tft.drawLine(cx + 24, cy - 39, cx + 27, cy - 42, C_DARK);  // outer curl, right eye
}

// Shared flat-color backdrop for placeholder themes with no dedicated art yet (DIY-38).
// Reads the equipped theme's own bgColor rather than hardcoding a color, so every
// flat-color entry in ROOM_THEMES[] can point at this one function.
static void drawFlatThemeBackground(int x, int y, int w, int h) {
    tft.fillRect(x, y, w, h, zoneBgColor());
}

// Fixed star field for the Starry Night theme — pre-generated positions rather than
// re-randomized per call, so repeated partial redraws (see zoneFillRect()) always agree.
// `r` is the fill radius; 0 means a single pixel.
struct Star { int16_t x, y; uint8_t r; };
static constexpr Star STARRY_NIGHT_STARS[] = {
    {60, 55, 0}, {85, 90, 1}, {115, 65, 0}, {145, 100, 0}, {170, 60, 1},
    {195, 85, 0}, {215, 130, 1}, {60, 145, 0}, {100, 160, 0}, {135, 178, 1},
    {175, 155, 0}, {205, 178, 0}, {40, 115, 1}, {225, 55, 0}, {150, 45, 0},
    {90, 45, 1}, {220, 105, 0}, {15, 165, 0},
    {32, 198, 1}, {204, 206, 1}, {52, 226, 0}, {230, 232, 0}, {12, 246, 0}, {190, 252, 0},
};
static constexpr int STARRY_NIGHT_STAR_COUNT = sizeof(STARRY_NIGHT_STARS) / sizeof(STARRY_NIGHT_STARS[0]);

// "Starry Night" room theme: a small moon near the top-left of the zone, plus a fixed
// scatter of stars, on a plain black backdrop. tft.setViewport(..., false) clips every draw
// call below to exactly the requested (x,y,w,h) rect while keeping absolute screen
// coordinates — this lets the theme draw its whole scene unconditionally on every call,
// including the frequent small erasures elsewhere in drawAnimal() (a sparkle box, the
// points corner, etc.), and have only the relevant slice actually reach the display.
static void drawStarryNightBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, TFT_BLACK);

    // Moon — top-left of the zone, with a couple of small craters for texture
    tft.fillCircle(24, ANIMAL_Y + 22, 10, 0xFFDB);   // pale warm-white moon
    tft.fillCircle(21, ANIMAL_Y + 19, 2, 0xEF7A);    // crater
    tft.fillCircle(28, ANIMAL_Y + 26, 1, 0xEF7A);    // crater

    for (int i = 0; i < STARRY_NIGHT_STAR_COUNT; i++) {
        const Star& s = STARRY_NIGHT_STARS[i];
        if (s.r == 0) tft.drawPixel(s.x, s.y, TFT_WHITE);
        else          tft.fillCircle(s.x, s.y, s.r, TFT_WHITE);
    }

    tft.resetViewport();
}

// Fixed layout for the "6-7" meme theme's four digit pairs — position, rotation angle, and
// a distinct color per digit, pre-set rather than randomized per call for the same
// repeated-partial-redraw reason as STARRY_NIGHT_STARS above. Angles are deliberately
// mismatched (not a shared value) so the pairs don't read as one uniform rotation.
struct SixSeven { int16_t x, y; int16_t angle; uint16_t color6; uint16_t color7; };
static constexpr SixSeven SIX_SEVENS[] = {
    {50,  ANIMAL_Y + 35,  -14, 0x07FF, 0xF81F},  // cyan 6 / magenta 7
    {195, ANIMAL_Y + 96,    9, 0xFFE0, 0x07E0},  // yellow 6 / green 7 — right side, between the points text and the "Zz"
    {34,  ANIMAL_Y + 140, -20, 0xFD20, 0x781F},  // orange 6 / purple 7 — left, below the "Zz"
    {206, ANIMAL_Y + 180,  16, 0xF800, 0x07FF},  // red 6 / cyan 7 — bottom-right
};
static constexpr int SIX_SEVEN_COUNT = sizeof(SIX_SEVENS) / sizeof(SIX_SEVENS[0]);
static constexpr int SIX_SEVEN_SPRITE_W = 44, SIX_SEVEN_SPRITE_H = 30;

// "6-7" meme room theme (DIY-87): four "67" digit pairs, each digit its own color, each
// pair tilted at its own angle, scattered on a black backdrop. TFT_eSPI's drawString() can't
// rotate text directly, so each pair is drawn at 0 degrees into a small offscreen sprite and
// then stamped onto the zone with pushRotated() — the standard TFT_eSPI technique for angled
// text — pivoting around the sprite's own center so it tilts in place rather than swinging
// around a corner. The sprite is created once and kept alive for the process lifetime rather
// than recreated every call, since drawBackground() runs on every small erasure throughout
// the animal zone and repeated heap alloc/free at that frequency would be wasteful.
static void drawSixSevenBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, TFT_BLACK);

    static TFT_eSprite pairSprite(&tft);
    static bool pairSpriteReady = false;
    if (!pairSpriteReady) {
        pairSprite.createSprite(SIX_SEVEN_SPRITE_W, SIX_SEVEN_SPRITE_H);
        pairSprite.setTextDatum(TL_DATUM);
        pairSprite.setPivot(SIX_SEVEN_SPRITE_W / 2, SIX_SEVEN_SPRITE_H / 2);
        pairSpriteReady = true;
    }

    for (int i = 0; i < SIX_SEVEN_COUNT; i++) {
        const SixSeven& s = SIX_SEVENS[i];
        pairSprite.fillSprite(TFT_BLACK);
        pairSprite.setTextColor(s.color6);
        pairSprite.drawString("6", 0, 0, 4);
        pairSprite.setTextColor(s.color7);
        pairSprite.drawString("7", 21, 0, 4);
        tft.setPivot(s.x, s.y);
        pairSprite.pushRotated(s.angle, TFT_BLACK);
    }

    tft.resetViewport();
}

// Fixed cloud layout for the "Clear Sky" theme — pre-set positions rather than re-randomized
// per call, for the same repeated-partial-redraw reason as STARRY_NIGHT_STARS/SIX_SEVENS
// above. Each cloud is drawn as 3-4 overlapping filled ellipses/circles (TFT_eSPI has no
// native cloud primitive) around a common "puffiness" radius `r`.
struct Cloud { int16_t x, y; uint8_t r; };
static constexpr Cloud SKY_CLOUDS[] = {
    {42,  ANIMAL_Y + 8,  8},    // top-left, small — tucked under the header, clear of the rainbow below it
    {126, ANIMAL_Y + 22, 13},   // top-center, larger — above the cat's ears, left of the Advent icon
    {30,  ANIMAL_Y + 160, 10},  // left, beside the cat
    {212, ANIMAL_Y + 98, 9},    // right, between the points text and the "Zz"
    {208, ANIMAL_Y + 190, 12},  // bottom-right
};
static constexpr int SKY_CLOUD_COUNT = sizeof(SKY_CLOUDS) / sizeof(SKY_CLOUDS[0]);

// Concentric rainbow bands (outer -> inner), classic ROYGBIV order, drawn via drawArc()'s
// ring-thickness trick: each band's outer radius equals the previous band's inner radius,
// so the bands sit flush with no gaps or overlaps.
struct RainbowBand { uint16_t color; };
static constexpr RainbowBand SKY_RAINBOW_BANDS[] = {
    {TFT_RED}, {0xFD20 /*orange*/}, {TFT_YELLOW}, {TFT_GREEN}, {0x001F /*blue*/}, {0x781F /*violet*/},
};
static constexpr int SKY_RAINBOW_BAND_COUNT = sizeof(SKY_RAINBOW_BANDS) / sizeof(SKY_RAINBOW_BANDS[0]);
// Placed in the top-left corner of the zone: the badge column claims the top-right
// (BADGE_COL_X=168 onward), and the left "Zz" marks start below it (ANIMAL_Y+67).
// TFT_eSPI's drawArc() angle 0 is at 6 o'clock, sweeping clockwise (90=9 o'clock/left,
// 180=12 o'clock/top, 270=3 o'clock/right) — 90..270 sweeps a half circle through the top,
// i.e. a classic downward-opening arch (∩ shape).
static constexpr int SKY_RAINBOW_CX = 35, SKY_RAINBOW_CY = ANIMAL_Y + 60;  // arc center, top-left of the zone
static constexpr int SKY_RAINBOW_OUTER_R = 32;   // outer radius of the outermost (red) band
static constexpr int SKY_RAINBOW_BAND_THICKNESS = 4;
static constexpr uint32_t SKY_RAINBOW_START_ANGLE = 90, SKY_RAINBOW_END_ANGLE = 270;  // half-circle arch, opening downward

// "Clear Sky" room theme (DIY-90): light blue sky, a scatter of puffy clouds built from
// overlapping filled ellipses/circles, and a small rainbow drawn as concentric drawArc()
// rings. Same setViewport/resetViewport clipping convention as drawStarryNightBackground —
// see that function's comment for why.
static void drawSkyBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, 0x5D9C);  // light blue sky

    for (int i = 0; i < SKY_CLOUD_COUNT; i++) {
        const Cloud& c = SKY_CLOUDS[i];
        tft.fillEllipse(c.x,          c.y,          c.r,           (int)(c.r * 0.6f), TFT_WHITE);
        tft.fillCircle(c.x - c.r,     c.y + 2,      (int)(c.r * 0.65f),                TFT_WHITE);
        tft.fillCircle(c.x + c.r,     c.y + 2,      (int)(c.r * 0.65f),                TFT_WHITE);
        tft.fillCircle(c.x + (c.r/3), c.y - (c.r/2),(int)(c.r * 0.7f),                 TFT_WHITE);
    }

    for (int i = 0; i < SKY_RAINBOW_BAND_COUNT; i++) {
        int outerR = SKY_RAINBOW_OUTER_R - i * SKY_RAINBOW_BAND_THICKNESS;
        int innerR = outerR - SKY_RAINBOW_BAND_THICKNESS;
        tft.drawArc(SKY_RAINBOW_CX, SKY_RAINBOW_CY, outerR, innerR,
                    SKY_RAINBOW_START_ANGLE, SKY_RAINBOW_END_ANGLE,
                    SKY_RAINBOW_BANDS[i].color, 0x5D9C, true);
    }

    tft.resetViewport();
}

// Fixed balloon layout for the theme-week-exclusive (DIY-108) "Birthday" theme — pre-set
// positions/colors rather than re-randomized per call, same repeated-partial-redraw reason as
// SKY_CLOUDS/STARRY_NIGHT_STARS above.
struct Balloon { int16_t x, y; uint16_t color; };
static constexpr Balloon BIRTHDAY_BALLOONS[] = {
    {50,  ANIMAL_Y + 30, C_BOW_MAGENTA},
    {104, ANIMAL_Y + 20, C_BOW_BABY_BLUE},
    {216, ANIMAL_Y + 90, C_BOW_LEMON_YELLOW},
    {28,  ANIMAL_Y + 130, C_BOW_TANGERINE},
};
static constexpr int BIRTHDAY_BALLOON_COUNT = sizeof(BIRTHDAY_BALLOONS) / sizeof(BIRTHDAY_BALLOONS[0]);

// Fixed confetti scatter, same idea as BIRTHDAY_BALLOONS above — a handful of small colored
// squares rather than a full particle system.
struct Confetti { int16_t x, y; uint16_t color; };
static constexpr Confetti BIRTHDAY_CONFETTI[] = {
    {25, ANIMAL_Y + 95, C_BOW_LEMON_YELLOW},  {72, ANIMAL_Y + 15, C_BOW_APPLE_GREEN},
    {40, ANIMAL_Y + 205, C_BOW_MAGENTA},      {150, ANIMAL_Y + 14, C_BOW_TANGERINE},
    {230, ANIMAL_Y + 150, C_BOW_TANGERINE},   {15, ANIMAL_Y + 55, C_BOW_PURPLE},
    {190, ANIMAL_Y + 160, C_BOW_BABY_BLUE},   {235, ANIMAL_Y + 10, C_BOW_APPLE_GREEN},
    {8, ANIMAL_Y + 180, C_BOW_APPLE_GREEN},   {205, ANIMAL_Y + 210, C_BOW_LEMON_YELLOW},
    {132, ANIMAL_Y + 32, C_BOW_PURPLE},       {54, ANIMAL_Y + 165, C_BOW_LEMON_YELLOW},
};
static constexpr int BIRTHDAY_CONFETTI_COUNT = sizeof(BIRTHDAY_CONFETTI) / sizeof(BIRTHDAY_CONFETTI[0]);

// "Birthday" room theme (DIY-108) — pastel backdrop, a scatter of confetti squares, and a
// few floating balloons (ellipse + string). Only ever owned/selectable during an active
// theme week (see isStoreRoomTheme() and applyThemeWeekCosmetics()/
// revertThemeWeekCosmetics()) — this is cyd-clock's first "special theme week" visual, not a
// normal store item. Same setViewport/resetViewport clipping convention as
// drawStarryNightBackground() — see that function's comment for why.
static void drawBirthdayBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, 0xFCF3);  // pale party-pink

    for (int i = 0; i < BIRTHDAY_CONFETTI_COUNT; i++) {
        const Confetti& c = BIRTHDAY_CONFETTI[i];
        tft.fillRect(c.x, c.y, 4, 4, c.color);
    }

    for (int i = 0; i < BIRTHDAY_BALLOON_COUNT; i++) {
        const Balloon& b = BIRTHDAY_BALLOONS[i];
        tft.drawLine(b.x, b.y + 12, b.x, b.y + 26, C_DARK);  // string
        tft.fillEllipse(b.x, b.y, 9, 11, b.color);
        tft.fillTriangle(b.x - 2, b.y + 10, b.x + 2, b.y + 10, b.x, b.y + 13, b.color);  // knot
    }

    tft.resetViewport();
}

// Defined in the Theme weeks section below (it needs flashSaleNow()); declared here so
// drawHauntedNightBackground() can decide whether to add the Oct 31 ghost.
static bool isHalloweenGhostShown();

// Fixed star scatter for Haunted Night, same idea as STARRY_NIGHT_STARS but sparser and dimmer
// so the bats and moon stay the focus.
struct HauntedPoint { int16_t x, y; };
static constexpr HauntedPoint HAUNTED_STARS[] = {
    {95, 52}, {150, 48}, {60, 120}, {176, 72}, {20, 110}, {190, 150}, {222, 196}, {12, 158}, {204, 218},
};
// Bat positions: the first crosses the moon (black on orange, the high-contrast one). The other
// two fly above the cat's ears, left of the badge column.
static constexpr HauntedPoint HAUNTED_BATS[] = {
    {28, ANIMAL_Y + 34}, {76, ANIMAL_Y + 10}, {162, ANIMAL_Y + 10},
};

/**
 * Draws one bat silhouette (about 22x9 px) centered on (x, y): a round body, two swept wing
 * triangles with a scalloped trailing tip each, and two ear points. Always black, so bats are
 * only placed where they contrast (over the moon or the mid-purple sky).
 *
 * @param x Body center x.
 * @param y Body center y.
 */
static void drawBat(int x, int y) {
    tft.fillCircle(x, y, 2, TFT_BLACK);
    tft.fillTriangle(x - 1, y - 1, x - 9, y - 4, x - 7, y + 3, TFT_BLACK);
    tft.fillTriangle(x + 1, y - 1, x + 9, y - 4, x + 7, y + 3, TFT_BLACK);
    tft.fillTriangle(x - 9, y - 4, x - 5, y + 1, x - 11, y + 1, TFT_BLACK);
    tft.fillTriangle(x + 9, y - 4, x + 5, y + 1, x + 11, y + 1, TFT_BLACK);
    tft.fillTriangle(x - 2, y - 2, x - 1, y - 5, x, y - 2, TFT_BLACK);
    tft.fillTriangle(x + 2, y - 2, x + 1, y - 5, x, y - 2, TFT_BLACK);
}

/**
 * "Haunted Night" room theme (theme-week exclusive, COM-379), only owned while the Halloween
 * theme week is applied. It draws a deep purple sky with a few faint stars, a big orange moon
 * top-left (kept off the right-hand medal/points column), three bats and a dark hill along the
 * floor, with a lit jack-o'-lantern in its bottom-left corner. On Oct 31 (or in the admin Preview
 * mode) it also draws a small white ghost on the left, floating above the jack-o'-lantern. That
 * ghost is plain backdrop art, not an animation:
 * checkThemeWeekTransition() forces one full backdrop repaint when it appears or disappears.
 * Uses the same setViewport/resetViewport clipping as drawStarryNightBackground(), so it can
 * draw the whole scene on every small erase and only the requested slice reaches the screen.
 *
 * @param x Left edge of the rect to repaint.
 * @param y Top edge of the rect to repaint (already clamped to the animal zone).
 * @param w Width of the rect.
 * @param h Height of the rect.
 */
static void drawHauntedNightBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, C_HAUNTED_SKY);

    for (const HauntedPoint& s : HAUNTED_STARS) tft.drawPixel(s.x, s.y, C_HAUNTED_STAR);

    // Moon, top-left, with three craters. Kept left of x=47 so the boredom "Zz" marks
    // (drawBoredomZzz(), x 48–70) never print over it.
    tft.fillCircle(26, ANIMAL_Y + 32, 20, C_HAUNTED_MOON);
    tft.fillCircle(19, ANIMAL_Y + 27, 3, C_HAUNTED_CRATER);
    tft.fillCircle(33, ANIMAL_Y + 40, 3, C_HAUNTED_CRATER);
    tft.fillCircle(29, ANIMAL_Y + 22, 2, C_HAUNTED_CRATER);

    for (const HauntedPoint& b : HAUNTED_BATS) drawBat(b.x, b.y);

    // Two overlapping hills along the floor, tall enough for the cat to stand on. Their lower
    // halves fall past the zone and the viewport clips them.
    tft.fillEllipse(60, ANIMAL_Y + 228, 100, 38, C_HAUNTED_HILL);
    tft.fillEllipse(200, ANIMAL_Y + 232, 90, 36, C_HAUNTED_HILL);

    // Jack-o'-lantern, bottom-left on the hill, clear of the name label (x >= 55): stem, ridged
    // body, glowing triangle eyes and a wide mouth with two teeth. Until COM-887 the Play button
    // covered it, so it only showed at night.
    tft.fillRect(28, ANIMAL_Y + 186, 4, 5, C_PUMPKIN_STEM);
    tft.fillEllipse(30, ANIMAL_Y + 201, 15, 11, C_PUMPKIN);
    tft.drawLine(24, ANIMAL_Y + 192, 23, ANIMAL_Y + 210, C_PUMPKIN_RIDGE);
    tft.drawLine(36, ANIMAL_Y + 192, 37, ANIMAL_Y + 210, C_PUMPKIN_RIDGE);
    tft.fillTriangle(21, ANIMAL_Y + 199, 27, ANIMAL_Y + 199, 24, ANIMAL_Y + 194, C_CANDLE_GLOW);
    tft.fillTriangle(33, ANIMAL_Y + 199, 39, ANIMAL_Y + 199, 36, ANIMAL_Y + 194, C_CANDLE_GLOW);
    tft.fillTriangle(20, ANIMAL_Y + 204, 40, ANIMAL_Y + 204, 30, ANIMAL_Y + 210, C_CANDLE_GLOW);
    tft.fillRect(26, ANIMAL_Y + 204, 3, 2, C_PUMPKIN);
    tft.fillRect(32, ANIMAL_Y + 204, 3, 2, C_PUMPKIN);

    if (isHalloweenGhostShown()) {
        // Ghost: round head, a body block and a three-bump hem, with hollow eyes and an "o" mouth.
        // Left side, between the "Zz" marks and the hill: spans x 23–45, y ANIMAL_Y+116..+145.
        const int gx = 34, gy = ANIMAL_Y + 131;
        tft.fillCircle(gx, gy - 4, 11, C_GHOST);
        tft.fillRect(gx - 11, gy - 4, 23, 14, C_GHOST);
        tft.fillCircle(gx - 7, gy + 10, 4, C_GHOST);
        tft.fillCircle(gx, gy + 10, 4, C_GHOST);
        tft.fillCircle(gx + 7, gy + 10, 4, C_GHOST);
        tft.fillEllipse(gx - 4, gy - 5, 2, 3, TFT_BLACK);
        tft.fillEllipse(gx + 4, gy - 5, 2, 3, TFT_BLACK);
        tft.fillCircle(gx, gy + 2, 2, TFT_BLACK);
    }

    tft.resetViewport();
}

// Hogwarts at Night (COM-378) castle towers, left to right. Each is a rect from `top` down to the
// curtain wall at HOGWARTS_WALL_Y, capped by a pointed roof `roofH` tall that overhangs the
// walls by 2px. The two tall towers stand in the floor-level gaps beside the cat's main clear rect
// (x 56–69 and 171–184). Both turrets stay clear of the "Zz" marks (x 48–70 and 188–210), which
// print text over a bgColor box that would show against black.
struct HogwartsTower { uint8_t x, top, w, roofH; };
static constexpr HogwartsTower HOGWARTS_TOWERS[] = {
    {30,  168, 14, 20},  // left turret
    {57,  174, 12, 24},  // left tall tower
    {84,  168, 72, 26},  // great hall, mostly behind the cat
    {92,  146, 12, 26},  // keep towers either side of the hall roof, behind the cat's head
    {136, 146, 12, 26},
    {172, 180, 12, 16},  // right tall tower
    {214, 178, 14, 16},  // right turret
};
static constexpr int HOGWARTS_WALL_Y = ANIMAL_Y + 170;  // top of the curtain wall
static constexpr int HOGWARTS_LAKE_Y = ANIMAL_Y + ANIMAL_H - 27;  // = the name label strip, flat C_HOGWARTS_SKY

// Lit windows, 3x4 px each. The first HOGWARTS_FLICKER_WINDOWS entries are the ones that may
// flicker: they sit only where nothing is ever drawn over the backdrop while the animation runs
// (the tall towers' gaps and the turret tops), because the flicker
// repaints them straight through zoneFillRect() and would otherwise erase whatever was on top.
struct HogwartsWindow { uint8_t x, y; };
static constexpr HogwartsWindow HOGWARTS_WINDOWS[] = {
    {61, 182}, {61, 196}, {61, 220},     // left tall tower
    {176, 188}, {176, 200}, {176, 220},  // right tall tower
    {35, 174}, {219, 180},               // turret tops
    // Static from here on.
    {96, 154}, {140, 154},
    {90, 176}, {102, 176}, {136, 176}, {148, 176}, {90, 192}, {148, 192},
    {14, 220}, {44, 220}, {200, 220}, {226, 220},
};
static constexpr int HOGWARTS_WINDOW_COUNT = sizeof(HOGWARTS_WINDOWS) / sizeof(HOGWARTS_WINDOWS[0]);
static constexpr int HOGWARTS_FLICKER_WINDOWS = 8;
static constexpr int HOGWARTS_WINDOW_W = 3, HOGWARTS_WINDOW_H = 4;
static constexpr uint8_t HOGWARTS_NO_WINDOW = 0xFF;

// Shooting star path: the head starts at (X0, Y0) and moves DX left and DY down per frame, with a
// tail line TAIL_DX right and TAIL_DY up from it. The whole path stays in the open sky top-left
// (x 6–62, y 42–65): above the left "Zz" marks (y>=107), left of the cat's clear rect (x>=70),
// and above the moon.
static constexpr int HOGWARTS_STAR_X0 = 46, HOGWARTS_STAR_Y0 = ANIMAL_Y + 8;
static constexpr int HOGWARTS_STAR_DX = 5, HOGWARTS_STAR_DY = 2;
static constexpr int HOGWARTS_STAR_TAIL_DX = 10, HOGWARTS_STAR_TAIL_DY = 4;
static constexpr int HOGWARTS_STAR_FRAMES = 9;

// Animation state, read by drawHogwartsNightBackground() so every partial redraw of the zone
// agrees with what updateHogwartsNightAnim() last put on screen.
static uint8_t hogwartsDarkWindow = HOGWARTS_NO_WINDOW;  // flicker window currently dark
static int8_t  hogwartsStarFrame  = -1;                  // shooting-star frame, -1 when none in flight

/**
 * "Hogwarts at Night" room theme (legendary, COM-378): a navy sky with stars and a moon, and a
 * black castle silhouette (curtain wall, towers, pointed roofs) with warm lit windows standing on
 * a lake. The lake is the same flat navy as the sky and the theme's bgColor, so the cat's
 * name label reads clearly on it. Uses the same
 * setViewport/resetViewport clipping as drawStarryNightBackground(), so it can draw the whole
 * scene on every small erase and only the requested slice reaches the screen. It also draws the
 * current animation state (a dark window, the shooting star in flight), so the frequent small
 * erases elsewhere in the zone never resurrect or wipe either one.
 *
 * @param x Left edge of the rect to repaint.
 * @param y Top edge of the rect to repaint (already clamped to the animal zone).
 * @param w Width of the rect.
 * @param h Height of the rect.
 */
static void drawHogwartsNightBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, C_HOGWARTS_SKY);

    // Same fixed star field as Starry Night, minus the stars that would land on the lake.
    for (const Star& s : STARRY_NIGHT_STARS) {
        if (s.y >= HOGWARTS_WALL_Y) continue;
        if (s.r == 0) tft.drawPixel(s.x, s.y, TFT_WHITE);
        else          tft.fillCircle(s.x, s.y, s.r, TFT_WHITE);
    }

    // Moon, below the shooting star's path.
    tft.fillCircle(16, ANIMAL_Y + 42, 8, 0xFFDB);
    tft.fillCircle(13, ANIMAL_Y + 39, 2, 0xEF7A);

    tft.fillRect(0, HOGWARTS_WALL_Y, 240, HOGWARTS_LAKE_Y - HOGWARTS_WALL_Y, C_HOGWARTS_CASTLE);
    for (int mx = 0; mx < 240; mx += 8) tft.fillRect(mx, HOGWARTS_WALL_Y - 4, 4, 4, C_HOGWARTS_CASTLE);
    for (const HogwartsTower& t : HOGWARTS_TOWERS) {
        tft.fillRect(t.x, t.top, t.w, HOGWARTS_WALL_Y - t.top, C_HOGWARTS_CASTLE);
        tft.fillTriangle(t.x - 2, t.top, t.x + t.w + 1, t.top, t.x + t.w / 2, t.top - t.roofH, C_HOGWARTS_CASTLE);
    }

    for (int i = 0; i < HOGWARTS_WINDOW_COUNT; i++) {
        if (i == hogwartsDarkWindow) continue;
        tft.fillRect(HOGWARTS_WINDOWS[i].x, HOGWARTS_WINDOWS[i].y, HOGWARTS_WINDOW_W, HOGWARTS_WINDOW_H, C_HOGWARTS_WINDOW);
    }

    // Window reflections on the lake under the two tall towers, outside the name text.
    tft.drawFastHLine(58, HOGWARTS_LAKE_Y + 4, 10, C_HOGWARTS_GLINT);
    tft.drawFastHLine(60, HOGWARTS_LAKE_Y + 9, 6, C_HOGWARTS_GLINT);
    tft.drawFastHLine(173, HOGWARTS_LAKE_Y + 4, 10, C_HOGWARTS_GLINT);
    tft.drawFastHLine(175, HOGWARTS_LAKE_Y + 9, 6, C_HOGWARTS_GLINT);

    if (hogwartsStarFrame >= 0) {
        int hx = HOGWARTS_STAR_X0 - hogwartsStarFrame * HOGWARTS_STAR_DX;
        int hy = HOGWARTS_STAR_Y0 + hogwartsStarFrame * HOGWARTS_STAR_DY;
        tft.drawLine(hx, hy, hx + HOGWARTS_STAR_TAIL_DX, hy - HOGWARTS_STAR_TAIL_DY, C_HOGWARTS_TAIL);
        tft.fillRect(hx, hy, 2, 2, TFT_WHITE);
    }

    tft.resetViewport();
}

/**
 * Advances Hogwarts at Night's two animations, called every awake loop() tick. Every ~6–15 s one
 * of the flicker windows goes dark for 1–3 s, and every 1–3 min a shooting star crosses the
 * top-left sky over HOGWARTS_STAR_FRAMES ticks (about half a second). Each step only updates the
 * state drawHogwartsNightBackground() reads, then repaints the few pixels that changed through
 * zoneFillRect(); both effects stay in spots nothing is drawn over, so nothing else needs a redraw.
 * The state resets while another theme is equipped, and a star in flight is dropped (with one full
 * backdrop repaint) when the sleep-window peek scene starts, which stays static.
 *
 * @param now The loop's millis() reading.
 */
static void updateHogwartsNightAnim(unsigned long now) {
    static unsigned long nextFlickerMs = 0, nextStarMs = 0;
    if (equippedRoomThemeIndex() != ROOM_THEME_IDX_HOGWARTS_NIGHT) {
        hogwartsDarkWindow = HOGWARTS_NO_WINDOW;
        hogwartsStarFrame = -1;
        nextFlickerMs = 0;
        return;
    }
    if (peekingAsleep) {
        if (hogwartsStarFrame >= 0) { hogwartsStarFrame = -1; dirty.animalBg = true; }
        return;
    }
    if (nextFlickerMs == 0) {
        nextFlickerMs = now + random(6000, 15001);
        nextStarMs = now + random(60000, 180001);
    }

    if ((long)(now - nextFlickerMs) >= 0) {
        uint8_t win = hogwartsDarkWindow;
        if (win == HOGWARTS_NO_WINDOW) {
            win = hogwartsDarkWindow = (uint8_t)random(HOGWARTS_FLICKER_WINDOWS);
            nextFlickerMs = now + random(1000, 3001);
        } else {
            hogwartsDarkWindow = HOGWARTS_NO_WINDOW;
            nextFlickerMs = now + random(6000, 15001);
        }
        zoneFillRect(HOGWARTS_WINDOWS[win].x, HOGWARTS_WINDOWS[win].y, HOGWARTS_WINDOW_W, HOGWARTS_WINDOW_H);
    }

    if (hogwartsStarFrame < 0) {
        if ((long)(now - nextStarMs) < 0) return;
        hogwartsStarFrame = 0;
    } else if (++hogwartsStarFrame >= HOGWARTS_STAR_FRAMES) {
        hogwartsStarFrame = -1;
        nextStarMs = now + random(60000, 180001);
    }
    // Repaint the previous frame's streak and the new one in one rect (one frame past the last
    // when the star just ended, which only erases).
    int f = hogwartsStarFrame >= 0 ? hogwartsStarFrame : HOGWARTS_STAR_FRAMES;
    int hx = HOGWARTS_STAR_X0 - f * HOGWARTS_STAR_DX;
    int hy = HOGWARTS_STAR_Y0 + f * HOGWARTS_STAR_DY;
    zoneFillRect(hx, hy - HOGWARTS_STAR_DY - HOGWARTS_STAR_TAIL_DY,
                 HOGWARTS_STAR_DX + HOGWARTS_STAR_TAIL_DX + 2, HOGWARTS_STAR_DY + HOGWARTS_STAR_TAIL_DY + 2);
}

// Haunted Pumpkin Patch (COM-503) layout. The ground (hills, house, lanterns) is black down to
// PUMPKIN_PATCH_MIST_Y, and everything below it is flat C_PUMPKIN_PATCH_SKY behind the cat's name.
// The other text overlays erase their glyph cells with bgColor, so the badge column (x>=168,
// y<=110) and both "Zz" columns (x 48–70, y 107–141 and x 188–210, y 164–178) are left as plain
// sky: the moon and house stay left of x=48, and the hills stay below those marks.
static constexpr int PUMPKIN_PATCH_GROUND_Y = ANIMAL_Y + 175;
static constexpr int PUMPKIN_PATCH_MIST_Y   = ANIMAL_Y + ANIMAL_H - 27;  // = the name label strip
static constexpr int PUMPKIN_PATCH_MOON_X = 22, PUMPKIN_PATCH_MOON_Y = ANIMAL_Y + 68, PUMPKIN_PATCH_MOON_R = 22;

struct PumpkinPatchPoint { uint8_t x, y; };
static constexpr PumpkinPatchPoint PUMPKIN_PATCH_STARS[] = {
    {52, 46}, {64, 72}, {16, 62}, {36, 78}, {176, 158}, {226, 152}, {96, 60}, {144, 52}, {222, 122}, {58, 150},
};
static constexpr uint8_t PUMPKIN_PATCH_FOG_X[] = {14, 62, 104, 140, 177, 226};

// Jack-o'-lanterns along the floor, as an ellipse centre and radii. The first
// PUMPKIN_PATCH_FLICKERS are the small ones whose faces flicker: they sit in the floor-level gaps
// beside the cat's main clear rect (x 55–69 and 170–184), below the side sparkles (y<=171) and above the
// name strip. The flicker redraws their faces straight to the screen, which would draw over
// anything placed on top. The two big corner ones are static.
struct PumpkinPatchLantern { uint8_t x, y, rx, ry; };
static constexpr PumpkinPatchLantern PUMPKIN_PATCH_LANTERNS[] = {
    {62, 230, 7, 6}, {177, 230, 7, 6},
    {30, 224, 13, 10}, {210, 224, 13, 10},
};
static constexpr int PUMPKIN_PATCH_LANTERN_COUNT = sizeof(PUMPKIN_PATCH_LANTERNS) / sizeof(PUMPKIN_PATCH_LANTERNS[0]);
static constexpr int PUMPKIN_PATCH_FLICKERS = 2;
static_assert(PUMPKIN_PATCH_FLICKERS <= 8, "pumpkinDimMask is uint8_t");

// Bat path: the body starts at (X0, Y0), just off the left edge, and moves DX right and DY up per
// frame, across the moon and out through the top of the zone. While it's level with the left
// "Zz" marks (y 107–141) its wingtips stay left of x=48, and by the time it reaches the cat's clear
// rect (x>=70) it's above it (y<86).
static constexpr int PUMPKIN_BAT_X0 = -8, PUMPKIN_BAT_Y0 = ANIMAL_Y + 90;
static constexpr int PUMPKIN_BAT_DX = 5, PUMPKIN_BAT_DY = 6;
static constexpr int PUMPKIN_BAT_FRAMES = 17;
static constexpr unsigned long PUMPKIN_BAT_FRAME_MS = 120;
static constexpr int PUMPKIN_BAT_HALF_W = 11;  // drawBat()'s half-width; its height runs y-5..y+4

// Animation state, read by drawPumpkinPatchBackground() so every partial redraw of the zone
// agrees with what updatePumpkinPatchAnim() last put on screen.
static uint8_t pumpkinDimMask  = 0;   // bit i set: flicker lantern i's face is guttering (dim)
static int8_t  pumpkinBatFrame = -1;  // bat frame, -1 when none in flight

/**
 * The wings-down frame of drawBat()'s bat, for the Pumpkin Patch bat's flap: the same body and
 * ears, with the wings swept down instead of up. Stays inside drawBat()'s box.
 *
 * @param x Body center x.
 * @param y Body center y.
 */
static void drawBatWingsDown(int x, int y) {
    tft.fillCircle(x, y, 2, TFT_BLACK);
    tft.fillTriangle(x - 1, y - 1, x - 9, y + 4, x - 2, y + 3, TFT_BLACK);
    tft.fillTriangle(x + 1, y - 1, x + 9, y + 4, x + 2, y + 3, TFT_BLACK);
    tft.fillTriangle(x - 2, y - 2, x - 1, y - 5, x, y - 2, TFT_BLACK);
    tft.fillTriangle(x + 2, y - 2, x + 1, y - 5, x, y - 2, TFT_BLACK);
}

/**
 * A jack-o'-lantern's face (two triangle eyes and a toothy mouth) in the given color. Every face
 * pixel lands on the pumpkin's own body, and the dim and bright faces cover the same pixels, so
 * updatePumpkinPatchAnim() can switch one by redrawing just this, with no erase.
 *
 * @param l    The lantern.
 * @param face Face color (C_CANDLE_GLOW lit, C_PUMPKIN_FACE_DIM guttering).
 */
static void drawJackOLanternFace(const PumpkinPatchLantern& l, uint16_t face) {
    int rdx = l.rx / 2, e = l.rx >= 10 ? 3 : 2, ey = l.y - 1;
    tft.fillTriangle(l.x - rdx - e, ey, l.x - rdx + e, ey, l.x - rdx, ey - 2 * e, face);
    tft.fillTriangle(l.x + rdx - e, ey, l.x + rdx + e, ey, l.x + rdx, ey - 2 * e, face);
    int my = l.y + (l.ry + 2) / 4, mh = l.ry >= 8 ? 3 : 2, t = mh - 1;
    tft.fillRect(l.x - l.rx / 2, my, 2 * (l.rx / 2) + 1, mh, face);
    tft.fillRect(l.x - l.rx / 3, my, t, t, C_PUMPKIN);
    tft.fillRect(l.x + l.rx / 3 - t + 1, my, t, t, C_PUMPKIN);
}

/**
 * "Haunted Pumpkin Patch" room theme (legendary, COM-503, sold only in October): a purple-black
 * sky with faint stars and a big orange full moon, a crooked haunted house on the left hill in
 * front of the moon, black hills along the floor with low fog, and a row of jack-o'-lanterns.
 * Below the hills the floor is the same flat purple as the sky, behind the cat's name label. Uses the same setViewport/resetViewport clipping as
 * drawStarryNightBackground(), and draws the current animation state (the guttering faces, the
 * bat in flight), so the frequent small erases elsewhere in the zone agree with it.
 *
 * @param x Left edge of the rect to repaint.
 * @param y Top edge of the rect to repaint (already clamped to the animal zone).
 * @param w Width of the rect.
 * @param h Height of the rect.
 */
static void drawPumpkinPatchBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, C_PUMPKIN_PATCH_SKY);

    for (const PumpkinPatchPoint& s : PUMPKIN_PATCH_STARS) tft.drawPixel(s.x, s.y, C_HAUNTED_STAR);

    tft.fillCircle(PUMPKIN_PATCH_MOON_X, PUMPKIN_PATCH_MOON_Y, PUMPKIN_PATCH_MOON_R, C_HAUNTED_MOON);
    tft.fillCircle(14, ANIMAL_Y + 60, 4, C_HAUNTED_CRATER);
    tft.fillCircle(30, ANIMAL_Y + 56, 3, C_HAUNTED_CRATER);
    tft.fillCircle(26, ANIMAL_Y + 74, 2, C_HAUNTED_CRATER);

    // Crooked haunted house on the left hill, silhouetted against the lower half of the moon: a
    // leaning roof and chimney, and a tower with a bent spire.
    tft.fillRect(6, ANIMAL_Y + 98, 24, 30, C_PUMPKIN_PATCH_LAND);
    tft.fillTriangle(3, ANIMAL_Y + 99, 33, ANIMAL_Y + 97, 15, ANIMAL_Y + 76, C_PUMPKIN_PATCH_LAND);
    tft.fillRect(9, ANIMAL_Y + 84, 3, 8, C_PUMPKIN_PATCH_LAND);
    tft.fillRect(10, ANIMAL_Y + 81, 3, 4, C_PUMPKIN_PATCH_LAND);
    tft.fillRect(28, ANIMAL_Y + 88, 9, 40, C_PUMPKIN_PATCH_LAND);
    tft.fillTriangle(26, ANIMAL_Y + 89, 39, ANIMAL_Y + 88, 36, ANIMAL_Y + 72, C_PUMPKIN_PATCH_LAND);
    tft.fillRect(10, ANIMAL_Y + 106, 4, 5, C_CANDLE_GLOW);
    tft.fillRect(21, ANIMAL_Y + 107, 4, 5, C_CANDLE_GLOW);
    tft.fillRect(31, ANIMAL_Y + 96, 3, 4, C_CANDLE_GLOW);

    // Hills, then a solid ground band down to the mist strip. The center hill is behind the cat.
    tft.fillEllipse(22, ANIMAL_Y + 175, 46, 50, C_PUMPKIN_PATCH_LAND);
    tft.fillEllipse(120, ANIMAL_Y + 178, 80, 18, C_PUMPKIN_PATCH_LAND);
    tft.fillEllipse(205, ANIMAL_Y + 172, 50, 18, C_PUMPKIN_PATCH_LAND);
    tft.fillRect(0, PUMPKIN_PATCH_GROUND_Y, 240, PUMPKIN_PATCH_MIST_Y - PUMPKIN_PATCH_GROUND_Y, C_PUMPKIN_PATCH_LAND);
    // The left hill is tall enough to reach below the ground, so cut it off at the mist.
    tft.fillRect(0, PUMPKIN_PATCH_MIST_Y, 240, ANIMAL_Y + ANIMAL_H - PUMPKIN_PATCH_MIST_Y, C_PUMPKIN_PATCH_SKY);

    for (uint8_t fx : PUMPKIN_PATCH_FOG_X) tft.fillEllipse(fx, PUMPKIN_PATCH_MIST_Y - 3, 10, 2, C_PUMPKIN_PATCH_FOG);

    for (int i = 0; i < PUMPKIN_PATCH_LANTERN_COUNT; i++) {
        const PumpkinPatchLantern& l = PUMPKIN_PATCH_LANTERNS[i];
        tft.fillRect(l.x - 1, l.y - l.ry - 3, 3, 4, C_PUMPKIN_STEM);
        tft.fillEllipse(l.x, l.y, l.rx, l.ry, C_PUMPKIN);
        tft.drawFastVLine(l.x - l.rx / 2, l.y - l.ry + 2, 2 * l.ry - 3, C_PUMPKIN_RIDGE);
        tft.drawFastVLine(l.x + l.rx / 2, l.y - l.ry + 2, 2 * l.ry - 3, C_PUMPKIN_RIDGE);
        drawJackOLanternFace(l, (pumpkinDimMask & (1 << i)) ? C_PUMPKIN_FACE_DIM : C_CANDLE_GLOW);
    }

    if (pumpkinBatFrame >= 0) {
        int bx = PUMPKIN_BAT_X0 + pumpkinBatFrame * PUMPKIN_BAT_DX;
        int by = PUMPKIN_BAT_Y0 - pumpkinBatFrame * PUMPKIN_BAT_DY;
        if (pumpkinBatFrame & 1) drawBatWingsDown(bx, by);
        else                     drawBat(bx, by);
    }

    tft.resetViewport();
}

/**
 * Advances Haunted Pumpkin Patch's two animations, called every awake loop() tick. Each small
 * flicker lantern gutters on its own timer, dim for 80–400 ms and then lit for 0.8–4 s, by
 * redrawing just its face. Every 30–60 s a bat flaps up across the moon and out through the top
 * of the zone, one frame per PUMPKIN_BAT_FRAME_MS (about 2 s in all); the first one comes
 * 10–30 s after the theme is equipped or the peek scene ends. Both stay in spots
 * nothing is drawn over, so nothing else needs a redraw. The state resets while another theme is
 * equipped, and the sleep-window peek scene, which stays static, drops a bat in flight and
 * relights every face (with one full backdrop repaint).
 *
 * @param now The loop's millis() reading.
 */
static void updatePumpkinPatchAnim(unsigned long now) {
    static unsigned long nextFlickerMs[PUMPKIN_PATCH_FLICKERS] = {};
    static unsigned long nextBatMs = 0, nextBatFrameMs = 0;
    static bool started = false;
    if (equippedRoomThemeIndex() != ROOM_THEME_IDX_PUMPKIN_PATCH) {
        pumpkinDimMask = 0;
        pumpkinBatFrame = -1;
        started = false;
        return;
    }
    if (peekingAsleep) {
        if (pumpkinBatFrame >= 0 || pumpkinDimMask != 0) {
            pumpkinBatFrame = -1;
            pumpkinDimMask = 0;
            dirty.animalBg = true;
        }
        started = false;
        return;
    }
    if (!started) {
        started = true;
        for (unsigned long& t : nextFlickerMs) t = now + random(800, 4001);
        nextBatMs = now + random(10000, 30001);  // first bat soon after equipping or waking
    }

    for (int i = 0; i < PUMPKIN_PATCH_FLICKERS; i++) {
        if ((long)(now - nextFlickerMs[i]) < 0) continue;
        pumpkinDimMask ^= (1 << i);
        bool dim = pumpkinDimMask & (1 << i);
        nextFlickerMs[i] = now + (dim ? random(80, 401) : random(800, 4001));
        drawJackOLanternFace(PUMPKIN_PATCH_LANTERNS[i], dim ? C_PUMPKIN_FACE_DIM : C_CANDLE_GLOW);
    }

    if (pumpkinBatFrame < 0) {
        if ((long)(now - nextBatMs) < 0) return;
        pumpkinBatFrame = 0;
    } else {
        if ((long)(now - nextBatFrameMs) < 0) return;
        if (++pumpkinBatFrame >= PUMPKIN_BAT_FRAMES) {
            pumpkinBatFrame = -1;
            nextBatMs = now + random(30000, 60001);
        }
    }
    nextBatFrameMs = now + PUMPKIN_BAT_FRAME_MS;
    // Repaint the previous frame's bat and the new one in one rect (one frame past the last when
    // the bat just left, which only erases). The previous bat sat DX left and DY lower.
    int f = pumpkinBatFrame >= 0 ? pumpkinBatFrame : PUMPKIN_BAT_FRAMES;
    int bx = PUMPKIN_BAT_X0 + f * PUMPKIN_BAT_DX;
    int by = PUMPKIN_BAT_Y0 - f * PUMPKIN_BAT_DY;
    int x0 = bx - PUMPKIN_BAT_DX - PUMPKIN_BAT_HALF_W, x1 = bx + PUMPKIN_BAT_HALF_W;
    if (x0 < 0) x0 = 0;
    if (x1 >= x0) zoneFillRect(x0, by - 5, x1 - x0 + 1, PUMPKIN_BAT_DY + 10);
}

// Defined in the Theme weeks section below (it needs flashSaleNow()); declared here so
// drawChristmasTreeScene() can decide whether to add the Dec 25 presents.
static bool isChristmasPresentsShown();

// Christmas Night (COM-636) tree, centred at x=CHRISTMAS_TREE_X in the left column. Three stacked
// tiers, each {apex dy, base dy, base half-width}. Every dy of the tree and what hangs on it or
// stands under it is from CHRISTMAS_TREE_Y. The tree stays at x<=46, left of the boredom "Zz"
// column (x 48–70, y ANIMAL_Y+67..+101), and of the sparkles and stuffies beside the cat.
static constexpr int CHRISTMAS_TREE_X = 26, CHRISTMAS_TREE_Y = ANIMAL_Y + 100;
struct ChristmasTier { int8_t apexDy, baseDy, halfW; };
static constexpr ChristmasTier CHRISTMAS_TREE_TIERS[] = {
    {12, 40, 12}, {26, 60, 16}, {42, 82, 20},
};
// Light bulbs on the tree: x, dy from CHRISTMAS_TREE_Y. Colors cycle through CHRISTMAS_BULB_COLORS.
struct ChristmasPoint { int16_t x, dy; };
static constexpr ChristmasPoint CHRISTMAS_TREE_BULBS[] = {
    {23, 30}, {30, 36}, {18, 48}, {29, 44}, {35, 55}, {13, 70}, {24, 63}, {37, 73}, {28, 78},
};
static constexpr uint16_t CHRISTMAS_BULB_COLORS[] = {TFT_RED, C_XMAS_GOLD, C_XMAS_BULB_BLUE, TFT_WHITE};
// Where each Advent calendar ornament hangs (COM-655): its centre as x, dy from CHRISTMAS_TREE_Y, indexed
// by ornament (advent::ORNAMENT_COUNT). Each is 7×7 px with every drawn pixel inside the tiers
// (checked by rasterising them against CHRISTMAS_TREE_TIERS), at least a pixel clear of every
// CHRISTMAS_TREE_BULBS bulb and the star, left of the "Zz" column (x <= 46) and above the Dec 25
// presents (bottoms at dy <= +79).
static constexpr ChristmasPoint ADVENT_TREE_ORNAMENTS[] = {
    {27, 24}, {22, 42}, {24, 52}, {33, 64}, {19, 60}, {19, 76},
};
static_assert(sizeof(ADVENT_TREE_ORNAMENTS) / sizeof(ADVENT_TREE_ORNAMENTS[0]) == advent::ORNAMENT_COUNT,
              "one tree spot per Advent ornament");
// Defined in the Advent calendar section (it needs flashSaleNow()).
static bool ownsAdventCalendar();

// Whether Advent ornament `k` hangs on the trees: its door was opened on this year's calendar.
static bool isAdventOrnamentHung(int k) {
    return ownsAdventCalendar() && advent::isOpened(configMgr.config().adventOpened, advent::ornamentDoor(k));
}

// A tree's stacked tiers, centred at x=tx with their dy values from topY, each with its right half
// shaded. Shared by Christmas Night's tree (plain or frosted) and Cozy Fireplace's mantel tree.
template <size_t N>
static void drawTreeTiers(int tx, int topY, const ChristmasTier (&tiers)[N],
                          uint16_t lit = C_XMAS_TREE, uint16_t shaded = C_XMAS_TREE_DARK) {
    for (const ChristmasTier& t : tiers) {
        int ay = topY + t.apexDy, by = topY + t.baseDy;
        tft.fillTriangle(tx, ay, tx - t.halfW, by, tx + t.halfW, by, lit);
        tft.fillTriangle(tx, ay, tx, by, tx + t.halfW, by, shaded);
    }
}

// Snow on the Frosted Christmas Tree (COM-945), one entry per CHRISTMAS_TREE_TIERS tier: the first dy
// with snow on its left and right slopes, and a run of left-slope rows to skip. The starts and gaps
// keep the snow a pixel clear of every CHRISTMAS_TREE_BULBS bulb and of all the ADVENT_TREE_ORNAMENTS
// except the red ball and the bell, which hang over a branch's edge and are drawn on top of it.
struct TreeSnow { int8_t leftDy, rightDy, gapFrom, gapTo; };
static constexpr TreeSnow FROSTED_TREE_SNOW[] = {{17, 17, 0, 0}, {42, 42, 46, 50}, {65, 67, 68, 72}};
static_assert(sizeof(FROSTED_TREE_SNOW) / sizeof(FROSTED_TREE_SNOW[0]) ==
              sizeof(CHRISTMAS_TREE_TIERS) / sizeof(CHRISTMAS_TREE_TIERS[0]), "one snow entry per tree tier");
// Loose flecks of snow among the needles, clear of the same bulbs and ornaments.
static constexpr ChristmasPoint FROSTED_TREE_FLECKS[] = {
    {26, 34}, {31, 48}, {17, 54}, {30, 57}, {26, 66}, {31, 72}, {12, 78}, {25, 79}, {38, 79}, {33, 77},
};

// Lays snow along the full-size tree's branches, gathering on their tips. Drawn after the tiers and
// before the bulbs, star and ornaments, so it can't hide them. Stays at x <= 46 like the tree.
static void drawTreeSnow() {
    const int tx = CHRISTMAS_TREE_X;
    const TreeSnow* snow = FROSTED_TREE_SNOW;
    for (const ChristmasTier& t : CHRISTMAS_TREE_TIERS) {
        for (int dy = snow->leftDy; dy <= t.baseDy; dy++) {
            int y = CHRISTMAS_TREE_Y + dy;
            int e = t.halfW * (dy - t.apexDy) / (t.baseDy - t.apexDy);  // the slope's distance from tx
            int up = t.baseDy - dy;
            int w = up < 4 ? 5 - up % 2 : 2;  // ragged clumps on the tips
            if (dy < snow->gapFrom || dy > snow->gapTo) tft.drawFastHLine(tx - e, y, w, C_XMAS_SNOW);
            if (dy >= snow->rightDy) {
                tft.drawFastHLine(tx + e - w + 1, y, w - 1, C_XMAS_SNOW);
                tft.drawPixel(tx + e, y, C_XMAS_SNOW_SHADE);
            }
        }
        // The clumps sag a pixel below the tips.
        tft.drawFastHLine(tx - t.halfW + 1, CHRISTMAS_TREE_Y + t.baseDy + 1, 3, C_XMAS_SNOW);
        tft.drawFastHLine(tx + t.halfW - 3, CHRISTMAS_TREE_Y + t.baseDy + 1, 3, C_XMAS_SNOW_SHADE);
        snow++;
    }
    for (const ChristmasPoint& f : FROSTED_TREE_FLECKS) tft.drawPixel(f.x, CHRISTMAS_TREE_Y + f.dy, TFT_WHITE);
}

// Snowflakes: x, dy from ANIMAL_Y, and whether it's a big 5x5 one (else a 3x3 one). Placed only in
// sky nothing prints text over: clear of both "Zz" boxes (left x 48–70 y +67..+101, right x
// 188–210 y +124..+138), the badge column (x>=168, y +0..+70) and the snowy ground (y>=+186).
struct ChristmasFlake { int16_t x, dy; bool big; };
static constexpr ChristmasFlake CHRISTMAS_FLAKES[] = {
    {10, 34, true}, {36, 50, false}, {8, 68, false}, {40, 84, true}, {60, 54, false}, {58, 116, true},
    {62, 152, false}, {96, 34, false}, {130, 28, true}, {156, 40, false}, {180, 86, true}, {226, 82, false},
    {202, 108, false}, {230, 122, true}, {178, 148, false}, {222, 156, false}, {200, 168, true},
};

/**
 * The scene behind both full-size Christmas tree room themes: "Christmas Night" (theme-week
 * exclusive, COM-636), only owned while the Christmas theme week is applied, and the "Frosted
 * Christmas Tree" (COM-945), sold in December and kept all year. It draws a navy night sky with static snowflakes, a string of coloured
 * lights hanging across the top, and a lit tree with a gold star standing on snowy ground in the
 * left column. On Dec 25 (or in the admin Preview mode) presents sit at the foot of the tree; like
 * Halloween's ghost they're plain backdrop art, and checkThemeWeekTransition() repaints the
 * backdrop once when they appear or disappear. Uses the same setViewport/resetViewport clipping
 * as drawStarryNightBackground(), so it can draw the whole scene on every small erase.
 *
 * @param x Left edge of the rect to repaint.
 * @param y Top edge of the rect to repaint (already clamped to the animal zone).
 * @param w Width of the rect.
 * @param h Height of the rect.
 * @param frosted Whether the tree has frosted blue-green needles and snow on its branches.
 */
static void drawChristmasTreeScene(int x, int y, int w, int h, bool frosted) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, C_XMAS_SKY);

    for (const ChristmasFlake& f : CHRISTMAS_FLAKES) {
        int fy = ANIMAL_Y + f.dy, r = f.big ? 2 : 1;
        tft.drawFastHLine(f.x - r, fy, 2 * r + 1, TFT_WHITE);
        tft.drawFastVLine(f.x, fy - r, 2 * r + 1, TFT_WHITE);
    }

    // String of lights sagging from x=4 to x=157 (well left of the badge column at x>=168), with a bulb
    // hanging under each joint.
    {
        const int x0 = 4, x1 = 157, step = 9, sag = 10;
        const int mid = (x0 + x1) / 2, half = (x1 - x0) / 2;
        int px = x0, py = ANIMAL_Y + 2, n = 0;
        for (int lx = x0 + step; lx <= x1; lx += step) {
            int d = lx - mid;
            int ly = ANIMAL_Y + 2 + sag - sag * d * d / (half * half);
            tft.drawLine(px, py, lx, ly, C_XMAS_WIRE);
            tft.fillCircle(lx, ly + 3, 2, CHRISTMAS_BULB_COLORS[n++ % 4]);
            px = lx;
            py = ly;
        }
    }

    // Snowy ground. Dusk blue rather than white, so a white cat's feet and the name label still
    // show against it.
    tft.fillEllipse(50, ANIMAL_Y + 224, 110, 36, C_XMAS_DRIFT);
    tft.fillEllipse(190, ANIMAL_Y + 226, 100, 34, C_XMAS_DRIFT);
    // A brighter mound at the foot of the tree.
    tft.fillEllipse(CHRISTMAS_TREE_X, CHRISTMAS_TREE_Y + 92, 26, 4, C_XMAS_SNOW);

    // Tree: trunk, then each tier with its right half shaded, then the bulbs and the star.
    const int tx = CHRISTMAS_TREE_X;
    tft.fillRect(tx - 3, CHRISTMAS_TREE_Y + 82, 7, 9, C_XMAS_TRUNK);
    if (frosted) {
        drawTreeTiers(tx, CHRISTMAS_TREE_Y, CHRISTMAS_TREE_TIERS, C_XMAS_FROST, C_XMAS_FROST_DARK);
        drawTreeSnow();
    } else {
        drawTreeTiers(tx, CHRISTMAS_TREE_Y, CHRISTMAS_TREE_TIERS);
    }
    int n = 0;
    for (const ChristmasPoint& b : CHRISTMAS_TREE_BULBS) {
        tft.fillCircle(b.x, CHRISTMAS_TREE_Y + b.dy, 1, CHRISTMAS_BULB_COLORS[n++ % 4]);
    }
    tft.fillTriangle(tx, CHRISTMAS_TREE_Y + 4, tx - 5, CHRISTMAS_TREE_Y + 13, tx + 5, CHRISTMAS_TREE_Y + 13, C_XMAS_GOLD);
    tft.fillTriangle(tx, CHRISTMAS_TREE_Y + 16, tx - 5, CHRISTMAS_TREE_Y + 7, tx + 5, CHRISTMAS_TREE_Y + 7, C_XMAS_GOLD);

    // Advent calendar ornaments (COM-655), one per ornament door opened this year. Opening one
    // happens on the calendar's own screen, whose close repaints the whole backdrop.
    for (int k = 0; k < advent::ORNAMENT_COUNT; k++) {
        if (!isAdventOrnamentHung(k)) continue;
        drawAdventOrnament(tft, k, ADVENT_TREE_ORNAMENTS[k].x, CHRISTMAS_TREE_Y + ADVENT_TREE_ORNAMENTS[k].dy, 1);
    }

    if (isChristmasPresentsShown()) {
        // Three presents at the foot of the tree, bottoms at CHRISTMAS_TREE_Y+93.
        tft.fillRect(4, CHRISTMAS_TREE_Y + 82, 13, 11, C_SANTA_RED);           // red box, gold ribbon
        tft.fillRect(9, CHRISTMAS_TREE_Y + 82, 3, 11, C_XMAS_GOLD);
        tft.fillRect(4, CHRISTMAS_TREE_Y + 86, 13, 2, C_XMAS_GOLD);
        tft.fillCircle(8, CHRISTMAS_TREE_Y + 80, 2, C_XMAS_GOLD);
        tft.fillCircle(13, CHRISTMAS_TREE_Y + 80, 2, C_XMAS_GOLD);
        tft.fillRect(33, CHRISTMAS_TREE_Y + 80, 14, 13, C_XMAS_BULB_BLUE);     // blue box, white ribbon
        tft.fillRect(39, CHRISTMAS_TREE_Y + 80, 3, 13, TFT_WHITE);
        tft.fillRect(33, CHRISTMAS_TREE_Y + 85, 14, 2, TFT_WHITE);
        tft.fillCircle(38, CHRISTMAS_TREE_Y + 78, 2, TFT_WHITE);
        tft.fillCircle(43, CHRISTMAS_TREE_Y + 78, 2, TFT_WHITE);
        tft.fillRect(18, CHRISTMAS_TREE_Y + 86, 12, 7, C_XMAS_GOLD);           // small gold box, red ribbon
        tft.fillRect(23, CHRISTMAS_TREE_Y + 86, 2, 7, C_SANTA_RED);
    }

    tft.resetViewport();
}

static void drawChristmasNightBackground(int x, int y, int w, int h) { drawChristmasTreeScene(x, y, w, h, false); }
static void drawFrostedTreeBackground(int x, int y, int w, int h) { drawChristmasTreeScene(x, y, w, h, true); }

// Cozy Fireplace (COM-637) layout. The fireplace stands on the floor in the left column (x 0–46),
// with a snowy window above it: left of the boredom "Zz" column (x 48–70) and of the cat's clear
// rect, sparkles and stuffies (x >= 55), so nothing is ever drawn over it. The garland sags across
// the top between x 10 and 160, left of the badge column (x >= 168). The rest of the wall is flat
// bgColor, which the badge and "Zz" text erase their cells to.
//
// While isMantelTreeShown() (COM-883) the mantel sits lower and the window higher (COM-944), to fit a
// tree on the mantel in place of the wreath. The bricks and stockings hang from the mantel and
// move with it; the firebox doesn't, so the stocking toes then overlap its flicker rect slightly.
// That's safe only because updateCozyFireplaceAnim() repaints the whole scene clipped to that rect.
static constexpr int FIREPLACE_Y       = ANIMAL_Y + 86;       // the *_DY values below are from here
static constexpr int FIREPLACE_FLOOR_Y = FIREPLACE_Y + 95;   // the hearth's bottom edge
static constexpr int FIREPLACE_MANTEL_DY = 36, FIREPLACE_MANTEL_TREE_DY = 44;
// The window's top edge, from ANIMAL_Y. With the tree up it's as high as the garland allows.
static constexpr int FIREPLACE_WINDOW_DY = 26, FIREPLACE_WINDOW_TREE_DY = 18;
static constexpr int FIREPLACE_BRICK_X = 3, FIREPLACE_BRICK_W = 41;
static constexpr int FIREBOX_X = 12, FIREBOX_W = 23;                       // x 12–34
static constexpr int FIREBOX_DY = 60, FIREBOX_H = 32;                      // +60..+91, plus an arch above
static constexpr int FIREPLACE_HEARTH_DY = 92;                              // +92..+94
// The mantel tree (COM-883), drawn only by Cozy Fireplace; Christmas Night keeps its own
// full-size CHRISTMAS_TREE_*. MANTEL_TREE_SPOTS has one spot per Advent ornament, in rows of 1, 2
// and 3 that don't touch each other or the star: a small light until that ornament is opened.
// The tree fills its space (COM-944): x 0–46, with its star (tip at -19) just under the raised
// window's sill (-24). Every ornament has at least 2 px of green around it, and the bottom row is
// clear of the Dec 25 presents, which cover only the tree's lowest tips.
static constexpr int MANTEL_TREE_X = FIREBOX_X + FIREBOX_W / 2;
static constexpr ChristmasTier MANTEL_TREE_TIERS[] = {
    {-15, 7, 14}, {-2, 24, 19}, {12, 40, 23},
};
static constexpr ChristmasPoint MANTEL_TREE_SPOTS[] = {
    {23, 1}, {17, 17}, {29, 17}, {13, 34}, {23, 34}, {33, 34},
};
static_assert(sizeof(MANTEL_TREE_SPOTS) / sizeof(MANTEL_TREE_SPOTS[0]) == advent::ORNAMENT_COUNT,
              "one mantel tree spot per Advent ornament");
// Defined in the Theme weeks section below (it needs the local date).
static bool isMantelTreeShown();
// Each flame frame: the three flames' tip heights above the logs and the middle flame's lean.
struct FlameFrame { int8_t left, mid, right, lean; };
static constexpr FlameFrame FIREPLACE_FLAMES[] = {
    {12, 18, 10, 0}, {9, 21, 13, -2}, {14, 16, 8, 2},
};
static constexpr int FIREPLACE_FLAME_FRAMES = sizeof(FIREPLACE_FLAMES) / sizeof(FIREPLACE_FLAMES[0]);
// The flame frame shown, read by drawCozyFireplaceBackground() so every partial redraw of the
// zone agrees with what updateCozyFireplaceAnim() last put on screen.
static int8_t fireplaceFlameFrame = 0;

// One flame: an orange outer triangle, a yellow middle and a pale core, base on the logs.
static void drawFlame(int x, int baseY, int halfW, int height, int lean) {
    tft.fillTriangle(x - halfW, baseY, x + halfW, baseY, x + lean, baseY - height, C_PUMPKIN);
    tft.fillTriangle(x - halfW + 2, baseY, x + halfW - 2, baseY, x + lean, baseY - height * 2 / 3, C_CANDLE_GLOW);
    tft.fillTriangle(x - 1, baseY, x + 1, baseY, x + lean / 2, baseY - height / 3, C_FIRE_CORE);
}

// The firebox's dark arch, the fire in flame frame `frame` and the logs in front of it. Called
// by drawCozyFireplaceBackground(), inside its viewport.
static void drawFirebox(int frame) {
    const int fy = FIREPLACE_Y + FIREBOX_DY, cx = FIREBOX_X + FIREBOX_W / 2;
    tft.fillEllipse(cx, fy, FIREBOX_W / 2, 6, C_FIREPLACE_HEARTH);
    tft.fillRect(FIREBOX_X, fy, FIREBOX_W, FIREBOX_H, C_FIREPLACE_HEARTH);
    const FlameFrame& f = FIREPLACE_FLAMES[frame];
    const int logY = FIREPLACE_Y + FIREPLACE_HEARTH_DY - 5;
    drawFlame(cx - 6, logY, 4, f.left, 0);
    drawFlame(cx + 6, logY, 4, f.right, 0);
    drawFlame(cx, logY, 5, f.mid, f.lean);
    tft.fillRoundRect(FIREBOX_X + 2, logY, FIREBOX_W - 4, 4, 2, C_XMAS_TRUNK);  // logs
    tft.fillCircle(FIREBOX_X + 3, logY + 2, 2, C_FIREPLACE_WOOD);
    tft.fillCircle(FIREBOX_X + FIREBOX_W - 4, logY + 2, 2, C_FIREPLACE_WOOD);
}

// A Christmas stocking hanging at x from the mantel at FIREPLACE_Y+mantelDy, toe pointing toward
// `toe` (+1 right, -1 left).
static void drawStocking(int x, int toe, int mantelDy) {
    const int top = FIREPLACE_Y + mantelDy + 5;
    tft.fillRect(x, top + 2, 6, 9, C_SANTA_RED);
    tft.fillEllipse(x + 3 + toe * 2, top + 11, 4, 2, C_SANTA_RED);
    tft.fillRect(x - 1, top, 8, 3, TFT_WHITE);  // cuff
}

// The wreath above the mantel, with a red bow at the bottom.
static void drawMantelWreath() {
    const int wx = MANTEL_TREE_X, wy = FIREPLACE_Y + 21;
    tft.fillCircle(wx, wy, 10, C_XMAS_TREE);
    tft.fillCircle(wx, wy, 5, C_FIREPLACE_WALL);
    tft.fillCircle(wx - 6, wy - 6, 1, C_SANTA_RED);
    tft.fillCircle(wx + 7, wy - 3, 1, C_SANTA_RED);
    tft.fillCircle(wx - 7, wy + 3, 1, C_SANTA_RED);
    tft.fillTriangle(wx, wy + 9, wx - 5, wy + 6, wx - 5, wy + 12, C_SANTA_RED);
    tft.fillTriangle(wx, wy + 9, wx + 5, wy + 6, wx + 5, wy + 12, C_SANTA_RED);
}

// The tree standing on the lowered mantel (COM-883): lights, the Advent ornaments opened so
// far, and a present on each side on Dec 25. Stays at x <= 46, left of the "Zz" column.
static void drawMantelTree() {
    const int tx = MANTEL_TREE_X, shelfY = FIREPLACE_Y + FIREPLACE_MANTEL_TREE_DY;
    tft.fillRect(tx - 3, shelfY - 4, 7, 4, C_XMAS_GOLD);  // pot
    drawTreeTiers(tx, FIREPLACE_Y, MANTEL_TREE_TIERS);
    tft.fillTriangle(tx, FIREPLACE_Y - 19, tx - 4, FIREPLACE_Y - 13, tx + 4, FIREPLACE_Y - 13, C_XMAS_GOLD);  // star
    tft.fillTriangle(tx, FIREPLACE_Y - 11, tx - 4, FIREPLACE_Y - 17, tx + 4, FIREPLACE_Y - 17, C_XMAS_GOLD);
    for (int k = 0; k < advent::ORNAMENT_COUNT; k++) {
        const int x = MANTEL_TREE_SPOTS[k].x, y = FIREPLACE_Y + MANTEL_TREE_SPOTS[k].dy;
        if (isAdventOrnamentHung(k)) drawAdventOrnament(tft, k, x, y, 1);
        else tft.fillCircle(x, y, 1, CHRISTMAS_BULB_COLORS[k % 4]);
    }
    if (!isChristmasPresentsShown()) return;
    for (int side = 0; side < 2; side++) {
        const int x = side ? 40 : 0, y = shelfY - 7;
        const uint16_t ribbon = side ? TFT_WHITE : C_XMAS_GOLD;
        tft.fillRect(x, y, 7, 7, side ? C_XMAS_BULB_BLUE : C_SANTA_RED);
        tft.drawFastVLine(x + 3, y, 7, ribbon);
        tft.drawFastHLine(x, y + 2, 7, ribbon);
        tft.drawPixel(x + 2, y - 1, ribbon);  // bow
        tft.drawPixel(x + 4, y - 1, ribbon);
    }
}

// The window above the fireplace, its top edge at ANIMAL_Y+windowDy: snow falling against a night
// sky, and some on the sill.
static void drawSnowyWindow(int windowDy) {
    const int x = 5, y = ANIMAL_Y + windowDy, w = 38, h = 42;
    static constexpr uint8_t FLAKES[][2] = {{8, 8}, {14, 15}, {27, 7}, {30, 15}, {9, 25}, {25, 27}, {14, 31}, {31, 30}};
    tft.fillRect(x, y, w, h, C_XMAS_TRUNK);                        // frame
    tft.fillRect(x + 3, y + 3, w - 6, h - 6, C_XMAS_SKY);
    for (const auto& f : FLAKES) tft.fillRect(x + f[0], y + f[1], 2, 2, TFT_WHITE);
    tft.fillRect(x + 3, y + h - 7, w - 6, 4, C_XMAS_SNOW);
    tft.fillRect(x + w / 2 - 1, y, 2, h, C_XMAS_TRUNK);            // glazing bars
    tft.fillRect(x, y + h / 2 - 1, w, 2, C_XMAS_TRUNK);
    tft.fillRect(x - 2, y + h, w + 4, 3, C_XMAS_TRUNK);            // sill
}

/**
 * "Cozy Fireplace" room theme (December-only legendary, COM-637): a warm red wall with a brick
 * fireplace standing on a wooden floor in the left column, its fire flickering (see
 * updateCozyFireplaceAnim()), two stockings on the mantel, a wreath and a snowy window above it
 * and a garland with berries sagging across the top of the zone. In December a tree with the opened
 * Advent ornaments takes the wreath's place (COM-883, see isMantelTreeShown()) and the window sits
 * higher. See the FIREPLACE_* layout comment for why everything sits where it does. Uses the same
 * setViewport/resetViewport clipping as drawStarryNightBackground(), so it can draw the whole scene
 * on every small erase.
 *
 * @param x Left edge of the rect to repaint.
 * @param y Top edge of the rect to repaint (already clamped to the animal zone).
 * @param w Width of the rect.
 * @param h Height of the rect.
 */
static void drawCozyFireplaceBackground(int x, int y, int w, int h) {
    tft.setViewport(x, y, w, h, false);
    tft.fillRect(x, y, w, h, C_FIREPLACE_WALL);

    // Floorboards with staggered joints, and the skirting board along the wall.
    tft.fillRect(0, FIREPLACE_FLOOR_Y, 240, ANIMAL_Y + ANIMAL_H - FIREPLACE_FLOOR_Y, C_FIREPLACE_FLOOR);
    for (int row = 0; FIREPLACE_FLOOR_Y + row * 11 < ANIMAL_Y + ANIMAL_H; row++) {
        int ry = FIREPLACE_FLOOR_Y + row * 11;
        tft.drawFastHLine(0, ry, 240, C_FIREPLACE_FLOOR_GAP);
        for (int jx = 20 + (row * 37) % 80; jx < 240; jx += 80) tft.drawFastVLine(jx, ry, 11, C_FIREPLACE_FLOOR_GAP);
    }
    tft.fillRect(0, FIREPLACE_FLOOR_Y - 5, 240, 5, C_XMAS_TRUNK);

    const bool tree = isMantelTreeShown();
    drawSnowyWindow(tree ? FIREPLACE_WINDOW_TREE_DY : FIREPLACE_WINDOW_DY);

    // Garland: a thick green swag from x=10 to x=160 with red berries at every other joint.
    {
        const int x0 = 10, x1 = 160, step = 10, sag = 12;
        const int mid = (x0 + x1) / 2, half = (x1 - x0) / 2;
        int px = x0, py = ANIMAL_Y + 3, n = 0;
        for (int lx = x0 + step; lx <= x1; lx += step) {
            int d = lx - mid;
            int ly = ANIMAL_Y + 3 + sag - sag * d * d / (half * half);
            drawThickLine(px, py, lx, ly, 2, C_XMAS_TREE);
            if (n++ % 2 == 0) tft.fillCircle(px, py + 2, 2, C_SANTA_RED);
            px = lx;
            py = ly;
        }
    }

    const int mantelDy = tree ? FIREPLACE_MANTEL_TREE_DY : FIREPLACE_MANTEL_DY;
    if (tree) drawMantelTree();
    else drawMantelWreath();

    // Brick chimney breast with staggered mortar joints, then the mantel shelf and the hearth.
    const int by = FIREPLACE_Y + mantelDy + 6, brickH = FIREPLACE_HEARTH_DY - mantelDy - 6;
    tft.fillRect(FIREPLACE_BRICK_X, by, FIREPLACE_BRICK_W, brickH, C_FIREPLACE_BRICK);
    for (int row = 0; row * 6 < brickH; row++) {
        int ry = by + row * 6;
        tft.drawFastHLine(FIREPLACE_BRICK_X, ry, FIREPLACE_BRICK_W, C_FIREPLACE_MORTAR);
        for (int jx = FIREPLACE_BRICK_X + (row % 2 ? 4 : 10); jx < FIREPLACE_BRICK_X + FIREPLACE_BRICK_W; jx += 12) {
            tft.drawFastVLine(jx, ry, 6, C_FIREPLACE_MORTAR);
        }
    }
    tft.fillRect(0, FIREPLACE_Y + mantelDy, 47, 5, C_XMAS_TRUNK);
    tft.drawFastHLine(0, FIREPLACE_Y + mantelDy + 5, 47, C_FIREPLACE_WOOD);
    tft.fillRect(0, FIREPLACE_Y + FIREPLACE_HEARTH_DY, 47, 3, C_XMAS_TRUNK);

    drawFirebox(fireplaceFlameFrame);
    drawStocking(5, 1, mantelDy);
    drawStocking(36, -1, mantelDy);

    tft.resetViewport();
}

/**
 * Flickers Cozy Fireplace's fire, called every awake loop() tick: every 120–300 ms it switches to
 * another FIREPLACE_FLAMES frame and repaints just the firebox's slice of the backdrop, where
 * nothing outside the backdrop is ever drawn (see the FIREPLACE_* layout comment). The sleep-window peek scene stays static (the
 * fire holds its current frame), and the state resets while another theme is equipped.
 *
 * @param now The loop's millis() reading.
 */
static void updateCozyFireplaceAnim(unsigned long now) {
    static unsigned long nextFrameMs = 0;
    if (equippedRoomThemeIndex() != ROOM_THEME_IDX_COZY_FIREPLACE) {
        fireplaceFlameFrame = 0;
        return;
    }
    if (peekingAsleep) return;  // hold whichever frame is showing
    if ((long)(now - nextFrameMs) < 0) return;
    nextFrameMs = now + random(120, 301);
    fireplaceFlameFrame = (fireplaceFlameFrame + 1 + random(0, FIREPLACE_FLAME_FRAMES - 1)) % FIREPLACE_FLAME_FRAMES;
    zoneFillRect(FIREBOX_X, FIREPLACE_Y + FIREBOX_DY - 6, FIREBOX_W, FIREBOX_H + 6);
}

// Perceived luminance of an RGB565 color, used below to pick a contrasting tape color —
// standard ITU-R BT.601 weights on the 5/6/5-bit channels scaled up to 8 bits each.
// Threshold of 128 matches the usual "midpoint" cutoff for light-vs-dark text/UI contrast.
static bool colorReadsDark(uint16_t c) {
    uint8_t r = ((c >> 11) & 0x1F) * 255 / 31;
    uint8_t g = ((c >> 5)  & 0x3F) * 255 / 63;
    uint8_t b = (c & 0x1F) * 255 / 31;
    uint16_t luminance = (r * 299 + g * 587 + b * 114) / 1000;
    return luminance < 128;
}

// Mini hockey stick (DIY-110) — the toy catalog's first entry, held in the right arm slot.
// Anchored at bx=cx+38 (same x as drawTeddyHeld()'s right-arm position), by=cy+10 — moved
// down twice now (first cy-8 -> cy+4, then +4 -> +10) per on-device feedback that it kept
// reading too high; the shaft is also longer than the first cut (50px vs. 42px), so the
// blade ends up lower still relative to where it first was. Leans inward (top tilted toward
// the body, away from the paw) rather than standing straight up — also on-device feedback —
// built from two slanted parallelogram bands (each a pair of fillTriangle() calls sharing an
// edge, the same trick drawBirthdayBackground() uses for balloon knots) rather than
// fillRoundRect(), which can only draw axis-aligned rects.
//
// Tape color: both taped regions (the grip wrap at the top and the blade wrap at the
// bottom) share one contrast-against-background computation via zoneBgColor()/
// colorReadsDark() above, rather than a fixed black — computed once and reused for both,
// so they can never drift out of sync the way a second hardcoded color constant did before
// (the blade wrap was left on the fixed C_HOCKEY_BLADE black and didn't flip with the grip
// wrap; DIY-110 follow-up fix). This is a proxy for "what's behind the stick", not a true
// read of the actual pixels there — real per-pixel framebuffer sampling isn't practical
// here: the primary `cyd` board's platformio.ini never defines TFT_MISO at all (no readback
// wiring on that SPI bus), and even on freenove-s3, where MISO is wired, several themes
// (Starry Night, Clear Sky, Birthday) paint patterned art rather than a flat fill, so any
// single sampled pixel wouldn't reliably represent the whole area behind the stick anyway.
// zoneBgColor()'s per-theme representative color is already the same approximation the rest
// of the file uses for cheap contrast decisions (e.g. text glyph background erasure), so
// reusing it here stays consistent rather than reaching for a fragile, board-specific
// readback path for a cosmetic tweak.
static void drawHockeyStickHeld(int cx, int cy) {
    int bx = cx + 38, by = cy + 10;
    int topX = bx - 14, topY = by - 30;  // top of the shaft, leaning toward the body
    int botX = bx,      botY = by + 20;  // bottom of the shaft, at the paw
    int w = 7;
    uint16_t tapeColor = colorReadsDark(zoneBgColor()) ? TFT_WHITE : C_HOCKEY_TAPE;
    // Shaft
    tft.fillTriangle(topX, topY, topX + w, topY, botX, botY, C_HOCKEY_SHAFT);
    tft.fillTriangle(topX + w, topY, botX, botY, botX + w, botY, C_HOCKEY_SHAFT);
    // Grip tape wrap — same slant, just the top ~9px band
    int tapeX = topX + 3, tapeY = topY + 9;
    tft.fillTriangle(topX, topY, topX + w, topY, tapeX, tapeY, tapeColor);
    tft.fillTriangle(topX + w, topY, tapeX, tapeY, tapeX + w, tapeY, tapeColor);
    // Blade tape wrap, at the paw end, angled out to the right
    tft.fillRoundRect(botX - 2, botY - 4, 18, 6, 3, tapeColor);
}

// Magic wand (DIY-111) — slim shaft like the hockey stick, with a four-point star tip.
static void drawMagicWandHeld(int cx, int cy) {
    int bx = cx + 38, by = cy + 22;
    int topX = bx - 14, topY = by - 30;  // top of the shaft, leaning toward the body
    int botX = bx,      botY = by + 20;  // bottom of the shaft, at the paw
    int w = 5;
    // Shaft
    tft.fillTriangle(topX, topY, topX + w, topY, botX, botY, C_WAND_SHAFT);
    tft.fillTriangle(topX + w, topY, botX, botY, botX + w, botY, C_WAND_SHAFT);
    // Star tip — two overlapping triangles centered above the shaft's top end
    int sx = topX + w / 2, sy = topY - 8;
    tft.fillTriangle(sx - 8, sy + 3, sx + 8, sy + 3, sx, sy - 9, C_WAND_TIP);
    tft.fillTriangle(sx - 6, sy - 4, sx + 6, sy - 4, sx, sy + 8, C_WAND_TIP);
}

// Right-arm toy slot (DIY-110) — shares drawRightArmStuffy()'s spot rather than getting its
// own, since on-device feedback moved the toy from its originally-specced left arm to the
// right arm, which a stuffy may already occupy (DIY-64). The two are mutually exclusive by
// construction (equippedRightArmKind, see equippedStuffyRightIndex()/equippedToyIndex()) —
// the user explicitly picks one or the other for the slot in the dressing room, rather than
// this function needing to arbitrate a conflict at draw time. Called from both drawAnimal()
// (day) and drawSleepingCat() (night), same as drawRightArmStuffy(), right after it so the
// "same slot" relationship reads naturally in call order.
static void drawRightArmToy(int cx, int cy) {
    int toyIdx = equippedToyIndex();
    if (toyIdx < 0) return;
    TOYS[toyIdx].drawHeld(cx, cy);
}

// Right-arm slot (DIY-64) — called separately by each scene (day in drawAnimal(), night in
// drawSleepingCat()), rather than unconditionally from inside drawCat(), because which pose
// is correct depends on whether a blanket covers the body: drawHeld() is a full-size mirror
// of the left slot's drawFull(), so if a blanket is equipped its body would poke out past the
// blanket's edge — drawHeldPeeking() (mirroring drawPeeking(), head only) is used instead in
// that case, drawn by the caller on top of the already-painted blanket.
static void drawRightArmStuffy(int cx, int cy, bool hasBlanket) {
    int rightArmIdx = equippedStuffyRightIndex();
    if (rightArmIdx < 0) return;
    // The blanket is a night-only item with nothing to visually match during the day, so the
    // day (and blanket-less night) pose always uses a fixed default accent rather than
    // whatever blanket color happens to be equipped for the unrelated night scene. Only the
    // head-only night-with-blanket pose borrows the actual blanket's trim, since that's the
    // only time it renders on top of the visible blanket it'd otherwise clash with.
    uint16_t accent = hasBlanket ? BLANKET_COLORS[equippedBlanketIndex()].trim : BLANKET_COLORS[0].trim;
    if (hasBlanket) STUFFIES[rightArmIdx].drawHeldPeeking(cx, cy, accent);
    else            STUFFIES[rightArmIdx].drawHeld(cx, cy, accent);
}

// Thirsty signal — a single water drop at the temple, dripping-sweat style (DIY-109: drawn
// as its own pass, called from drawAnimal() *after* drawRightArmStuffy(), rather than from
// inside drawCat() itself. Both the equipped glasses (drawn inside drawCat()) and the
// right-arm stuffy (drawn separately, after drawCat()) can occupy this same temple-ish
// region depending on which are equipped, and no single fixed y-offset dodges every
// combination of the two — drawing the droplet last, on top of both, means it's never
// blocked regardless of what's equipped, without needing to hand-fit it into whatever gap
// happens to be left between them.
// Plain fill, no outline (DIY-109) — same triangle+circle shape as drawWaterIcon()'s droplet,
// matched exactly (including the missing outline) so the two read as the same icon. An
// earlier version of this outlined it in C_DARK for contrast against pale backdrops, but on
// real hardware the outline's own edges (unavoidably jagged at this size) read as stray dark
// lines cutting across the droplet rather than a clean border.
//
// tdy=cy-38 sits in the gap between the tallest held stuffy (snowman's hat, whose brim rect
// stays a full cy-29 all the way across x=cx+33..43, unlike the other stuffies' rounded
// ears/heads which taper down well before reaching this x) and the equipped glasses' temple
// arm (~cy-43..-47 at this x, see drawSunglassesPinkRim()/drawBalloonSunglasses()). That gap
// is only ~1-2px tall at x=cx+40, less than the droplet's own height, so this can only get
// close — the tip grazes 2-3px into the temple arm's line, and the base sits ~1px into the
// snowman's hat. Both are cosmetic (the droplet still draws on top, so it's never blocked),
// and far smaller than the double-digit-pixel overlaps of earlier positions.
static void drawThirstyDroplet(int cx, int cy) {
    int tdx = cx + 40, tdy = cy - 38;
    tft.fillTriangle(tdx, tdy - 6, tdx - 5, tdy + 4, tdx + 5, tdy + 4, C_WATER);
    tft.fillCircle(tdx, tdy + 5, 5, C_WATER);
}

static void drawSleepingCat(int cx, int cy) {
    drawCat(cx, cy, CatStatus::Content, CatBoredom::Entertained,
            CatHealth::Healthy, CatThirst::Hydrated, /*eyeOpen=*/false);
    drawSleepyEyes(cx, cy);

    // Re-draw glasses: drawSleepyEyes()'s fillRect (cx-28..+28, cy-50..-24) repaints the
    // same eye region drawCat() already drew the glasses into, wiping them out — same
    // fix as drawEyes()'s blink redraw, but here we just redraw rather than skip, since
    // the sleep scene isn't on a fast update loop like blinking is.
    int glassesIdx = equippedGlassesIndex();
    if (glassesIdx >= 0 && GLASSES[glassesIdx].draw) {
        GLASSES[glassesIdx].draw(cx, cy);
    }

    int  blanketIdx = equippedBlanketIndex();
    bool hasBlanket = blanketIdx >= 0;
    int  stuffyIdx  = equippedStuffyIndex();
    // The stuffy's snout/belly accent reuses the blanket's trim color when a blanket is
    // equipped (so they read as a matching set), falling back to the default trim
    // color of the first catalog entry when no blanket is owned.
    uint16_t accentColor = BLANKET_COLORS[hasBlanket ? blanketIdx : 0].trim;

    if (hasBlanket) {
        const BlanketColor& color = BLANKET_COLORS[blanketIdx];
        // Blanket — covers body/paws/tail, starts right at the neckline
        tft.fillRoundRect(cx - 40, cy, 80, 60, 12, color.base);
        tft.fillRect(cx - 40, cy + 4, 80, 6, color.trim);  // folded-edge trim

        // The blanket just covered the chest badge drawCat() drew; draw it again on top, so it
        // reads as pinned to the blanket (COM-382).
        int badgeIdx = equippedBadgeIndex();
        if (badgeIdx >= 0) BADGES[badgeIdx].draw(cx, cy);
    }

    if (stuffyIdx >= 0) {
        // Only one stuffy is ever equipped at a time, so switching the dressing-room
        // selection (e.g. teddy → bunny) simply swaps which catalog entry's art draws here.
        const Stuffy& stuffy = STUFFIES[stuffyIdx];
        if (hasBlanket) stuffy.drawPeeking(cx, cy, accentColor);
        else             stuffy.drawFull(cx, cy, accentColor);
    }

    // Right-arm slot (DIY-64) — drawn after the blanket so drawHeldPeeking() (used whenever
    // hasBlanket) always ends up on top of it. See drawRightArmStuffy() for why the pose
    // choice depends on hasBlanket.
    drawRightArmStuffy(cx, cy, hasBlanket);
    drawRightArmToy(cx, cy);  // mutually exclusive with the stuffy above — see its own comment
}

static void drawSparkles(int cx, int cy, uint8_t frame) {
    static const int8_t  dx[]  = {  0, 40, 55, 40,  0,-40,-55,-40};
    static const int8_t  dy[]  = {-58,-42,-10, 22, 38, 22,-10,-42};
    static const uint16_t clr[] = {TFT_YELLOW, TFT_CYAN, 0xFD20, TFT_GREEN,
                                    TFT_YELLOW, TFT_CYAN, 0xFD20, TFT_GREEN};
    for (int i = 0; i < 8; i++) {
        int px = cx + dx[i], py = cy + dy[i];
        if (py < ANIMAL_Y + 2 || py > ANIMAL_Y + ANIMAL_H - 6) continue;
        zoneFillRect(px - 4, py - 4, 9, 9);
        if ((frame + i) % 2 == 0) {
            tft.drawLine(px - 3, py, px + 3, py, clr[i]);
            tft.drawLine(px, py - 3, px, py + 3, clr[i]);
        }
    }
}

static void clearSparkles(int cx, int cy) {
    static const int8_t dx[] = {  0, 40, 55, 40,  0,-40,-55,-40};
    static const int8_t dy[] = {-58,-42,-10, 22, 38, 22,-10,-42};
    for (int i = 0; i < 8; i++) {
        int px = cx + dx[i], py = cy + dy[i];
        if (py >= ANIMAL_Y + 2 && py <= ANIMAL_Y + ANIMAL_H - 6)
            zoneFillRect(px - 4, py - 4, 9, 9);
    }
}

static void drawHungerLines(int cx, int cy, bool show) {
    // Three short horizontal lines on the tummy — manga hunger growl effect. A chest badge
    // (COM-382) sits right where they normally go, and the fur-colour erase below would punch
    // through it, so with a badge equipped they move just below it, packed tighter to stay above
    // the paw toe lines.
    bool badge = equippedBadgeIndex() >= 0;
    int bx = cx - 12, by = badge ? cy + BADGE_BOTTOM_DY + 3 : cy + 18;
    int step = badge ? 5 : 8;
    uint16_t col = show ? C_RUMBLE : catBodyColor();  // erase with body colour to avoid flicker
    tft.drawFastHLine(bx,      by,            14, col);
    tft.drawFastHLine(bx +  2, by + step,     10, col);
    tft.drawFastHLine(bx,      by + 2 * step, 14, col);
}

static void drawBoredomZzz(int cx, int cy, bool show) {
    // "Zz" cloud, entirely outside the head/ears — one to the right, two cascading
    // up-and-out to the left. The right-side one sits low, below the level/points/sale
    // badge column (which now runs from ANIMAL_Y to ANIMAL_Y+70ish), so they never collide.
    static const int8_t dx[] = { 70, -70, -70 };
    static const int8_t dy[] = { -3, -40, -60 };
    for (int i = 0; i < 3; i++) {
        int x = cx + dx[i], y = cy + dy[i];
        zoneFillRect(x - 2, y - 10, 22, 14);
        if (show) {
            tft.setTextColor(C_ZZZ, zoneBgColor());
            tft.drawString("Zz", x, y - 8, 1);
        }
    }
}

// The care-button strip's icons, each centred on (cx, CARE_ICON_CY). `lit` false draws the icon as
// a flat grey shape, for a button that does nothing right now (see drawCareStrip()). `btn` is the
// color of the button behind it, for the details that show the button through the icon.
static void drawTreatIcon(int cx, bool lit, uint16_t btn) {
    // Fish: body ellipse, tail triangle, eye dot
    const uint16_t body = lit ? C_FISH : C_ICON_OFF;
    const int fcx = cx - 6, fcy = CARE_ICON_CY;
    tft.fillEllipse(fcx, fcy, 10, 7, body);
    tft.fillTriangle(fcx + 10, fcy, fcx + 22, fcy - 7, fcx + 22, fcy + 7, body);
    tft.fillCircle(fcx - 5, fcy - 2, 2, lit ? TFT_BLACK : btn);
}

static void drawPlayIcon(int cx, bool lit, uint16_t btn) {
    // Yarn ball: filled circle body, crossing "wound yarn" lines, loose end
    const uint16_t yarn = lit ? C_YARN : C_ICON_OFF;
    const int cy = CARE_ICON_CY;
    tft.fillCircle(cx, cy, 10, yarn);
    tft.drawLine(cx - 8, cy - 5, cx + 8, cy + 5, btn);
    tft.drawLine(cx - 8, cy + 5, cx + 8, cy - 5, btn);
    tft.drawLine(cx - 6, cy,     cx + 6, cy, btn);
    tft.drawLine(cx + 8, cy + 6, cx + 14, cy + 10, yarn);
}

static void drawMedsIcon(int cx, bool lit, uint16_t btn) {
    // Pill bottle: rounded rect body + cap, red cross on the front
    const uint16_t cross = lit ? C_MEDS : btn;
    const int bx = cx - 12, by = CARE_ICON_CY - 9;
    tft.fillRoundRect(bx, by, 24, 22, 4, lit ? C_MEDS_BOTTLE : C_ICON_OFF);
    tft.fillRect(bx + 4, by - 4, 16, 5, lit ? C_MEDS_CAP : C_ICON_OFF);
    tft.fillRect(bx + 10, by + 6, 4, 10, cross);
    tft.fillRect(bx + 7, by + 9, 10, 4, cross);
}

static void drawWaterIcon(int cx, bool lit, uint16_t /*btn*/) {
    // Water droplet: triangle tip + rounded body
    const uint16_t col = lit ? C_WATER : C_ICON_OFF;
    const int wcy = CARE_ICON_CY - 5;
    tft.fillTriangle(cx, wcy - 6, cx - 8, wcy + 6, cx + 8, wcy + 6, col);
    tft.fillCircle(cx, wcy + 8, 8, col);
}

// Whether a care button does anything right now: none do in the sleep-window peek scene (with
// the screen off, a tap only starts a peek), and meds only works on a sick cat. The same test greys the button out and gates its taps.
static bool careButtonActive(CareButton b) {
    if (peekingAsleep) return false;
    return b != CareButton::Meds || cat.health == CatHealth::Sick;
}

// The care-button strip along the bottom of the screen (COM-887). Only repainted when a button's
// active state changes (see loop()) or the whole screen was wiped, so care animations never
// flicker it. Anything that changes the equipped strip color must set dirty.strip.
static void drawCareStrip() {
    static void (*const ICONS[CARE_BTN_COUNT])(int cx, bool lit, uint16_t btn) = {
        drawPlayIcon, drawTreatIcon, drawWaterIcon, drawMedsIcon,  // CareButton order
    };
    const int color = equippedStripColorIndex();
    const StripPalette& palette = color >= 0 ? STRIP_COLORS[color].palette : STRIP_DEFAULT;
    tft.fillRect(0, STRIP_Y, 240, STRIP_H, palette.base);
    tft.drawFastHLine(0, STRIP_Y, 240, C_SEP);
    for (int i = 0; i < CARE_BTN_COUNT; i++) {
        const bool lit = careButtonActive((CareButton)i);
        const uint16_t btn = lit ? palette.btn : palette.btnOff;
        const int x = i * CARE_SLOT_W;
        tft.fillRoundRect(x + CARE_BTN_MARGIN, CARE_BTN_Y, CARE_BTN_W, CARE_BTN_H, 6, btn);
        ICONS[i](x + CARE_SLOT_W / 2, lit, btn);
    }
}

// ── Zone draws ────────────────────────────────────────────────────────────────
static void drawHeaderTick() {
    time_t epoch = ntpClient.getEpochTime();
    struct tm* t = localtime(&epoch);
    int h12 = t->tm_hour % 12;
    if (h12 == 0) h12 = 12;
    const char* ampm = (t->tm_hour < 12) ? "am" : "pm";
    char hmBuf[6];
    snprintf(hmBuf, sizeof(hmBuf), "%d:%02d", h12, t->tm_min);
    char ssBuf[8];
    snprintf(ssBuf, sizeof(ssBuf), ":%02d %s", t->tm_sec, ampm);
    // Font 2 is fixed-width so drawing with bg colour self-erases previous value
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawString(ssBuf, 6 + tft.textWidth(hmBuf, 4) + 2, HEADER_Y + 14, 2);
}

static void drawHeader() {
    time_t epoch = ntpClient.getEpochTime();
    struct tm* t = localtime(&epoch);

    tft.fillRect(0, HEADER_Y, 240, HEADER_H - 1, TFT_BLACK);
    tft.drawFastHLine(0, HEADER_Y + HEADER_H - 1, 240, C_SEP);

    // 12-hour time: "H:MM" in font 4, then ":SS am/pm" in font 2 next to it
    int h12 = t->tm_hour % 12;
    if (h12 == 0) h12 = 12;
    const char* ampm = (t->tm_hour < 12) ? "am" : "pm";

    char hmBuf[6];
    snprintf(hmBuf, sizeof(hmBuf), "%d:%02d", h12, t->tm_min);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(hmBuf, 6, HEADER_Y + 7, 4);

    char ssBuf[8];
    snprintf(ssBuf, sizeof(ssBuf), ":%02d %s", t->tm_sec, ampm);
    int hmWidth = tft.textWidth(hmBuf, 4);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawString(ssBuf, 6 + hmWidth + 2, HEADER_Y + 14, 2);

    // Weather / IP — font 2, right-aligned
    int timeEnd = 6 + hmWidth + 2 + tft.textWidth(ssBuf, 2) + 4;
    tft.fillRect(timeEnd, HEADER_Y, 240 - timeEnd, HEADER_H - 1, TFT_BLACK);
    if (showIpUntilMs > millis()) {
        String ip = WiFi.localIP().toString();
        tft.setTextColor(TFT_GREEN, TFT_BLACK);
        int tw = tft.textWidth(ip.c_str(), 1);
        tft.drawString(ip.c_str(), max(timeEnd, 238 - tw), HEADER_Y + 15, 1);
    } else if (weather.data().valid) {
        char wBuf[20];
        snprintf(wBuf, sizeof(wBuf), "%.0fC %s",
                 weather.data().tempC,
                 WeatherClient::descriptionForCode(weather.data().weatherCode));
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        int tw = tft.textWidth(wBuf, 2);
        int wx = max(timeEnd, 234 - tw);
        tft.drawString(wBuf, wx, HEADER_Y + 14, 2);
    } else {
        tft.setTextColor(C_DIM, TFT_BLACK);
        tft.drawString("no wx", 200, HEADER_Y + 14, 1);
    }
}

// Cumulative XP required to reach `level` (level 1 = 0 XP). Gentle arithmetic-increment
// curve: each level costs LEVEL_XP_STEP more XP than the last, starting from
// LEVEL_XP_BASE — not flat, not exponential. Closed form of the arithmetic series.
static uint32_t xpForLevel(uint32_t level) {
    if (level <= 1) return 0;
    uint32_t n = level - 1;
    return n * (2 * LEVEL_XP_BASE + (n - 1) * LEVEL_XP_STEP) / 2;
}

// Highest level reachable with `xp` total lifetime XP.
static uint32_t levelForXp(uint32_t xp) {
    uint32_t level = 1;
    while (xpForLevel(level + 1) <= xp) level++;
    return level;
}

static uint32_t xpToNextLevel(uint32_t xp) {
    return xpForLevel(levelForXp(xp) + 1) - xp;
}

// Defined near loop() below, alongside updateFireworksAnim() — forward-declared here so
// awardXp()'s callers (further down) can kick it off on a level-up, mirroring
// isFlashSaleActive()'s forward-declaration for drawSaleFlash() just below.
static void triggerFireworks(uint32_t bonusPoints);

// Right-hand badge column x-start: past x=164 so it doesn't clip the cat's head
// (drawCat()'s head is a fillRoundRect(cx-44, cy-64, 88, 66, ...), reaching x=164 at
// its right edge — the ear triangles alone only reach x=152, but the head box behind
// them is wider and is what actually gets clipped if the column starts too far left),
// plus a couple more px so it also clears the whisker line tips (reach x=166).
static constexpr int BADGE_COL_X = 168;
static constexpr int BADGE_COL_W = 240 - BADGE_COL_X;

// Level badge — a small "medal" with the level number centered inside, rather than
// plain "Lv N" text, for a friendlier achievement-badge look. Sits at the top of the
// right-hand column, just under the header's weather text. Right-aligned to the same
// x=234 edge points/sale's text hugs, rather than centered in the column — the column's
// width only exists to give points/sale's variable-width text room to grow leftward, and
// centering the fixed-size medal within it made the medal look off (shifted left of
// where the eye expects it, under the text above/below it).
static constexpr int LEVEL_MEDAL_R = 13;                    // outer rim radius
static constexpr int LEVEL_MEDAL_CX = 234 - LEVEL_MEDAL_R;  // right edge lands on 234, matching drawPoints()/drawSaleFlash()
static constexpr int LEVEL_MEDAL_CY = ANIMAL_Y + LEVEL_MEDAL_R + 3;
static constexpr int LEVEL_BADGE_H  = LEVEL_MEDAL_R * 2 + 8;  // clear-rect height, own slot at the column's top

// Medal color cycles through the rainbow every MILESTONE_LEVEL_INTERVAL levels (a new
// color each tier: 1-5 red, 6-10 orange, ... ), then settles on gold once the rainbow is
// exhausted and stays gold until more colors are added here.
static constexpr uint16_t MEDAL_RAINBOW[] = {
    TFT_RED, 0xFD20 /*orange*/, TFT_YELLOW, TFT_GREEN, TFT_BLUE, 0x4810 /*indigo*/, 0x780F /*violet*/,
};
static constexpr int MEDAL_RAINBOW_N = sizeof(MEDAL_RAINBOW) / sizeof(MEDAL_RAINBOW[0]);
static constexpr uint16_t MEDAL_GOLD = 0xFEA0;

// Web-page equivalents of MEDAL_RAINBOW/MEDAL_GOLD above, same order/tiers, so the
// /config/badges page's medal matches the on-device one's color. Kept as a separate
// array (CSS hex, not RGB565) rather than converting at request time — simpler than a
// bit-twiddling RGB565->RGB888 conversion for a handful of fixed colors.
static const char* const MEDAL_RAINBOW_WEB[] = {
    "#ff3b30", "#ff9500", "#ffcc00", "#34c759", "#0a5fff", "#4b0082", "#8e44ad",
};
static constexpr const char* MEDAL_GOLD_WEB = "#ffd700";

// Medal color tier for a given level — shared by drawLevelBadge() (device) and
// medalColorHexForLevel() (web), so both change color at the same moment. Uses `level`
// directly (not level-1): the color changes exactly ON the milestone level itself
// (5, 10, 15, ...), coinciding with the milestone-bonus fireworks, rather than one level
// later — levels 1-4 are tier 0, level 5 (the first milestone) jumps straight to tier 1,
// levels 5-9 stay tier 1, level 10 jumps to tier 2, and so on.
static uint32_t medalTierForLevel(uint32_t level) {
    return level / MILESTONE_LEVEL_INTERVAL;
}

// Same tier logic as drawLevelBadge(), for the /config/badges page's medal.
static const char* medalColorHexForLevel(uint32_t level) {
    uint32_t tier = medalTierForLevel(level);
    return (tier < (uint32_t)MEDAL_RAINBOW_N) ? MEDAL_RAINBOW_WEB[tier] : MEDAL_GOLD_WEB;
}

// Darkens an RGB565 color by ~25%, for the medal's bevel face relative to its rim —
// works for any hue, not just gold, since the rainbow tiers all reuse this.
static uint16_t darkenRgb565(uint16_t c) {
    uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
    r = (uint8_t)(r * 3 / 4);
    g = (uint8_t)(g * 3 / 4);
    b = (uint8_t)(b * 3 / 4);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

// Advent calendar gift icon (COM-655): a small present that pulses in the badge column's top
// row, left of the level medal, whenever a door can be opened; tapping it opens the calendar.
// It shares the medal's row so drawLevelBadge()'s clear never leaves it erased, and it sits
// right of the cat's clear rect (x < CAT_CX + 50 = 170), so nothing else draws over it.
static constexpr int ADVENT_ICON_CX = 188;
static constexpr int ADVENT_ICON_CY = ANIMAL_Y + 18;
static constexpr int ADVENT_ICON_X = 174, ADVENT_ICON_W = 31;   // clear + hit rect
static constexpr int ADVENT_ICON_Y = ANIMAL_Y + 1, ADVENT_ICON_H = 31;
static_assert(ADVENT_ICON_X >= CAT_CX + 50 && ADVENT_ICON_X >= BADGE_COL_X &&
              ADVENT_ICON_X + ADVENT_ICON_W <= LEVEL_MEDAL_CX - LEVEL_MEDAL_R &&
              ADVENT_ICON_Y + ADVENT_ICON_H <= ANIMAL_Y + LEVEL_BADGE_H,
              "the Advent icon must sit in the medal's row, between the cat and the medal");
static bool adventIconLit = true;   // toggled by loop() to pulse the icon; steady (lit) otherwise
static bool adventIconShown();      // defined in the Advent calendar section below

// Repaints the icon's rect: the icon while adventIconShown(), else just the backdrop.
static void drawAdventIcon() {
    zoneFillRect(ADVENT_ICON_X, ADVENT_ICON_Y, ADVENT_ICON_W, ADVENT_ICON_H);
    if (adventIconShown()) drawAdventPresent(tft, ADVENT_ICON_CX, ADVENT_ICON_CY, 2, adventIconLit);
}

static void drawLevelBadge() {
    zoneFillRect(BADGE_COL_X, ANIMAL_Y, BADGE_COL_W, LEVEL_BADGE_H);
    uint32_t level = levelForXp(configMgr.config().totalXp);
    uint32_t tier = medalTierForLevel(level);
    uint16_t tierColor = (tier < (uint32_t)MEDAL_RAINBOW_N) ? MEDAL_RAINBOW[tier] : MEDAL_GOLD;
    uint16_t rim  = tierColor;
    uint16_t face = darkenRgb565(tierColor);
    tft.fillCircle(LEVEL_MEDAL_CX, LEVEL_MEDAL_CY, LEVEL_MEDAL_R, rim);
    tft.fillCircle(LEVEL_MEDAL_CX, LEVEL_MEDAL_CY, LEVEL_MEDAL_R - 3, face);
    char lvlBuf[8];
    snprintf(lvlBuf, sizeof(lvlBuf), "%lu", (unsigned long)level);
    tft.setTextColor(TFT_BLACK, face);
    // MC_DATUM (middle-center) lets TFT_eSPI center the digits itself, both horizontally
    // and vertically, using the font's own metrics — reset to the default TL_DATUM
    // (top-left) afterward since every other draw* function in this file assumes it.
    tft.setTextDatum(MC_DATUM);
    tft.drawString(lvlBuf, LEVEL_MEDAL_CX, LEVEL_MEDAL_CY, 2);
    tft.setTextDatum(TL_DATUM);
    if (adventIconShown()) drawAdventPresent(tft, ADVENT_ICON_CX, ADVENT_ICON_CY, 2, adventIconLit);
}

// Points balance — stacked below the level medal in the same right-hand column. Flashes
// between yellow and cyan while hasNewStoreItems() is true, as a hint to check the store
// for something new.
static void drawPoints() {
    char ptsBuf[16];
    snprintf(ptsBuf, sizeof(ptsBuf), "%lu pts", (unsigned long)configMgr.config().points);
    zoneFillRect(BADGE_COL_X, ANIMAL_Y + LEVEL_BADGE_H, BADGE_COL_W, 20);
    uint16_t color = (hasNewStoreItems() && pointsFlashOn) ? C_NEW_ITEM : TFT_YELLOW;
    tft.setTextColor(color, zoneBgColor());
    int ptsWidth = tft.textWidth(ptsBuf, 2);
    tft.drawString(ptsBuf, 234 - ptsWidth, ANIMAL_Y + LEVEL_BADGE_H + 4, 2);
}

// Forward declaration: true while any flash sale is active, defined below alongside
// isInSleepWindow(). Declared here so drawSaleFlash() can call it directly.
static bool isFlashSaleActive();

// "SALE" banner at the bottom of the column, below the points balance, flashing
// red/yellow while any flash sale is active. Same clear-rect x-start as the
// other two badges (past the head's right edge).
static void drawSaleFlash() {
    zoneFillRect(BADGE_COL_X, ANIMAL_Y + LEVEL_BADGE_H + 20, BADGE_COL_W, 16);
    if (!isFlashSaleActive()) return;
    const char* label = "SALE!";
    uint16_t color = saleFlashOn ? TFT_RED : TFT_YELLOW;
    tft.setTextColor(color, zoneBgColor());
    int w = tft.textWidth(label, 2);
    tft.drawString(label, 234 - w, ANIMAL_Y + LEVEL_BADGE_H + 22, 2);
}

// Name label colour: lighter on the themes whose floor is too close to C_DIM to read against.
static uint16_t nameLabelColor() {
    int theme = equippedRoomThemeIndex();
    return (theme == ROOM_THEME_IDX_COZY_FIREPLACE || theme == ROOM_THEME_IDX_CHRISTMAS ||
            theme == ROOM_THEME_IDX_FROSTED_TREE) ? TFT_WHITE : C_DIM;
}

static void drawAnimal() {
    if (dirty.animalBg) {
        zoneFillRect(0, ANIMAL_Y, 240, ANIMAL_H);
        dirty.animalBg = false;
    }
    // Clear only sparkle positions and the cat's bounding box (including ±3px bounce).
    // Avoids wiping the full 240×225 zone on every redraw — DIY-8 found that caused visible
    // flicker during the ~4Hz celebration animation. dirty.animalBg above is the one
    // deliberate exception, firing only when the backdrop itself actually changes.
    clearSparkles(CAT_CX, CAT_CY);
    zoneFillRect(CAT_CX - 50, CAT_CY - 91, 100, 152);
    // Some right-arm stuffies and the hockey stick's blade reach past that box, and the bounce
    // would leave a trail.
    zoneFillRect(CAT_CX + 50, CAT_CY - 35, 18, 70);

    if (peekingAsleep) {
        drawSleepingCat(CAT_CX, CAT_CY);
    } else {
        int dy = (cat.mood == CatMood::Celebrate) ? ((cat.frame % 2 == 0) ? -3 : 3) : 0;
        drawCat(CAT_CX, CAT_CY + dy, cat.status, cat.boredom, cat.health, cat.thirst, cat.eyeOpen);
        drawRightArmStuffy(CAT_CX, CAT_CY + dy, /*hasBlanket=*/false);  // no blanket during the day
        drawRightArmToy(CAT_CX, CAT_CY + dy);  // mutually exclusive with the stuffy above
        // Drawn after the stuffy above (DIY-109) so it's never covered by it — see
        // drawThirstyDroplet()'s comment.
        if (cat.thirst == CatThirst::Thirsty) {
            drawThirstyDroplet(CAT_CX, CAT_CY + dy);
        }

        if (cat.mood == CatMood::Happy || cat.mood == CatMood::Celebrate) {
            drawSparkles(CAT_CX, CAT_CY, cat.frame);
        }

        // Hunger lines on tummy (Peckish or Hungry, only painted when rumbling)
        if (cat.status == CatStatus::Peckish || cat.status == CatStatus::Hungry) {
            drawHungerLines(CAT_CX, CAT_CY, cat.rumbling);
        }
    }

    // Right-hand badge column (level/points/sale) — drawn after drawCat()/drawSleepingCat()
    // since both repaint their own clear rect internally and would otherwise wipe this out.
    drawLevelBadge();
    drawPoints();
    drawSaleFlash();

    // Boredom "Zz" overlay — sits outside the main clear rect, so always redraw/erase
    // here regardless of tier; cat.napping already encodes whether it should show
    // (true whenever Bored/VeryBored, independent of hunger status). Forced off while
    // peeking during the sleep window, since status animations shouldn't show then.
    drawBoredomZzz(CAT_CX, CAT_CY, !peekingAsleep && cat.napping);

    // Name label, at the cat's feet, also shown while peeking during the sleep window. Drawn without
    // a background colour (its rect was just cleared), so a theme can run its floor behind it.
    zoneFillRect(NAME_LABEL_X, ANIMAL_Y + ANIMAL_H - NAME_LABEL_H, NAME_LABEL_W, NAME_LABEL_H);
    tft.setTextColor(nameLabelColor());
    tft.drawCentreString(getCatName(equippedCatColorIndex()).c_str(), CX, ANIMAL_Y + ANIMAL_H - 22, 2);
}

// Result of awardXp(): whether this award crossed a level boundary (fireworks-worthy
// on its own, even with zero bonus — not every level crosses a milestone) and the
// milestone bonus, if any, earned alongside it.
struct AwardXpResult {
    bool leveledUp;
    uint32_t bonusPoints;
};

// Awards XP 1:1 alongside points. XP is a separate, monotonically-increasing lifetime
// counter — never spent, never reduced by store purchases. Also grants a one-time bonus
// to the spendable points balance for every MILESTONE_LEVEL_INTERVAL level crossed by
// this single award (a big cheat grant can cross more than one milestone at once) that
// hasn't already paid out a bonus before — tracked via highestMilestoneLevel, so resetting
// totalXp back to 0 (see handleConfigBadgesResetPost()) and re-leveling can't re-farm the
// same bonus. Does not call configMgr.save() itself — callers already save after their
// own mutation. Does not trigger fireworks itself — callers check result.leveledUp and
// call triggerFireworks(result.bonusPoints) so this stays decoupled from the fireworks
// takeover animation.
static AwardXpResult awardXp(uint32_t amount) {
    if (amount == 0) return {false, 0};
    uint32_t oldLevel = levelForXp(configMgr.config().totalXp);
    configMgr.config().totalXp += amount;
    uint32_t newLevel = levelForXp(configMgr.config().totalXp);
    uint32_t bonusEarned = 0;
    for (uint32_t lvl = oldLevel + 1; lvl <= newLevel; lvl++) {
        if (lvl % MILESTONE_LEVEL_INTERVAL == 0 && lvl > configMgr.config().highestMilestoneLevel) {
            bonusEarned += MILESTONE_BONUS_POINTS;
            configMgr.config().highestMilestoneLevel = lvl;
        }
    }
    if (bonusEarned > 0) configMgr.config().points += bonusEarned;
    if (newLevel > oldLevel) {
        // Skip the routine small in-zone Celebrate animation (bob + sparkles) for this
        // touch — the care-action handler that called us (if any) already set cat.mood
        // to Celebrate just before this; overriding it back to Idle here means the cat
        // will simply be resting once the fireworks takeover ends, instead of playing a
        // second, smaller celebration on top of/after the big one.
        cat.mood = CatMood::Idle;
        dirty.animal = true;  // redraw the level badge
        return {true, bonusEarned};
    }
    return {false, bonusEarned};
}

// Persists a care action's timestamp as UTC and, if the action addressed a genuine
// need, awards points — sharing one NTP/epoch/save sequence across treat/play/meds/water.
static void persistCareAction(uint32_t& lastEpochField, bool wasNeeded, uint32_t pointsAwarded) {
    time_t epoch = ntpClient.getEpochTime();
    time_t utc   = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utc > 1000000000) {  // sanity: must be a real NTP-synced time (post-2001)
        lastEpochField = (uint32_t)utc;
        if (wasNeeded) {
            configMgr.config().points += pointsAwarded;
            AwardXpResult xpResult = awardXp(pointsAwarded);
            if (xpResult.leveledUp) triggerFireworks(xpResult.bonusPoints);
            dirty.animal = true;
        }
        configMgr.save();
    }
}

// ── Touch ─────────────────────────────────────────────────────────────────────
static void handleTouch() {
    TouchPoint p;
    if (!touchDriver.read(p)) return;
    unsigned long now = millis();
    if (now - lastTouchMs < TOUCH_DEBOUNCE_MS) return;
    lastTouchMs = now;

    Serial.printf("Touch x=%d y=%d\n", p.x, p.y);

    // The Advent calendar (COM-655) owns the whole screen while open, so every tap is its own.
    if (adventUi.isOpen()) {
        adventUi.handleTouch(p.x, p.y, now);
        return;
    }

    if (asleep || peekingAsleep) {
        peekUntilMs = now + 7000;  // (re)start/extend the peek on any touch
        // Only the header's tap-for-IP works while the cat sleeps; the care buttons are greyed out.
        if (p.y >= HEADER_Y + HEADER_H || p.x >= 120) return;
    }

    if (p.y < HEADER_Y + HEADER_H && p.x < 120) {
        showIpUntilMs = now + 7000;
        dirty.header  = true;
    } else if (p.y >= ANIMAL_Y && adventIconShown() &&
               p.x >= ADVENT_ICON_X && p.x < ADVENT_ICON_X + ADVENT_ICON_W &&
               p.y >= ADVENT_ICON_Y && p.y < ADVENT_ICON_Y + ADVENT_ICON_H) {
        adventUi.open(now);  // loop() takes it from here (see the Advent calendar block there)
    } else if (p.y >= STRIP_Y) {
        const CareButton btn = (CareButton)constrain(p.x / CARE_SLOT_W, 0, CARE_BTN_COUNT - 1);
        if (!careButtonActive(btn)) return;
        switch (btn) {
        case CareButton::Treat: {
            // Feed the cat
            bool wasNeeded = (cat.status == CatStatus::Peckish || cat.status == CatStatus::Hungry);
            cat.mood   = CatMood::Celebrate;
            cat.status = CatStatus::Content;
            cat.since  = now;
            cat.frame  = 0;
            cat.rumbling = false;
            // Persist last treat time as UTC (subtract offset so timezone changes don't shift hunger)
            persistCareAction(configMgr.config().lastTreatEpoch, wasNeeded, POINTS_TREAT);
            dirty.animal = true;
            break;
        }
        case CareButton::Play: {
            // Play with the cat
            bool wasNeeded = (cat.boredom == CatBoredom::Bored || cat.boredom == CatBoredom::VeryBored);
            cat.mood    = CatMood::Celebrate;
            cat.boredom = CatBoredom::Entertained;
            cat.since   = now;
            cat.frame   = 0;
            cat.napping = false;
            // Persist last play time as UTC (subtract offset so timezone changes don't shift boredom)
            persistCareAction(configMgr.config().lastPlayEpoch, wasNeeded, POINTS_PLAY);
            dirty.animal = true;
            break;
        }
        case CareButton::Meds: {
            // Give meds
            cat.mood   = CatMood::Celebrate;
            cat.health = CatHealth::Healthy;
            cat.since  = now;
            cat.frame  = 0;
            // Persist last meds time as UTC (subtract offset so timezone changes don't shift the cooldown).
            // careButtonActive() already requires CatHealth::Sick to reach this case, so meds always help.
            persistCareAction(configMgr.config().lastMedsEpoch, /*wasNeeded=*/true, POINTS_MEDS);
            dirty.animal = true;
            break;
        }
        case CareButton::Water: {
            // Give water — always available, unlike meds which only responds while sick
            bool wasNeeded = (cat.thirst == CatThirst::Thirsty);
            cat.mood   = CatMood::Celebrate;
            cat.thirst = CatThirst::Hydrated;
            cat.since  = now;
            cat.frame  = 0;
            // Persist last water time as UTC (subtract offset so timezone changes don't shift the cooldown)
            persistCareAction(configMgr.config().lastWaterEpoch, wasNeeded, POINTS_WATER);
            dirty.animal = true;
            break;
        }
        }
    }
}

// ── Cat animation tick ────────────────────────────────────────────────────────
static void updateCatAnim() {
    unsigned long now = millis();
    bool changed = false;

    if (cat.mood == CatMood::Happy && now - cat.since > 3000) {
        cat.mood = CatMood::Idle; changed = true;
    }
    if (cat.mood == CatMood::Celebrate && now - cat.since > 3000) {
        cat.mood = CatMood::Idle; changed = true;
    }

    // Blink (idle only) — eye-only redraw to avoid full-zone flash. Skipped while glasses
    // are equipped: drawEyes()'s partial redraw only repaints the eye rect, not the glasses
    // layered over it, so a blink would erase the glasses until the next full drawCat().
    if (cat.mood == CatMood::Idle && equippedGlassesIndex() < 0) {
        if ( cat.eyeOpen && now - cat.lastBlink > 4000) { cat.eyeOpen = false; cat.lastBlink = now; dirty.eyesOnly = true; }
        if (!cat.eyeOpen && now - cat.lastBlink >  150) { cat.eyeOpen = true;                       dirty.eyesOnly = true; }
    } else if (!cat.eyeOpen) {
        cat.eyeOpen = true; changed = true;
    }

    // Sparkle / bounce frame advance
    if (cat.mood != CatMood::Idle && now - cat.lastFrame > 250) {
        cat.frame++;
        cat.lastFrame = now;
        changed = true;
    }

    if (changed) dirty.animal = true;
}

static void updateCatStatus() {
    time_t epoch = ntpClient.getEpochTime();
    time_t utc   = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utc <= 1000000000) return;  // NTP not synced yet (pre-2001 or un-synced offset-only value)

    uint32_t lastTreat = configMgr.config().lastTreatEpoch;
    uint32_t threshold = (uint32_t)configMgr.config().hungerMinutes * 60u;
    uint32_t now32     = (uint32_t)utc;
    uint32_t elapsed;
    if (lastTreat == 0)          elapsed = threshold + 1;   // never fed → start hungry
    else if (now32 >= lastTreat) elapsed = now32 - lastTreat;
    else                         elapsed = 0;               // NTP clock step back → treat as just fed

    CatStatus prev = cat.status;
    if (elapsed < threshold / 2)
        cat.status = CatStatus::Content;
    else if (elapsed < threshold)
        cat.status = CatStatus::Peckish;
    else
        cat.status = CatStatus::Hungry;

    if (cat.status != prev) dirty.animal = true;

    // Tummy rumble: 3.5 s cycle for Peckish, 1.5 s cycle for Hungry — only redraws the lines
    bool shouldRumble = (cat.status == CatStatus::Peckish || cat.status == CatStatus::Hungry)
                        && cat.mood == CatMood::Idle;
    if (shouldRumble) {
        unsigned long now = millis();
        unsigned long interval = (cat.status == CatStatus::Hungry) ? 1500UL : 3500UL;
        if (!cat.rumbling && now - cat.lastRumble > interval) {
            cat.rumbling   = true;
            cat.lastRumble = now;
            dirty.hungerLines = true;
        } else if (cat.rumbling && now - cat.lastRumble > 400) {
            cat.rumbling   = false;
            cat.lastRumble = now;
            dirty.hungerLines = true;
        }
    } else if (cat.rumbling) {
        cat.rumbling = false;
        dirty.hungerLines = true;
    }
}

static void updateCatBoredom() {
    time_t epoch = ntpClient.getEpochTime();
    time_t utc   = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utc <= 1000000000) return;  // NTP not synced yet (pre-2001 or un-synced offset-only value)

    uint32_t lastPlay  = configMgr.config().lastPlayEpoch;
    uint32_t threshold = (uint32_t)configMgr.config().boredomMinutes * 60u;
    uint32_t now32     = (uint32_t)utc;
    uint32_t elapsed;
    if (lastPlay == 0)           elapsed = threshold + 1;   // never played → start bored
    else if (now32 >= lastPlay)  elapsed = now32 - lastPlay;
    else                         elapsed = 0;                // NTP clock step back → treat as just played

    CatBoredom prev = cat.boredom;
    if (elapsed < threshold / 2)
        cat.boredom = CatBoredom::Entertained;
    else if (elapsed < threshold)
        cat.boredom = CatBoredom::Bored;
    else
        cat.boredom = CatBoredom::VeryBored;

    if (cat.boredom != prev) dirty.animal = true;

    // "Zz" toggle: 3.5 s cycle for Bored, 1.5 s cycle for VeryBored — plays independently of
    // hunger status (drawn outside the head, so it never visually collides with the tummy lines)
    bool shouldNap = (cat.boredom == CatBoredom::Bored || cat.boredom == CatBoredom::VeryBored)
                     && cat.mood == CatMood::Idle;
    if (shouldNap) {
        unsigned long now = millis();
        unsigned long interval = (cat.boredom == CatBoredom::VeryBored) ? 1500UL : 3500UL;
        if (!cat.napping && now - cat.lastZzz > interval) {
            cat.napping = true;
            cat.lastZzz = now;
            dirty.zzzFx = true;
        } else if (cat.napping && now - cat.lastZzz > 400) {
            cat.napping = false;
            cat.lastZzz = now;
            dirty.zzzFx = true;
        }
    } else if (cat.napping) {
        cat.napping = false;
        dirty.zzzFx = true;
    }
}

// Random-onset check cadence/odds for the sick event, once the cooldown has elapsed —
// mirrors the random(10000, 15001) idiom used for the sleep-screen clock cadence.
static constexpr unsigned long SICK_CHECK_INTERVAL_MS       = 60000UL;  // ~1 min between rolls
static constexpr int           SICK_TRIGGER_PER_MILLE       = 2;        // ~0.2% chance per roll

static void updateCatHealth() {
    // Test-only forced trigger, armed via the /config page's "force sick" field
    if (forceSickDeadlineMs != 0 && millis() >= forceSickDeadlineMs) {
        forceSickDeadlineMs = 0;
        if (cat.health == CatHealth::Healthy) {
            cat.health   = CatHealth::Sick;
            dirty.animal = true;
        }
        return;
    }

    if (cat.health == CatHealth::Sick) return;  // already sick, waiting for meds

    time_t epoch = ntpClient.getEpochTime();
    time_t utc   = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utc <= 1000000000) return;  // NTP not synced yet (pre-2001 or un-synced offset-only value)

    uint32_t lastMeds  = configMgr.config().lastMedsEpoch;
    uint32_t threshold = (uint32_t)configMgr.config().sickCooldownHours * 3600u;
    uint32_t now32     = (uint32_t)utc;
    uint32_t elapsed;
    if (lastMeds == 0)          elapsed = threshold + 1;   // never medicated → immediately eligible
    else if (now32 >= lastMeds) elapsed = now32 - lastMeds;
    else                        elapsed = 0;                // NTP clock step back → treat as just medicated

    if (elapsed < threshold) return;  // still in cooldown, not yet eligible

    unsigned long now = millis();
    if (now - cat.lastSickCheck < SICK_CHECK_INTERVAL_MS) return;
    cat.lastSickCheck = now;

    if ((int)random(1000) < SICK_TRIGGER_PER_MILLE) {
        cat.health   = CatHealth::Sick;
        dirty.animal = true;
    }
}

// Random-onset check cadence/odds for the thirst event, checked from the moment the cat is
// last watered (no cooldown gate) — small odds per roll, backstopped by a guaranteed forced
// trigger once `thirstForceMinutes` elapses without water so thirst can't go unbounded long
// on bad luck alone (unlike updateCatHealth()'s sick event, which has no forced deadline).
static constexpr unsigned long THIRST_CHECK_INTERVAL_MS = 60000UL;  // ~1 min between rolls
static constexpr int           THIRST_TRIGGER_PER_MILLE = 2;        // ~0.2% chance per roll

static void updateCatThirst() {
    // Test-only forced trigger, armed via the /config page's "force thirsty" field
    if (forceThirstDeadlineMs != 0 && millis() >= forceThirstDeadlineMs) {
        forceThirstDeadlineMs = 0;
        if (cat.thirst == CatThirst::Hydrated) {
            cat.thirst   = CatThirst::Thirsty;
            dirty.animal = true;
        }
        return;
    }

    if (cat.thirst == CatThirst::Thirsty) return;  // already thirsty, waiting for water

    time_t epoch = ntpClient.getEpochTime();
    time_t utc   = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utc <= 1000000000) return;  // NTP not synced yet (pre-2001 or un-synced offset-only value)

    uint32_t lastWater      = configMgr.config().lastWaterEpoch;
    uint32_t forceThreshold = (uint32_t)configMgr.config().thirstForceMinutes * 60u;
    uint32_t now32          = (uint32_t)utc;
    uint32_t elapsed;
    if (lastWater == 0)          elapsed = forceThreshold;   // never watered → immediately at the force deadline
    else if (now32 >= lastWater) elapsed = now32 - lastWater;
    else                         elapsed = 0;                 // NTP clock step back → treat as just watered

    if (elapsed >= forceThreshold) {
        cat.thirst   = CatThirst::Thirsty;
        dirty.animal = true;
        return;
    }

    unsigned long now = millis();
    if (now - cat.lastThirstCheck < THIRST_CHECK_INTERVAL_MS) return;
    cat.lastThirstCheck = now;

    if ((int)random(1000) < THIRST_TRIGGER_PER_MILLE) {
        cat.thirst   = CatThirst::Thirsty;
        dirty.animal = true;
    }
}

// ── Sleep window ──────────────────────────────────────────────────────────────
static bool isInSleepWindow(int nowMinutes) {
    int bed  = configMgr.config().sleepBedMinutes;
    int wake = configMgr.config().sleepWakeMinutes;
    if (bed == wake) return false;               // degenerate: treat as "sleep disabled"
    if (bed < wake) return nowMinutes >= bed && nowMinutes < wake;   // same-day window
    return nowMinutes >= bed || nowMinutes < wake;                   // wraps midnight
}

// ── Flash sales (DIY-79) ─────────────────────────────────────────────────────
// Sale windows used to be a compile-time table (see DIY-54's history on why they're
// absolute start/end instants, not a recurring daily check). DIY-59/DIY-79 move that table
// server-side into cat-buddy-api (compton-apps repo) so a sale can be scheduled without a
// firmware release — the device polls GET /flash-sale/current on
// FLASH_SALE_POLL_INTERVAL_MS and caches the single active-or-upcoming sale it returns.
//
// The API response is `{ itemId, startAt, endAt }` (ISO-8601 UTC strings) — no price. Price
// stays a firmware-side concern because cat-buddy-api's scope (DIY-59) is deliberately just
// "what's on sale and when," not pricing policy. Any store item (cat color, stuffy, blanket,
// room theme, accessory, right-arm slot) can go on sale just by matching its `id` — see every
// flashSalePrice() call site below — at a flat FLASH_SALE_DISCOUNT_PERCENT off that item's own
// listed cost, so there's no per-item price table to keep in sync as new items are added.
//
// Only one sale is ever expected to be active at a time, matching the old table's assumption.
static constexpr uint32_t FLASH_SALE_DISCOUNT_PERCENT = 50;

struct FlashSaleState {
    bool valid = false;      // true once a poll has successfully populated an active sale
    char itemId[32] = {0};
    int64_t start   = 0;     // YYYYMMDDHHMM, same scheme as flashSaleNow() below
    int64_t end     = 0;
};
static FlashSaleState currentFlashSale;
unsigned long lastFlashSalePoll = 0;

// Surfaced on /config/admin/flashsale so a local dev/test setup (see below) doesn't have to guess
// why nothing happened — mirrors lastUpdateCheckFailed/lastUpdateCheckSkipped's role for OTA.
enum class FlashSalePollStatus { NeverPolled, Ok, NoActiveSale, Failed, SkippedNoCaCert, SkippedNoUrl, SkippedUnknownItem };
static FlashSalePollStatus lastFlashSalePollStatus = FlashSalePollStatus::NeverPolled;
static String lastFlashSalePollDetail;  // human-readable extra info: HTTP code, parse error, item id
static int lastFlashSalePollHttpCode = 0;  // 0 = no request was actually made (e.g. skipped)
static String lastFlashSalePollRawBody;    // raw HTTP response body, verbatim, for the /config/admin/flashsale page

#ifdef CAT_BUDDY_API_CA_CERT
#define CAT_BUDDY_HAS_CA_CERT 1
#else
#define CAT_BUDDY_HAS_CA_CERT 0
#endif

// Self-contained (fetches its own local time) so it can be called from the store HTTP
// handlers as well as loop(), not just places that already have nowMinutes in scope.
// Returns -1 if NTP hasn't synced yet.
static int64_t flashSaleNow() {
    time_t epoch = ntpClient.getEpochTime();
    time_t utcCheck = epoch - (time_t)configMgr.config().utcOffsetSeconds;
    if (utcCheck <= 1000000000) return -1;  // not NTP-synced yet — sanity check, matches loop()'s
    struct tm* t = localtime(&epoch);
    return (int64_t)(t->tm_year + 1900) * 100000000LL
         + (int64_t)(t->tm_mon + 1)     * 1000000LL
         + (int64_t)t->tm_mday          * 10000LL
         + (int64_t)t->tm_hour          * 100LL
         + (int64_t)t->tm_min;
}

// Days-since-epoch for a UTC calendar date (Howard Hinnant's civil_from_days, reversed) —
// used instead of timegm(), which this Arduino/ESP32 toolchain doesn't provide.
static time_t utcTmToEpoch(int year, int mon, int day, int hour, int min, int sec) {
    int y = year - (mon <= 2 ? 1 : 0);
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long days = era * 146097L + (long)doe - 719468L;
    return (time_t)days * 86400L + (time_t)hour * 3600L + (time_t)min * 60L + (time_t)sec;
}

// Converts a UTC ISO-8601 timestamp from the API ("2026-07-21T18:00:00.000Z" or without
// millis) into the same local YYYYMMDDHHMM int64 scheme flashSaleNow() produces, applying the
// device's configured UTC offset the same way. Returns -1 on parse failure.
static int64_t parseIso8601ToLocalStamp(const char* iso) {
    if (!iso || !iso[0]) return -1;
    int year, mon, day, hour, min, sec;
    if (sscanf(iso, "%d-%d-%dT%d:%d:%d", &year, &mon, &day, &hour, &min, &sec) != 6) return -1;

    time_t utcEpoch = utcTmToEpoch(year, mon, day, hour, min, sec);
    if (utcEpoch <= 0) return -1;

    time_t localEpoch = utcEpoch + (time_t)configMgr.config().utcOffsetSeconds;
    struct tm* lt = localtime(&localEpoch);
    return (int64_t)(lt->tm_year + 1900) * 100000000LL
         + (int64_t)(lt->tm_mon + 1)     * 1000000LL
         + (int64_t)lt->tm_mday          * 10000LL
         + (int64_t)lt->tm_hour          * 100LL
         + (int64_t)lt->tm_min;
}

// ── Store combos (COM-507) ────────────────────────────────────────────────────
// A combo sells several existing store items in one purchase, at a discount on their combined
// price. It's a buying shortcut, not an item: buying one just sets each item's existing owned
// bit (or rightArmSlotUnlocked), so it adds no save-file state. Items are listed by store id and
// resolved at runtime; assertCombosValid() checks at boot that each one is a purchasable,
// non-seasonal, cost > 0 store item (so never a theme-week exclusive) and that `price` is below
// the items' full price. A combo you partly own charges the same discount on just the missing
// items (comboPrice()). Combo ids share the store id space, so a flash sale can target a combo,
// but a sale on one of its items doesn't change the combo's price.
//
// A `christmas` combo (COM-637) is the exception to the non-seasonal rule: it holds only
// December-only Christmas items (CHRISTMAS_STORE_ITEMS[]) and, like them, is listed, buyable and
// open to a flash sale only while isChristmasStoreOpen() (see isComboOnSale()).
struct StoreCombo {
    const char* id;
    const char* label;
    uint32_t price;               // the combo price with none of its items owned
    const char* const* items;     // store item ids
    uint8_t itemCount;
    bool christmas;               // December-only, holding only Christmas store items
};
static constexpr const char* COMBO_COZY_STARTER[]   = {"teddy", "cream", "bow_cream", "amber"};
static constexpr const char* COMBO_PRETTY_IN_PINK[] = {"pink", "bow_hot_pink", "sunglasses_pink", "hot_pink_blanket", "flamingo_pink_room"};
static constexpr const char* COMBO_WINTER_DAY[]     = {"snowman", "baby_blue", "bow_baby_blue", "clear_sky"};
static constexpr const char* COMBO_POKEMON_PALS[]   = {"pikachu", "eevee"};
static constexpr const char* COMBO_EEVEELUTION_TRIO[] = {"eevee", "sylveon", "umbreon"};
// Includes the Right Arm Slot because the wand can't be held without it.
static constexpr const char* COMBO_WIZARDS_KIT[]    = {"sorting_hat", "hogwarts_crest", "magic_wand", "right_arm_slot", "hogwarts_night"};
static constexpr const char* COMBO_CHRISTMAS[]      = {"cozy_fireplace", "reindeer_antlers", "candy_cane_glasses", "reindeer"};
#define COMBO_ITEMS(a) a, (uint8_t)(sizeof(a) / sizeof(a[0]))
static constexpr StoreCombo STORE_COMBOS[] = {
    {"combo_cozy_starter",   "Cozy Starter",    150, COMBO_ITEMS(COMBO_COZY_STARTER), false},    // full 190
    {"combo_pretty_in_pink", "Pretty in Pink",  225, COMBO_ITEMS(COMBO_PRETTY_IN_PINK), false},  // full 280
    {"combo_winter_day",     "Winter Day",      350, COMBO_ITEMS(COMBO_WINTER_DAY), false},      // full 440
    {"combo_pokemon_pals",   "Pok\xC3\xA9mon Pals", 480, COMBO_ITEMS(COMBO_POKEMON_PALS), false},  // full 600
    {"combo_eeveelution_trio", "Eeveelution Trio", 720, COMBO_ITEMS(COMBO_EEVEELUTION_TRIO), false},  // full 900
    {"combo_wizards_kit",    "Wizard's Kit",   1080, COMBO_ITEMS(COMBO_WIZARDS_KIT), false},     // full 1350
    {"combo_christmas",      "Christmas Bundle", 520, COMBO_ITEMS(COMBO_CHRISTMAS), true},     // full 650, December only
};
#undef COMBO_ITEMS
static constexpr int STORE_COMBO_COUNT = sizeof(STORE_COMBOS) / sizeof(STORE_COMBOS[0]);
// The largest combo's item count, which sizes purchaseCombo()'s rollback list. Recursive so it
// stays a C++11 constant expression.
static constexpr int maxComboItemsFrom(int i) {
    return i >= STORE_COMBO_COUNT ? 0
         : STORE_COMBOS[i].itemCount > maxComboItemsFrom(i + 1) ? STORE_COMBOS[i].itemCount : maxComboItemsFrom(i + 1);
}
static constexpr int STORE_COMBO_MAX_ITEMS = maxComboItemsFrom(0);

// Shared with assertStoreIdsUnique() below and fetchFlashSale()'s unknown-item guard — collects
// every purchasable store item's id (every catalog's id column, the one non-catalog item,
// "right_arm_slot", and every combo id) into `ids`, which the caller must size to at least `cap` entries. Returns
// the count written. `cap` is checked on every write rather than trusted from the caller — every
// call site below sizes its buffer via STORE_ITEM_ID_COUNT, which is kept in sync by
// construction (it's the same catalog counts summed here), but if a future catalog is added or
// grown without updating it, this halts immediately instead of silently overrunning the
// caller's stack buffer.
// The Advent calendar's store and flash-sale id (COM-655). It isn't in a catalog, so it's pushed
// on its own below, like "right_arm_slot".
static constexpr char ADVENT_CALENDAR_ID[] = "advent_calendar";
static constexpr int STORE_ITEM_ID_COUNT = CAT_COLOR_COUNT + ACCESSORY_COUNT + GLASSES_COUNT + BADGE_COUNT + STUFFY_COUNT + TOY_COUNT + BLANKET_COLOR_COUNT + ROOM_THEME_COUNT + STRIP_COLOR_COUNT + 1 + STORE_COMBO_COUNT + 1;
static int collectStoreItemIds(const char** ids, int cap) {
    int n = 0;
    auto push = [&](const char* id) {
        if (n >= cap) {
            Serial.println("FATAL: collectStoreItemIds() overran its capacity — a catalog was added/grown without updating STORE_ITEM_ID_COUNT");
            Serial.flush();
            abort();
        }
        ids[n++] = id;
    };
    for (int i = 0; i < CAT_COLOR_COUNT; i++) push(CAT_COLORS[i].id);
    for (int i = 0; i < ACCESSORY_COUNT; i++) push(ACCESSORIES[i].id);
    for (int i = 0; i < GLASSES_COUNT; i++) push(GLASSES[i].id);
    for (int i = 0; i < BADGE_COUNT; i++) push(BADGES[i].id);
    for (int i = 0; i < STUFFY_COUNT; i++) push(STUFFIES[i].id);
    for (int i = 0; i < TOY_COUNT; i++) push(TOYS[i].id);
    for (int i = 0; i < BLANKET_COLOR_COUNT; i++) push(BLANKET_COLORS[i].id);
    for (int i = 0; i < ROOM_THEME_COUNT; i++) push(ROOM_THEMES[i].id);
    for (int i = 0; i < STRIP_COLOR_COUNT; i++) push(STRIP_COLORS[i].id);
    push("right_arm_slot");
    for (int i = 0; i < STORE_COMBO_COUNT; i++) push(STORE_COMBOS[i].id);
    push(ADVENT_CALENDAR_ID);
    return n;
}

// True if `id` matches some real, purchasable store item — used by fetchFlashSale() to reject a
// flash sale for an item id that doesn't exist (typo, removed item, catalog drift) rather than
// letting the device show an active "SALE!" flash for an item that can never actually go on
// sale (flashSalePrice() would never match it either, so the sale would silently do nothing
// while still visually announcing itself). Seasonal items only count while they're on sale, since
// the store doesn't list them otherwise: Haunted Pumpkin Patch in October (COM-503), the
// Christmas items and Christmas Bundle in December (COM-637), and the Advent calendar from
// Nov 15 to Dec 24 (COM-655).
static bool isSeasonalItemIdOffSale(const char* id);
static bool isKnownStoreItemId(const char* id) {
    if (isSeasonalItemIdOffSale(id)) return false;
    const char* ids[STORE_ITEM_ID_COUNT];
    int n = collectStoreItemIds(ids, STORE_ITEM_ID_COUNT);
    for (int i = 0; i < n; i++) {
        if (strcmp(ids[i], id) == 0) return true;
    }
    return false;
}

// Polls cat-buddy-api for the current flash sale and refreshes currentFlashSale. A 404 (no
// active sale right now) is expected, not an error, and clears currentFlashSale.valid — same
// "fail open, don't crash" posture as the OTA check elsewhere in this file. A network/parse
// failure leaves currentFlashSale as-is so a single flaky poll doesn't blank out a genuinely
// active sale; it'll retry next interval.
//
// TLS is required for an https:// URL — refuses to send the token rather than fall back to
// WiFiClientSecure::setInsecure() if no CA is pinned (see CAT_BUDDY_API_CA_CERT in Config.h).
// CAT_BUDDY_API_URL/TOKEN are build-time values (see Config.h + scripts/pio.sh) — a local
// apps/cyd-clock/.env (see .env.example, DIY-79) can override them to point a dev build at a
// plain http:// LAN cat-buddy-api instance, which skips TLS entirely; that's acceptable for a
// throwaway local dev token, not something a real prod deployment should ever use.
static void fetchFlashSale() {
    String url = CAT_BUDDY_API_URL;
    if (!url.length()) {
        lastFlashSalePollStatus = FlashSalePollStatus::SkippedNoUrl;
        lastFlashSalePollHttpCode = 0;
        lastFlashSalePollRawBody = "";
        return;
    }
    String token = CAT_BUDDY_API_TOKEN;
    bool isHttps = url.startsWith("https://");

    WiFiClientSecure secureClient;
    WiFiClient plainClient;
    HTTPClient http;
    bool began = false;

    if (isHttps) {
#if CAT_BUDDY_HAS_CA_CERT
        secureClient.setCACert(CAT_BUDDY_API_CA_CERT);
        began = http.begin(secureClient, url);
#else
        lastFlashSalePollStatus = FlashSalePollStatus::SkippedNoCaCert;
        lastFlashSalePollHttpCode = 0;
        lastFlashSalePollRawBody = "";
        static bool warnedNoCaCert = false;
        if (!warnedNoCaCert) {
            Serial.println("flash-sale poll: skipped, https:// URL but no CA pinned (see Config.h, DIY-79) — use a local http:// override to test");
            warnedNoCaCert = true;
        }
        return;
#endif
    } else {
        began = http.begin(plainClient, url);
    }
    if (!began) {
        lastFlashSalePollStatus = FlashSalePollStatus::Failed;
        lastFlashSalePollDetail = "begin() failed — check the URL";
        lastFlashSalePollHttpCode = 0;
        lastFlashSalePollRawBody = "";
        return;
    }

    http.addHeader("api-key", token);
    http.setTimeout(8000);

    int code = http.GET();
    // Captured regardless of outcome (including negative HTTPClient error codes, e.g.
    // connection refused/timeout) so /config/admin/flashsale can show exactly what happened, not
    // just a summary.
    lastFlashSalePollHttpCode = code;
    String body = code > 0 ? http.getString() : http.errorToString(code);
    lastFlashSalePollRawBody = body;
    http.end();

    if (code == 404) {
        currentFlashSale.valid = false;
        lastFlashSalePollStatus = FlashSalePollStatus::NoActiveSale;
        lastFlashSalePollDetail = "";
        return;
    }
    if (code != HTTP_CODE_OK) {
        Serial.printf("flash-sale poll failed: HTTP %d\n", code);
        lastFlashSalePollStatus = FlashSalePollStatus::Failed;
        lastFlashSalePollDetail = "HTTP " + String(code);
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, body);
    if (err) {
        Serial.printf("flash-sale poll: JSON parse failed: %s\n", err.c_str());
        lastFlashSalePollStatus = FlashSalePollStatus::Failed;
        lastFlashSalePollDetail = String("parse error: ") + err.c_str();
        return;
    }

    const char* itemId   = doc["itemId"]  | "";
    const char* startIso = doc["startAt"] | "";
    const char* endIso   = doc["endAt"]   | "";
    int64_t start = parseIso8601ToLocalStamp(startIso);
    int64_t end   = parseIso8601ToLocalStamp(endIso);
    if (!itemId[0] || start < 0 || end < 0) {
        Serial.println("flash-sale poll: malformed response, ignoring");
        lastFlashSalePollStatus = FlashSalePollStatus::Failed;
        lastFlashSalePollDetail = "malformed response (missing/unparseable itemId, startAt, or endAt)";
        return;
    }
    // Safety net (DIY-89 piggyback): the response parsed cleanly but names an item that doesn't
    // exist in any catalog. Unlike the failure paths above (network error, bad JSON), this is a
    // fully-formed, successfully-parsed response, so it's treated as authoritative rather than
    // left alone for a retry — explicitly invalidating currentFlashSale skips the sale outright
    // instead of leaving a stale sale active or showing a "SALE!" flash for an item that can
    // never actually discount (flashSalePrice() would never match it either).
    if (!isKnownStoreItemId(itemId)) {
        Serial.printf("flash-sale poll: unknown item id \"%s\", skipping sale\n", itemId);
        // Not FlashSalePollStatus::Failed — the poll itself succeeded (HTTP 200, valid JSON);
        // it just named an item that doesn't exist. Distinguishing the two keeps
        // /config/admin/flashsale from reporting a genuinely healthy poll as "failed".
        lastFlashSalePollStatus = FlashSalePollStatus::SkippedUnknownItem;
        lastFlashSalePollDetail = String("unknown item id: ") + itemId;
        currentFlashSale.valid = false;
        return;
    }

    strlcpy(currentFlashSale.itemId, itemId, sizeof(currentFlashSale.itemId));
    currentFlashSale.start = start;
    currentFlashSale.end   = end;
    currentFlashSale.valid = true;
    lastFlashSalePollStatus = FlashSalePollStatus::Ok;
    lastFlashSalePollDetail = String(itemId);
}

// True while the last-polled flash sale is both valid and inside its window — all badges and
// on-device "SALE!" indicators should gate on this rather than naming a specific sale. A sale on a
// seasonal item stops counting the moment its season ends (Jan 1 for the Christmas items, or
// Christmas Preview switched off), not at the next poll, which can be up to 15 minutes later.
static bool isFlashSaleActive() {
    if (!currentFlashSale.valid) return false;
    if (isSeasonalItemIdOffSale(currentFlashSale.itemId)) return false;
    int64_t now = flashSaleNow();
    if (now < 0) return false;
    return now >= currentFlashSale.start && now < currentFlashSale.end;
}

// Sale price for itemId if it's the one currently on sale, else defaultCost. Called from both
// the store-page renderer and the purchase handler so price can't drift between display and
// charge. Flat FLASH_SALE_DISCOUNT_PERCENT off defaultCost — works for any item's own cost
// without a per-item price table (see the comment above FLASH_SALE_DISCOUNT_PERCENT).
static uint32_t flashSalePrice(const char* itemId, uint32_t defaultCost) {
    if (!isFlashSaleActive() || strcmp(currentFlashSale.itemId, itemId) != 0) return defaultCost;
    uint32_t discounted = defaultCost * (100 - FLASH_SALE_DISCOUNT_PERCENT) / 100;
    return discounted > 0 ? discounted : 1;  // never free
}

// flashSalePrice() matches a sale's itemId against every store category independently, so
// two catalogs sharing an id string would both silently go on sale together. Walks
// collectStoreItemIds()'s combined id list and halts at boot if any duplicate is found —
// cheap O(n^2) over a handful of entries, run once at startup.
static void assertStoreIdsUnique() {
    const char* ids[STORE_ITEM_ID_COUNT];
    int n = collectStoreItemIds(ids, STORE_ITEM_ID_COUNT);

    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (strcmp(ids[i], ids[j]) == 0) {
                Serial.printf("FATAL: store item id \"%s\" is not unique across catalogs — flash sales match by id alone\n", ids[i]);
                Serial.flush();
                abort();
            }
        }
    }
}

// ── Theme weeks (DIY-108, COM-379, COM-636) ───────────────────────────────────────────
// Special theme weeks are entirely local/offline. Everything is evaluated against the device's
// own NTP-synced local clock (flashSaleNow()), with no network round trip and no cat-buddy-api
// dependency. This intentionally replaced an earlier design that polled a cat-buddy-api
// endpoint for the range (see DIY-108 history); the user decided against storing theme-week
// schedules server-side at all.
//
// Three themes exist, each hardcoded rather than driven by a generic table:
//   - "birthday" (DIY-108): the admin enters a date range on the device's 7-tap secret admin
//     page (/config/admin/themeweek), persisted as themeWeekBirthdayStartDate/EndDate.
//   - "halloween" (COM-379): fixed to Oct 24–31 inclusive every year, so it needs no setup.
//     The same admin page has an Auto/Preview/Off override (themeWeekHalloweenMode): Preview
//     forces the full Oct 31 look on any date for on-device checks, Off skips it.
//   - "christmas" (COM-636): fixed to Dec 1–26 inclusive every year, with presents under the
//     tree on Dec 25, and its own Auto/Preview/Off override (themeWeekChristmasMode) that works
//     the same way. Dec 1–26 doesn't cross New Year, so a plain MMDD range check is enough.
// Only one theme is ever applied at a time. When more than one is active, Birthday wins (it's a
// range someone scheduled on purpose; the others are automatic), then Halloween, then Christmas
// (their Auto windows never overlap, so that order only matters with Preview). See
// desiredThemeWeekKey().
//
// Each theme owns one exclusive entry in ACCESSORIES[], GLASSES[] and ROOM_THEMES[], never
// buyable (see the *_IDX_* constants beside each catalog). A future theme appends its entries
// to each catalog and gives each one a fixed *_IDX_* constant. The entry must be cost 0:
// store-purchasable means cost > 0 (isStoreAccessory()/isStoreGlasses()/isStoreRoomTheme()),
// because store items (the Sorting Hat, Hogwarts at Night, the December-only Christmas items)
// already sit after the exclusives. The theme also gets its own key, isXActive() check and
// themeWeekItems() branch.
static constexpr const char* THEME_WEEK_BIRTHDAY  = "birthday";
static constexpr const char* THEME_WEEK_HALLOWEEN = "halloween";
static constexpr const char* THEME_WEEK_CHRISTMAS = "christmas";

// themeWeekHalloweenMode values (ConfigManager), set from the admin page.
static constexpr uint8_t HALLOWEEN_MODE_AUTO    = 0;  // Oct 24–31 from the clock (default)
static constexpr uint8_t HALLOWEEN_MODE_PREVIEW = 1;  // forced on, including the Oct 31 ghost
static constexpr uint8_t HALLOWEEN_MODE_OFF     = 2;  // never applies

// Halloween's fixed window as MMDD, inclusive at both ends, plus the ghost day.
static constexpr int HALLOWEEN_START_MMDD = 1024;
static constexpr int HALLOWEEN_END_MMDD   = 1031;
static constexpr int HALLOWEEN_DAY_MMDD   = 1031;

// themeWeekChristmasMode values (ConfigManager): the same Auto/Preview/Off scheme as Halloween.
static constexpr uint8_t CHRISTMAS_MODE_AUTO    = 0;  // Dec 1–26 from the clock (default)
static constexpr uint8_t CHRISTMAS_MODE_PREVIEW = 1;  // forced on, including the Dec 25 presents
static constexpr uint8_t CHRISTMAS_MODE_OFF     = 2;  // never applies

// Christmas's fixed window as MMDD, inclusive at both ends, plus the presents day.
static constexpr int CHRISTMAS_START_MMDD = 1201;
static constexpr int CHRISTMAS_END_MMDD   = 1226;
static constexpr int CHRISTMAS_DAY_MMDD   = 1225;

// Adds one calendar day to a YYYYMMDD date-only int (e.g. 20260831 -> 20260901) — used to turn
// an inclusive admin-picked end date into the exclusive end-of-day boundary
// isBirthdayWeekActive() compares against. Pure calendar-digit arithmetic: utcTmToEpoch() is used
// only as a scratch epoch to get correct month/year rollover (via gmtime()), not as any real
// UTC conversion — same trick parseIso8601ToLocalStamp() uses elsewhere for a different reason.
static int32_t addOneCalendarDay(int32_t yyyymmdd) {
    int y = yyyymmdd / 10000, mo = (yyyymmdd / 100) % 100, d = yyyymmdd % 100;
    time_t t = utcTmToEpoch(y, mo, d, 0, 0, 0) + 86400;
    struct tm* g = gmtime(&t);
    return (int32_t)(g->tm_year + 1900) * 10000 + (int32_t)(g->tm_mon + 1) * 100 + (int32_t)g->tm_mday;
}

// True while a birthday range is configured (both dates non-zero) and the device's current
// local date/time falls inside it — active for the whole of both the start and end date,
// inclusive. Expands the stored YYYYMMDD dates into the packed-decimal YYYYMMDDHHMM scheme
// flashSaleNow() produces (start at 00:00, end at 00:00 of the day *after* the picked end
// date, i.e. an exclusive boundary) and compares directly — no timezone conversion at all,
// since both sides are always the device's own local wall clock (the same clock/timezone the
// on-screen time already uses).
static bool isBirthdayWeekActive() {
    int32_t startDate = configMgr.config().themeWeekBirthdayStartDate;
    int32_t endDate   = configMgr.config().themeWeekBirthdayEndDate;
    if (startDate == 0 || endDate == 0) return false;
    int64_t start = (int64_t)startDate * 10000;                    // 00:00 of the start date
    int64_t end   = (int64_t)addOneCalendarDay(endDate) * 10000;   // 00:00 of the day after the end date
    int64_t now = flashSaleNow();
    if (now < 0) return false;
    return now >= start && now < end;
}

/**
 * Today's local month and day as MMDD (e.g. 1031), from the same local clock as the
 * on-screen time.
 *
 * @return MMDD, or -1 while the clock hasn't NTP-synced yet.
 */
static int localTodayMmdd() {
    int64_t now = flashSaleNow();
    if (now < 0) return -1;
    return (int)((now / 10000) % 10000);
}

/**
 * Whether the Halloween theme week should be applied right now, ignoring any Birthday
 * overlap (desiredThemeWeekKey() resolves that). Auto means Oct 24 00:00 up to Nov 1 00:00
 * local time, every year. Preview is always on and Off is always off.
 *
 * @return true while Halloween is active.
 */
static bool isHalloweenWeekActive() {
    uint8_t mode = configMgr.config().themeWeekHalloweenMode;
    if (mode == HALLOWEEN_MODE_OFF) return false;
    if (mode == HALLOWEEN_MODE_PREVIEW) return true;
    int mmdd = localTodayMmdd();
    return mmdd >= HALLOWEEN_START_MMDD && mmdd <= HALLOWEEN_END_MMDD;
}

/**
 * Whether the Haunted Night backdrop should include the Oct 31 ghost: on Halloween day itself
 * in Auto mode, or at any time in Preview mode so the full look can be checked on-device.
 * It's only ever visible while Haunted Night is equipped, which needs the theme applied.
 *
 * @return true when drawHauntedNightBackground() should draw the ghost.
 */
static bool isHalloweenGhostShown() {
    uint8_t mode = configMgr.config().themeWeekHalloweenMode;
    if (mode == HALLOWEEN_MODE_PREVIEW) return true;
    return mode == HALLOWEEN_MODE_AUTO && localTodayMmdd() == HALLOWEEN_DAY_MMDD;
}

/**
 * Whether the Christmas theme week should be applied right now, ignoring any Birthday overlap
 * (desiredThemeWeekKey() resolves that). Auto means Dec 1 00:00 up to Dec 27 00:00 local time,
 * every year. Preview is always on and Off is always off.
 *
 * @return true while Christmas is active.
 */
static bool isChristmasWeekActive() {
    uint8_t mode = configMgr.config().themeWeekChristmasMode;
    if (mode == CHRISTMAS_MODE_OFF) return false;
    if (mode == CHRISTMAS_MODE_PREVIEW) return true;
    int mmdd = localTodayMmdd();
    return mmdd >= CHRISTMAS_START_MMDD && mmdd <= CHRISTMAS_END_MMDD;
}

/**
 * Whether the backdrops with a Christmas tree should include the presents beside it: on Dec 25 in
 * Auto mode, or at any time in Preview mode, like isHalloweenGhostShown().
 *
 * @return true when drawChristmasTreeScene() and drawMantelTree() should draw the presents.
 */
static bool isChristmasPresentsShown() {
    uint8_t mode = configMgr.config().themeWeekChristmasMode;
    if (mode == CHRISTMAS_MODE_PREVIEW) return true;
    return mode == CHRISTMAS_MODE_AUTO && localTodayMmdd() == CHRISTMAS_DAY_MMDD;
}

/**
 * Whether the store sells Haunted Pumpkin Patch right now (COM-503), the first limited-time store
 * item: all of October local time, or at any time while the Halloween theme week is in Preview
 * mode so it can be checked on-device. Only buying is limited; an owned copy stays equippable all
 * year, since the dressing room and equip handler never consult this.
 *
 * @return true in October (or Preview), false otherwise or while the clock hasn't NTP-synced yet.
 */
static bool isPumpkinPatchOnSale() {
    if (configMgr.config().themeWeekHalloweenMode == HALLOWEEN_MODE_PREVIEW) return true;
    int mmdd = localTodayMmdd();
    return mmdd >= 1001 && mmdd <= 1031;
}

/**
 * Whether the store sells the December-only Christmas items and the Christmas Bundle right now
 * (COM-637, see CHRISTMAS_STORE_ITEMS[]): all of December local time, or at any time while the
 * Christmas theme week (COM-636) is in Preview mode so they can be checked on-device. Like
 * isPumpkinPatchOnSale(), only buying is limited: owned items stay equippable all year. The theme
 * week's Off mode doesn't close the store, since these are bought, not handed out.
 *
 * @return true in December (or Preview), false otherwise or while the clock hasn't NTP-synced yet.
 */
static bool isChristmasStoreOpen() {
    if (configMgr.config().themeWeekChristmasMode == CHRISTMAS_MODE_PREVIEW) return true;
    int mmdd = localTodayMmdd();
    return mmdd >= 1201 && mmdd <= 1231;
}

/**
 * Whether Cozy Fireplace shows its mantel tree instead of the wreath (COM-883): all of December or
 * in Christmas Preview, the same window as the Christmas store. It needs no Advent calendar; the
 * tree just has lights without one.
 *
 * @return true when drawCozyFireplaceBackground() should draw the tree.
 */
static bool isMantelTreeShown() { return isChristmasStoreOpen(); }

// ── Advent calendar (COM-655) ─────────────────────────────────────────────────────────
// A one-year legendary store item: one door a day from Dec 1 to 25. The schedule and date math
// are in AdventCalendar.h and the on-device screen in AdventCalendarUi.h; this file holds the
// glue: the date and Preview gates here, rewards and gift picks next to the store helpers, the
// store row and purchase in the store handlers, the admin block on the theme-week page, and the
// touch/loop hooks. It isn't a catalog entry, so it has no ItemCategory or owned bitmask:
// ConfigManager's adventYear says which year it was bought for. Its store id,
// ADVENT_CALENDAR_ID, is defined with collectStoreItemIds() above.

static bool isChristmasPreview() {
    return configMgr.config().themeWeekChristmasMode == CHRISTMAS_MODE_PREVIEW;
}

/**
 * Today's local year, from the same local clock as the on-screen time.
 *
 * @return The year, or -1 while the clock hasn't NTP-synced yet.
 */
static int localYear() {
    int64_t now = flashSaleNow();
    return now < 0 ? -1 : (int)(now / 100000000LL);
}

// Owned exactly while adventYear is this local year, so it lapses on its own on Jan 1.
static bool ownsAdventCalendar() {
    int year = localYear();
    return year > 0 && configMgr.config().adventYear == year;
}

/**
 * Whether the store sells the Advent calendar right now: Nov 15 to Dec 24 local time, or at any
 * time in Christmas Preview (once the clock is synced, since a purchase records the year).
 * Ownership isn't part of this: an owner sees the row as Owned, like any other item.
 *
 * @return true while it's on sale.
 */
static bool isAdventCalendarOnSale() {
    if (isChristmasPreview()) return localYear() > 0;
    return advent::isSaleDate(localTodayMmdd());
}

// The highest door that may be opened right now (0 = none). See advent::todayDoor().
static int adventTodayDoor() {
    return advent::todayDoor(ownsAdventCalendar(), localTodayMmdd(), isChristmasPreview(),
                             configMgr.config().adventPreviewDay);
}

static uint32_t adventHostOpenedMask() {
    return configMgr.config().adventOpened;
}

// The room's gift icon shows whenever the calendar can be opened: owned and in December (or in
// Preview), so opened doors can always be looked at again. It pulses only while a door is waiting
// (adventDoorWaiting()). It's hidden in the sleep window (the peek scene is for the sleeping cat;
// its taps don't reach the care buttons either) and during the level-up fireworks, which own
// the whole screen and would paint over the calendar.
static bool adventIconShown() {
    if (asleep || peekingAsleep || fireworks.active) return false;
    return adventTodayDoor() > 0;
}

static bool adventDoorWaiting() {
    return advent::anyOpenable(configMgr.config().adventOpened, adventTodayDoor());
}

/**
 * Picks which theme week should be applied right now. Birthday wins over Halloween and
 * Christmas, so a birthday scheduled inside Oct 24–31 or Dec 1–26 shows for its own days, and
 * the fixed-date theme takes over for whatever's left of its window. Halloween beats Christmas,
 * which only matters when Christmas is in Preview during Halloween.
 *
 * @return THEME_WEEK_BIRTHDAY, THEME_WEEK_HALLOWEEN, THEME_WEEK_CHRISTMAS, or "" for none.
 */
static const char* desiredThemeWeekKey() {
    if (isBirthdayWeekActive()) return THEME_WEEK_BIRTHDAY;
    if (isHalloweenWeekActive()) return THEME_WEEK_HALLOWEEN;
    if (isChristmasWeekActive()) return THEME_WEEK_CHRISTMAS;
    return "";
}

// One theme week's exclusive catalog entries, as indices into ACCESSORIES[]/GLASSES[]/ROOM_THEMES[].
struct ThemeWeekItems { int accessory, glasses, roomTheme; };

/**
 * Looks up the exclusive cosmetics that belong to a theme-week key.
 *
 * @param key A THEME_WEEK_* key, e.g. the persisted activeThemeWeekKey.
 * @param out Filled with that theme's catalog indices on success.
 * @return false for an unknown key, e.g. one written by a newer firmware's backup.
 */
static bool themeWeekItems(const String& key, ThemeWeekItems& out) {
    if (key == THEME_WEEK_BIRTHDAY) {
        out = {ACCESSORY_IDX_PARTY_HAT, GLASSES_IDX_BALLOON, ROOM_THEME_IDX_BIRTHDAY};
        return true;
    }
    if (key == THEME_WEEK_HALLOWEEN) {
        out = {ACCESSORY_IDX_WITCH_HAT, GLASSES_IDX_CANDY_CORN, ROOM_THEME_IDX_HAUNTED_NIGHT};
        return true;
    }
    if (key == THEME_WEEK_CHRISTMAS) {
        out = {ACCESSORY_IDX_SANTA_HAT, GLASSES_IDX_CHRISTMAS_TREE, ROOM_THEME_IDX_CHRISTMAS};
        return true;
    }
    return false;
}

/**
 * Grants and force-equips one theme week's exclusive hat, glasses and room theme, and records
 * `key` as activeThemeWeekKey. Called once per transition by checkThemeWeekTransition(), only
 * when nothing is applied: a switch between themes reverts the old one first. It snapshots the
 * room theme the user had equipped beforehand (preThemeWeekRoomTheme), so
 * revertThemeWeekCosmetics() can restore it if the theme-week backdrop is still on at the end.
 *
 * @param key THEME_WEEK_BIRTHDAY, THEME_WEEK_HALLOWEEN or THEME_WEEK_CHRISTMAS.
 */
static void applyThemeWeekCosmetics(const char* key) {
    ThemeWeekItems items;
    if (!themeWeekItems(key, items)) return;

    configMgr.config().preThemeWeekRoomTheme = configMgr.config().equippedRoomTheme;

    configMgr.config().ownedAccessories |= (1 << items.accessory);
    configMgr.config().equippedAccessory = items.accessory;
    configMgr.config().ownedGlasses |= (1 << items.glasses);
    configMgr.config().equippedGlasses = items.glasses;
    configMgr.config().ownedRoomThemes |= (1 << items.roomTheme);
    configMgr.config().equippedRoomTheme = items.roomTheme;

    configMgr.config().activeThemeWeekKey = key;
    configMgr.save();
    dirty.animal = true;
    dirty.animalBg = true;  // the newly-equipped room theme changes the backdrop
}

/**
 * Force-removes the currently applied theme week's exclusive cosmetics and restores the
 * pre-theme-week room theme. Called once when a theme week ends, or just before switching to
 * another one. Only clears the owned bits: equippedAccessory/equippedGlasses are left as-is,
 * since equippedAccessoryIndex()/equippedGlassesIndex() already fall back gracefully once the
 * owned bit clears (see their "owned bit not set" branch). The room theme is the one exception
 * that needs an explicit restore, since its fallback would pick "lowest owned theme" rather
 * than "what the user had before". It's only restored while the theme-week backdrop is still
 * equipped: if the user switched to another theme they own during the week, that pick stays.
 * An unknown key (from a newer firmware's backup) still
 * restores the room theme and clears the key, so the device can't get stuck in that state.
 */
static void revertThemeWeekCosmetics() {
    ThemeWeekItems items;
    bool known = themeWeekItems(configMgr.config().activeThemeWeekKey, items);
    if (known) {
        configMgr.config().ownedAccessories &= ~(1 << items.accessory);
        configMgr.config().ownedGlasses &= ~(1 << items.glasses);
        configMgr.config().ownedRoomThemes &= ~(1 << items.roomTheme);
    }

    // Restore the snapshot only while the theme-week backdrop is still on. A room theme the user
    // picked during the week (e.g. Haunted Pumpkin Patch, bought in October, COM-503) stays.
    if (!known || configMgr.config().equippedRoomTheme == items.roomTheme) {
        configMgr.config().equippedRoomTheme = configMgr.config().preThemeWeekRoomTheme;
    }
    configMgr.config().preThemeWeekRoomTheme = EQUIP_NONE;
    configMgr.config().activeThemeWeekKey = "";
    configMgr.save();
    dirty.animal = true;
    dirty.animalBg = true;
}

// Compares desiredThemeWeekKey() against activeThemeWeekKey and fires revert/apply on a
// transition. A switch (Birthday ending mid-Halloween, or a birthday scheduled inside it) is a
// revert followed by an apply: the revert restores the original room theme first, so the
// apply re-snapshots that original and not the outgoing theme's backdrop. Pure local-state
// comparison (no network), so it's cheap enough to call unconditionally from every loop()
// tick (see that call site). The admin page's handlers call it directly too, so a schedule or
// mode change takes effect on the very same request rather than waiting for the next tick.
//
// It also repaints the backdrop once when the Halloween ghost, the Christmas presents or Cozy
// Fireplace's mantel tree appear or disappear (local midnight going into and out of Oct 31 /
// Dec 25 / December, or a Preview toggle), since that change otherwise wouldn't redraw anything.
//
// Bails out entirely while the clock hasn't NTP-synced yet (flashSaleNow() < 0) rather than
// letting isBirthdayWeekActive()/isHalloweenWeekActive() report that as "inactive" — a device
// rebooting mid-theme-week would otherwise see a false "not active" on the first few ticks after boot (before sync),
// fire a premature revertThemeWeekCosmetics(), then re-apply moments later once the clock
// catches up. "Clock unknown" must mean "leave whatever's currently applied alone," not
// "treat the theme as over."
static void checkThemeWeekTransition() {
    if (flashSaleNow() < 0) return;
    const char* desired = desiredThemeWeekKey();
    const String& applied = configMgr.config().activeThemeWeekKey;
    if (applied != desired) {
        if (applied.length() > 0) revertThemeWeekCosmetics();
        if (desired[0] != '\0') applyThemeWeekCosmetics(desired);
    }

    static bool ghostShown = false;
    bool ghost = isHalloweenGhostShown();
    if (ghost != ghostShown) {
        ghostShown = ghost;
        if (equippedRoomThemeIndex() == ROOM_THEME_IDX_HAUNTED_NIGHT) dirty.animalBg = true;
    }
    // The backdrops with a tree, all of which show the presents and the Advent ornaments.
    const bool christmasTreeTheme = equippedRoomThemeIndex() == ROOM_THEME_IDX_CHRISTMAS ||
                                    equippedRoomThemeIndex() == ROOM_THEME_IDX_FROSTED_TREE ||
                                    equippedRoomThemeIndex() == ROOM_THEME_IDX_COZY_FIREPLACE;
    static bool presentsShown = false;
    bool presents = isChristmasPresentsShown();
    if (presents != presentsShown) {
        presentsShown = presents;
        if (christmasTreeTheme) dirty.animal = dirty.animalBg = true;
    }
    static bool mantelTreeShown = false;
    bool mantelTree = isMantelTreeShown();
    if (mantelTree != mantelTreeShown) {
        mantelTreeShown = mantelTree;
        if (equippedRoomThemeIndex() == ROOM_THEME_IDX_COZY_FIREPLACE) dirty.animal = dirty.animalBg = true;
    }
    // Advent ornaments (COM-655) depend on ownership, which needs the synced clock: a backdrop
    // painted before NTP synced at boot has none, so repaint once ownership or the opened doors
    // change (opening doors also repaints, via the calendar's close).
    static uint32_t ornamentState = 0;
    uint32_t ornaments = ownsAdventCalendar() ? (configMgr.config().adventOpened | (1u << 31)) : 0;
    if (ornaments != ornamentState) {
        ornamentState = ornaments;
        if (christmasTreeTheme) dirty.animal = dirty.animalBg = true;
    }
}

// Level-up fireworks — a full-screen takeover distinct from the small in-zone Celebrate
// animation (drawSparkles()/CatMood::Celebrate), reserved for the rarer, bigger moment of
// actually leveling up. Modeled on updateSleepScreen()'s full fillScreen() ownership below:
// this owns the whole 240x320 screen directly for FIREWORKS_DURATION_MS rather than going
// through the zone-scoped dirty flags, then hands the screen back via a forced full repaint.
struct FireworksBurst { int cx, cy; };
static constexpr FireworksBurst FIREWORKS_BURSTS[] = {
    { 60, 100}, {180, 130}, {120, 220},
};
static constexpr int FIREWORKS_BURST_N = 3;

static void triggerFireworks(uint32_t bonusPoints) {
    adventUi.close();  // the fireworks own the screen; loop() repaints everything once they end
    fireworks.active      = true;
    fireworks.since       = millis();
    fireworks.lastFrame   = 0;
    fireworks.frame       = 0;
    fireworks.bonusPoints = bonusPoints;
    tft.fillScreen(TFT_BLACK);
}

// Called every loop() iteration while fireworks.active; advances/draws a frame at most
// every FIREWORKS_FRAME_MS, and ends the takeover (forcing a full UI repaint) once
// FIREWORKS_DURATION_MS has elapsed. Takes its own fresh millis() reading rather than a
// timestamp from the caller — loop() captures `now` once at the top of the iteration,
// before handleTouch() runs, but triggerFireworks() (called from inside handleTouch(),
// via awardXp()) stamps fireworks.since with a *later* millis() value than that. Using
// the caller's stale `now` here made `now - fireworks.since` underflow (unsigned
// arithmetic) into a huge value on the very first check, ending the animation
// immediately after just the initial fillScreen() — the "one flash, no celebration" bug.
static void updateFireworksAnim() {
    unsigned long now = millis();
    if (now - fireworks.since > FIREWORKS_DURATION_MS) {
        fireworks.active = false;
        // Full clear + force every zone to repaint, same recovery used when the sleep
        // screen / setup prompt takeover ends.
        tft.fillScreen(TFT_BLACK);
        dirty.header = dirty.animal = dirty.strip = true;
        dirty.animalBg = true;
        return;
    }
    if (now - fireworks.lastFrame < FIREWORKS_FRAME_MS) return;
    fireworks.lastFrame = now;
    fireworks.frame++;

    tft.fillScreen(TFT_BLACK);  // redraw-over-black each tick — same cost as sparkle erase/redraw, at screen scale
    static const uint16_t burstColors[] = {TFT_YELLOW, TFT_CYAN, 0xFD20, TFT_GREEN, TFT_MAGENTA, TFT_RED};
    for (int b = 0; b < FIREWORKS_BURST_N; b++) {
        int cx = FIREWORKS_BURSTS[b].cx, cy = FIREWORKS_BURSTS[b].cy;
        uint16_t color = burstColors[(fireworks.frame + b * 2) % 6];
        int radius = 6 + ((fireworks.frame + b * 3) % 8) * 6;  // grows and cycles per burst
        tft.fillCircle(cx, cy, 3, color);
        for (int i = 0; i < 8; i++) {
            float angle = (i * 45.0f) * PI / 180.0f;
            int ex = cx + (int)(radius * cosf(angle));
            int ey = cy + (int)(radius * sinf(angle));
            tft.drawLine(cx, cy, ex, ey, color);
        }
    }

    if (fireworks.bonusPoints > 0 && (fireworks.frame % 2 == 0)) {
        char buf[24];
        snprintf(buf, sizeof(buf), "+%lu pts!", (unsigned long)fireworks.bonusPoints);
        uint16_t color = (fireworks.frame % 4 == 0) ? TFT_YELLOW : TFT_WHITE;
        tft.setTextColor(color, TFT_BLACK);
        tft.drawCentreString(buf, CX, 150, 4);
    }
}

struct SleepPos { int x, y; };
static constexpr SleepPos SLEEP_CLOCK_POS[] = {
    { 20,  60}, {100,  60}, { 20, 160}, {100, 160}, { 20, 250}, {100, 250},
};
static constexpr int SLEEP_CLOCK_POS_N = 6;

static void updateSleepScreen(unsigned long now) {
    static unsigned long nextMoveMs = 0;
    static uint8_t posIdx = 0;
    static bool hasDrawn = false;
    static int lastX = 0, lastY = 0, lastW = 0;

    if (!sleepScreenActive) {
        tft.fillScreen(TFT_BLACK);   // once per sleep session, not every frame
        sleepScreenActive = true;
        hasDrawn = false;
        nextMoveMs = 0;              // force immediate first draw
    }
    if (now >= nextMoveMs) {
        if (hasDrawn) {
            // Erase exactly what was drawn — text width varies with digit count (e.g.
            // "9:05" vs "12:34"), so a fixed-size erase rect can leave stray pixels behind.
            tft.fillRect(lastX - 4, lastY - 4, lastW + 8, 40, TFT_BLACK);
        }
        posIdx = (posIdx + 1) % SLEEP_CLOCK_POS_N;

        time_t epoch = ntpClient.getEpochTime();
        struct tm* t = localtime(&epoch);
        int h12 = t->tm_hour % 12; if (h12 == 0) h12 = 12;
        char buf[6];
        snprintf(buf, sizeof(buf), "%d:%02d", h12, t->tm_min);

        tft.setTextColor(C_SLEEP_DIM, TFT_BLACK);
        int x = SLEEP_CLOCK_POS[posIdx].x, y = SLEEP_CLOCK_POS[posIdx].y;
        tft.drawString(buf, x, y, 4);
        lastX = x;
        lastY = y;
        lastW = tft.textWidth(buf, 4);
        hasDrawn = true;
        nextMoveMs = now + random(10000, 15001);  // 10-15s cadence
    }
}

// ── Config web page ───────────────────────────────────────────────────────────

static const char CONFIG_STYLE[] PROGMEM = R"css(
*{box-sizing:border-box}
body{font-family:sans-serif;max-width:500px;margin:0 auto;padding:20px;background:#111;color:#ddd}
h2{margin-top:0}
h3{margin:20px 0 10px;font-size:1rem;color:#aaa;border-bottom:1px solid #333;padding-bottom:6px}
label{display:block;font-size:.82rem;color:#888;margin-bottom:2px}
input,select{display:block;width:100%;padding:8px;margin-bottom:14px;background:#1e1e1e;color:#ddd;border:1px solid #333;border-radius:5px}
.row{display:flex;gap:8px}
.row input{flex:1;margin-bottom:0}
button{padding:9px 16px;background:#0070f3;color:#fff;border:none;border-radius:5px;cursor:pointer}
button:hover{background:#005ec4}
.drop{margin:8px 0 14px;border:1px solid #333;border-radius:5px;max-height:200px;overflow-y:auto;display:none}
.city{padding:10px 12px;cursor:pointer;border-bottom:1px solid #222}
.city:hover,.city:focus{background:#1e1e1e;outline:none}
.city small{color:#666}
.banner{padding:10px;border-radius:5px;margin-bottom:14px}
.ok{background:#063}
.nav{display:block;width:100%;padding:16px;margin-bottom:14px;background:#1e1e1e;color:#ddd;border:1px solid #333;border-radius:8px;text-align:center;text-decoration:none;font-size:1.1rem}
.nav:hover{background:#262626}
.back{display:inline-block;margin-bottom:14px;color:#888;text-decoration:none;font-size:.85rem}
.back:hover{color:#ddd}
.balance{font-size:1.4rem;margin-bottom:14px}
.item{display:flex;justify-content:space-between;align-items:center;padding:14px;margin-bottom:10px;background:#1e1e1e;border:1px solid #333;border-radius:8px}
.item button{margin:0}
.pays{display:flex;flex-direction:column;gap:8px}
.pays button{width:100%}
.item button:disabled{background:#333;color:#777;cursor:not-allowed}
.owned{color:#4b6}
.err{background:#631}
.pick{display:flex;align-items:center;gap:8px;margin-bottom:8px;font-size:1rem;color:#ddd}
.pick input{display:inline-block;width:auto;margin:0}
.pick.disabled{color:#666}
.pick.disabled input{cursor:not-allowed}
.medal{width:64px;height:64px;border-radius:50%;display:flex;align-items:center;justify-content:center;
  font-size:1.6rem;font-weight:bold;color:#000;margin:0 auto 14px;box-shadow:inset 0 0 0 5px rgba(0,0,0,.25)}
)css";

// WiFiManager's own generated pages (root menu, wifi scan/connect, info, exit, the
// stock /update upload page) use its built-in light-blue theme by default. WiFiManager
// inserts setCustomHeadElement()'s HTML right after its own <style> block in <head>
// (see getHTTPHead() in WiFiManager.cpp), so CONFIG_STYLE's generic body/button/input
// selectors — same rules the /config/* pages use — win the cascade and restyle those
// pages to match, with no per-page duplication needed. Must be a persistent buffer:
// WiFiManager stores the raw `const char*` it's given, not a copy, so passing a
// temporary String's c_str() here would leave it pointing at freed memory.
static const String WM_CUSTOM_HEAD = "<style>" + String(FPSTR(CONFIG_STYLE)) + "</style>";

// Served at "/" once setup is complete — see handleRootPage()'s comment for why this
// exists instead of falling back to WiFiManager's own root menu. Mirrors the `menu[]`
// array passed to wm.setMenu() in runWiFiManager() (wifi/info/exit), plus a link into the
// Cat Control Panel itself.
static const char ROOT_MENU_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel</title>
<style>%%STYLE%%</style>
</head><body>
<h2>Cat Control Panel</h2>
<a class="nav" href="/config">Cat Control Panel</a>
<a class="nav" href="/wifi">Configure WiFi</a>
<a class="nav" href="/info">Info</a>
<a class="nav" href="/exit">Exit</a>
</body></html>
)html";

static const char CONFIG_HOME_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/">&larr; Main Menu</a>
<h2 id="ccpTitle">Cat Control Panel</h2>
<a class="nav" href="/config/cat">Cat</a>
<a class="nav" href="/config/city">City (weather &amp; timezone)</a>
<a class="nav" href="/config/store">Store</a>
<a class="nav" href="/config/dress">Dressing Room</a>
<a class="nav" href="/config/badges">Badges</a>
<a class="nav" href="/config/backup">Backup</a>
<a class="nav" href="/config/update">Firmware Update</a>
<a class="nav" id="adminNav" href="/config/admin" style="display:none">Admin</a>
<script>
// Hidden entry point: tap the "Cat Control Panel" heading 7 times in a row
// (no other tap in between) to reveal the Admin nav link. Same idiom as the
// Store page's cheat-code easter egg — resets on every page load.
(function(){
    var taps = 0;
    var title = document.getElementById('ccpTitle');
    var admin = document.getElementById('adminNav');
    document.addEventListener('click', function(e){
        if (e.target === title) {
            taps++;
            if (taps >= 7) { admin.style.display = 'block'; }
        } else {
            taps = 0;
        }
    });
})();
</script>
</body></html>
)html";

static const char CONFIG_ADMIN_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel &middot; Admin</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Admin</h2>
<a class="nav" href="/config/admin/flashsale">Flash Sale API</a>
<a class="nav" href="/config/admin/themeweek">Theme Week</a>
<a class="nav" href="/config/admin/advent">Advent calendar</a>
<a class="nav" href="/config/admin/coupons">Coupons</a>
</body></html>
)html";

static const char CONFIG_BADGES_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel &middot; Badges</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Badges</h2>
%%MSG%%
<div class="medal" style="background:%%MEDALCOLOR%%">%%LEVEL%%</div>
<p>Lifetime XP: <strong>%%XP%%</strong><br>
XP to next level: <strong>%%XPTONEXT%%</strong></p>
<p class="dim">This is lifetime experience, separate from your spendable Points balance
&mdash; visit the Store to see and spend Points.</p>
<p>Bonus: +%%BONUS%% points every %%INTERVAL%% levels.<br>
Milestones reached: <strong>%%MILESTONES%%</strong></p>

<h3>Danger Zone</h3>
<p>Resets your lifetime XP and level back to 0/1. This does not affect your spendable
Points balance or anything you've already bought in the Store. This cannot be undone.</p>
<form method="POST" action="/save-config/badges-reset">
<input type="text" name="confirm" placeholder="type reset to confirm">
<button type="submit" style="width:100%;margin-top:8px">Reset Badge Progress</button>
</form>

</body></html>
)html";

static const char CONFIG_SETUP_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Setup</title>
<style>%%STYLE%%</style>
</head><body>
<h2>Welcome!</h2>
%%MSG%%
<form method="POST" action="/save-config/setup">

<div id="step1">
<h3>Pick your cat's color</h3>
%%COLOR_OPTIONS%%
<button type="button" style="width:100%;margin-top:8px"
  onclick="document.getElementById('step1').style.display='none';document.getElementById('step2').style.display='block'">Next</button>
</div>

<div id="step2" style="display:none">
<h3>Name your cat</h3>
<label>Name</label>
<input name="name" id="name" maxlength="16" placeholder="Biscuit">
<button type="button" style="width:100%;margin-top:8px"
  onclick="document.getElementById('step2').style.display='none';document.getElementById('step3').style.display='block'">Next</button>
</div>

<div id="step3" style="display:none">
<h3>Weather location</h3>
<label>City search</label>
<div class="row">
<input id="wcs" placeholder="e.g. Paris, Toronto…" oninput="deb('w',this.value)">
<button type="button" onclick="search('w')">Search</button>
</div>
<div id="wres" class="drop"></div>
<label>Latitude</label>
<input name="lat" id="lat" value="%%LAT%%">
<label>Longitude</label>
<input name="lon" id="lon" value="%%LON%%">

<h3>Timezone (for clock)</h3>
<label>City search</label>
<div class="row">
<input id="tcs" placeholder="e.g. London, New York…" oninput="deb('t',this.value)">
<button type="button" onclick="search('t')">Search</button>
</div>
<div id="tres" class="drop"></div>
<label>UTC Offset (seconds)</label>
<input name="utc" id="utc" type="number" value="%%UTC%%">

<button type="submit" style="width:100%;margin-top:8px">Finish &amp; go to the store</button>
</div>

</form>
<script>
const tm={};
function deb(k,v){clearTimeout(tm[k]);if(v.length>1)tm[k]=setTimeout(()=>search(k),500)}
async function search(k){
  const q=document.getElementById(k+'cs').value.trim();
  if(!q)return;
  const el=document.getElementById(k+'res');
  el.style.display='block';el.innerHTML='<div class="city">Searching…</div>';
  try{
    const r=await fetch('https://geocoding-api.open-meteo.com/v1/search?name='+encodeURIComponent(q)+'&count=8&language=en&format=json');
    const d=await r.json();
    if(!d.results||!d.results.length){el.innerHTML='<div class="city">No results</div>';return;}
    el.innerHTML='';
    d.results.forEach(c=>{
      const div=document.createElement('div');
      div.className='city';div.tabIndex=0;
      const b=document.createElement('strong');b.textContent=c.name;div.appendChild(b);
      if(c.admin1){div.appendChild(document.createTextNode(', '+c.admin1));}
      const sm=document.createElement('small');sm.textContent=' '+c.country;div.appendChild(sm);
      const fn=()=>pick(k,c.latitude,c.longitude,c.timezone||'');
      div.addEventListener('click',fn);
      div.addEventListener('keydown',e=>{if(e.key==='Enter')fn();});
      el.appendChild(div);
    });
  }catch(e){el.innerHTML='<div class="city">Network error</div>';}
}
function utcFromTz(tz){
  try{
    const p=new Intl.DateTimeFormat('en',{timeZone:tz,timeZoneName:'longOffset'}).formatToParts(new Date());
    const s=p.find(x=>x.type==='timeZoneName').value;
    const m=s.match(/GMT([+-]?)(\d{2}):(\d{2})/);
    return m?(m[1]==='-'?-1:1)*(+m[2]*3600+ +m[3]*60):null;
  }catch(e){return null;}
}
function pick(k,lat,lon,tz){
  document.getElementById(k+'res').style.display='none';
  document.getElementById(k+'cs').value='';
  if(k==='w'){
    document.getElementById('lat').value=lat;
    document.getElementById('lon').value=lon;
  } else {
    const off=utcFromTz(tz);
    if(off!==null)document.getElementById('utc').value=off;
  }
}
</script>
</body></html>
)html";

static const char CONFIG_CAT_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Cat Config</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Cat</h2>
%%MSG%%
<form method="POST" action="/save-config/cat">

<h3>Cat hunger</h3>
<label>Minutes until hungry</label>
<input name="hunger" id="hunger" type="number" min="1" max="1440" value="%%HUNGER%%">

<h3>Cat boredom</h3>
<label>Minutes until bored</label>
<input name="boredom" id="boredom" type="number" min="1" max="1440" value="%%BOREDOM%%">

<h3>Cat health</h3>
<label>Minimum hours between sick events</label>
<input name="sickCooldown" id="sickCooldown" type="number" min="1" max="168" value="%%SICKCOOLDOWN%%">
<label>Force sick in N minutes (test only, 0 = off)</label>
<input name="forceSickMinutes" id="forceSickMinutes" type="number" min="0" max="1440" value="%%FORCESICK%%">
<label style="margin-top:-8px">%%FORCESICKSTATUS%%</label>

<h3>Cat thirst</h3>
<label>Force thirsty after N minutes without water</label>
<input name="thirstForceMinutes" id="thirstForceMinutes" type="number" min="1" max="1440" value="%%THIRSTFORCEMINUTES%%">
<label>Force thirsty in N minutes (test only, 0 = off)</label>
<input name="forceThirstMinutes" id="forceThirstMinutes" type="number" min="0" max="1440" value="%%FORCETHIRST%%">
<label style="margin-top:-8px">%%FORCETHIRSTSTATUS%%</label>

<h3>Cat sleep</h3>
<label>Bed time</label>
<input name="sleepBed" id="sleepBed" type="time" value="%%SLEEPBED%%">
<label>Wake time</label>
<input name="sleepWake" id="sleepWake" type="time" value="%%SLEEPWAKE%%">

<button type="submit" style="width:100%;margin-top:8px">Save</button>
</form>
</body></html>
)html";

static const char CONFIG_CITY_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · City Config</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>City</h2>
%%MSG%%
<form method="POST" action="/save-config/city">

<h3>Weather location</h3>
<label>City search</label>
<div class="row">
<input id="wcs" placeholder="e.g. Paris, Toronto…" oninput="deb('w',this.value)">
<button type="button" onclick="search('w')">Search</button>
</div>
<div id="wres" class="drop"></div>
<label>Latitude</label>
<input name="lat" id="lat" value="%%LAT%%">
<label>Longitude</label>
<input name="lon" id="lon" value="%%LON%%">

<h3>Timezone (for clock)</h3>
<label>City search</label>
<div class="row">
<input id="tcs" placeholder="e.g. London, New York…" oninput="deb('t',this.value)">
<button type="button" onclick="search('t')">Search</button>
</div>
<div id="tres" class="drop"></div>
<label>UTC Offset (seconds)</label>
<input name="utc" id="utc" type="number" value="%%UTC%%">

<button type="submit" style="width:100%;margin-top:8px">Save</button>
</form>
<script>
const tm={};
function deb(k,v){clearTimeout(tm[k]);if(v.length>1)tm[k]=setTimeout(()=>search(k),500)}
async function search(k){
  const q=document.getElementById(k+'cs').value.trim();
  if(!q)return;
  const el=document.getElementById(k+'res');
  el.style.display='block';el.innerHTML='<div class="city">Searching…</div>';
  try{
    const r=await fetch('https://geocoding-api.open-meteo.com/v1/search?name='+encodeURIComponent(q)+'&count=8&language=en&format=json');
    const d=await r.json();
    if(!d.results||!d.results.length){el.innerHTML='<div class="city">No results</div>';return;}
    el.innerHTML='';
    d.results.forEach(c=>{
      const div=document.createElement('div');
      div.className='city';div.tabIndex=0;
      const b=document.createElement('strong');b.textContent=c.name;div.appendChild(b);
      if(c.admin1){div.appendChild(document.createTextNode(', '+c.admin1));}
      const sm=document.createElement('small');sm.textContent=' '+c.country;div.appendChild(sm);
      const fn=()=>pick(k,c.latitude,c.longitude,c.timezone||'');
      div.addEventListener('click',fn);
      div.addEventListener('keydown',e=>{if(e.key==='Enter')fn();});
      el.appendChild(div);
    });
  }catch(e){el.innerHTML='<div class="city">Network error</div>';}
}
function utcFromTz(tz){
  try{
    const p=new Intl.DateTimeFormat('en',{timeZone:tz,timeZoneName:'longOffset'}).formatToParts(new Date());
    const s=p.find(x=>x.type==='timeZoneName').value;
    const m=s.match(/GMT([+-]?)(\d{2}):(\d{2})/);
    return m?(m[1]==='-'?-1:1)*(+m[2]*3600+ +m[3]*60):null;
  }catch(e){return null;}
}
function pick(k,lat,lon,tz){
  document.getElementById(k+'res').style.display='none';
  document.getElementById(k+'cs').value='';
  if(k==='w'){
    document.getElementById('lat').value=lat;
    document.getElementById('lon').value=lon;
  } else {
    const off=utcFromTz(tz);
    if(off!==null)document.getElementById('utc').value=off;
  }
}
</script>
</body></html>
)html";

static const char CONFIG_BACKUP_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Backup</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Backup</h2>
%%MSG%%

<h3>Export</h3>
<p>Your entire config — cat name/schedule, city/timezone, and store/points state. Copy this, or use the download link, and save it somewhere safe.</p>
<textarea readonly rows="6" style="width:100%">%%EXPORT_JSON%%</textarea>
<p><a href="/config/backup/export" download="cat-clock-backup.json">Download as file</a></p>

<h3>Import</h3>
<form method="POST" action="/save-config/backup">
<label for="importFile">Choose a backup file</label>
<input type="file" id="importFile" accept="application/json">
<textarea name="json" id="importJson" rows="6" style="width:100%" placeholder="...or paste backup JSON here"></textarea>
<button type="submit" style="width:100%;margin-top:8px">Restore</button>
</form>
<script>
document.getElementById('importFile').addEventListener('change', function(e){
    var file = e.target.files[0];
    if (!file) return;
    var reader = new FileReader();
    reader.onload = function(evt){ document.getElementById('importJson').value = evt.target.result; };
    reader.readAsText(file);
});
</script>

<h3>Danger Zone</h3>
<p>Wipes cat name/schedule, city/timezone, and all store/points state back to defaults. This cannot be undone.</p>
<form method="POST" action="/save-config/reset">
<input type="text" name="confirm" placeholder="type reset to confirm">
<button type="submit" style="width:100%;margin-top:8px">Reset Everything</button>
</form>

</body></html>
)html";

static const char CONFIG_UPDATE_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Firmware Update</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Firmware Update</h2>
%%MSG%%

<h3>Version</h3>
<p>Running: <strong>%%CURRENT_VERSION%%</strong></p>
<p>Last checked: %%LAST_CHECKED%%</p>

<form method="POST" action="/save-config/update">
<label><input type="checkbox" name="autoUpdate" %%AUTOUPDATE_CHECKED%%> Automatically check for and install updates</label>
<button type="submit" style="width:100%;margin-top:8px">Save</button>
</form>

<form method="POST" action="/config/update/check" style="margin-top:12px">
<button type="submit" style="width:100%">Check now</button>
</form>

<h3>Manual upload</h3>
<p>Upload a <code>.bin</code> file directly from your browser, e.g. one downloaded from a GitHub release you don't want to wait for.</p>
<p><a href="/update">Upload firmware manually &rarr;</a></p>
</body></html>
)html";

static const char CONFIG_FLASHSALE_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Flash Sale API</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config/admin">&larr; Admin</a>
<h2>Flash Sale API</h2>
%%MSG%%

<h3>Status</h3>
<p>%%POLL_STATUS%%</p>
<p>Last HTTP response: <strong>%%POLL_HTTP_CODE%%</strong></p>
<pre style="background:#1e1e1e;border:1px solid #333;border-radius:5px;padding:10px;white-space:pre-wrap;word-break:break-word;font-size:.82rem;color:#ddd">%%POLL_RAW_BODY%%</pre>

<form method="POST" action="/config/admin/flashsale/check" style="margin-top:12px">
<button type="submit" style="width:100%">Poll now</button>
</form>

<p style="margin-top:20px;color:#888;font-size:.82rem">Endpoint/token are build-time values — to test against a local dev server, set them in a gitignored <code>apps/cyd-clock/.env</code> (see <code>.env.example</code>) and rebuild, rather than editing them here.</p>
</body></html>
)html";

static const char CONFIG_THEMEWEEK_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel &middot; Theme Week</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config/admin">&larr; Admin</a>
<h2>Theme Week</h2>
%%MSG%%
<p class="dim">Seasonal cosmetics for the cat. While a theme week is on, its hat, glasses and room theme are added and equipped, then removed again when it ends (the previous room theme comes back). Everything is stored on this device and checked against its own clock/timezone, the same one the clock screen uses. Nothing is sent anywhere. If a birthday overlaps Halloween or Christmas, the birthday shows on its days.</p>

<h3>Status</h3>
<p>%%STATUS%%</p>
<p>%%HALLOWEEN_STATUS%%</p>
<p>%%CHRISTMAS_STATUS%%</p>

<h3>Birthday</h3>
<form method="POST" action="/config/admin/themeweek/set">
<label>Start date<input type="date" name="start" value="%%START_VALUE%%" required></label>
<label>End date<input type="date" name="end" value="%%END_VALUE%%" required></label>
<button type="submit" style="width:100%">Schedule</button>
</form>
<p class="dim" style="font-size:.82rem">Dates are calendar days, not a specific time — the theme is active from the start of the start date through the end of the end date. Scheduling replaces any range set previously.</p>

<form method="POST" action="/config/admin/themeweek/clear" style="margin-top:12px">
<button type="submit" style="width:100%">Clear birthday</button>
</form>

<h3>Halloween</h3>
<form method="POST" action="/config/admin/themeweek/halloween">
<label>Mode<select name="mode">
<option value="auto"%%HW_AUTO%%>Auto (Oct 24 &ndash; Oct 31)</option>
<option value="preview"%%HW_PREVIEW%%>Preview now (includes the Oct 31 ghost)</option>
<option value="off"%%HW_OFF%%>Off</option>
</select></label>
<button type="submit" style="width:100%">Save</button>
</form>
<p class="dim" style="font-size:.82rem">Preview stays on until you switch back to Auto.</p>

<h3>Christmas</h3>
<form method="POST" action="/config/admin/themeweek/christmas">
<label>Mode<select name="mode">
<option value="auto"%%XM_AUTO%%>Auto (Dec 1 &ndash; Dec 26)</option>
<option value="preview"%%XM_PREVIEW%%>Preview now (includes the Dec 25 presents)</option>
<option value="off"%%XM_OFF%%>Off</option>
</select></label>
<button type="submit" style="width:100%">Save</button>
</form>
<p class="dim" style="font-size:.82rem">Preview stays on until you switch back to Auto. If Halloween is also in Preview, Halloween shows.</p>

<h3>Advent calendar</h3>
<p>%%ADVENT_STATUS%%</p>
<form method="POST" action="/config/admin/themeweek/advent-day">
<label>Preview day<select name="day">%%ADVENT_DAY_OPTIONS%%</select></label>
<button type="submit" style="width:100%">Save</button>
</form>
<p class="dim" style="font-size:.82rem">Christmas Preview only (it also puts the calendar on sale). A day acts as that date in December. Tapping an opened door replays it, giving nothing.</p>
<form method="POST" action="/config/admin/themeweek/advent-reset" style="margin-top:12px" onsubmit="return confirm('Reset the Advent calendar?')">
<label class="pick"><input type="checkbox" name="ownership" value="1"> Also clear ownership</label>
<button type="submit" style="width:100%">Reset Advent calendar</button>
</form>
<p class="dim" style="font-size:.82rem">Shuts every door; rewards already won are kept. Reset before Dec 1 if you opened doors while testing.</p>
</body></html>
)html";

// The admin's read-only Advent calendar page (COM-804): every door's reward and state. The
// table comes from advent::appendDoorTable() (AdventAdminPage.h).
static const char CONFIG_ADVENT_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel &middot; Advent calendar</title>
<style>%%STYLE%%
.dim{color:#888}
.doors{width:100%;border-collapse:collapse;font-size:.9rem}
.doors th{text-align:left;color:#aaa;font-weight:normal;border-bottom:1px solid #333;padding:6px}
.doors td{border-bottom:1px solid #222;padding:8px 6px;vertical-align:top}
.doors td:first-child,.doors td:last-child{white-space:nowrap}
.doors .dim{font-size:.82rem}
.doors .today td{background:#1d2a1d}
.doors .opened{color:#4b6}
.doors .ready{color:#fc4;font-weight:bold}
</style>
</head><body>
<a class="back" href="/config/admin">&larr; Admin</a>
<h2>Advent calendar</h2>
<p>%%ADVENT_STATUS%%</p>
<p>%%ADVENT_TODAY%%</p>
%%DOORS%%
<p class="dim" style="font-size:.82rem;margin-top:14px">The Preview day and Reset are on the <a href="/config/admin/themeweek" style="color:#8bf">Theme Week</a> page.</p>
</body></html>
)html";

static const char CONFIG_COUPONS_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel &middot; Coupons</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config/admin">&larr; Admin</a>
<h2>Coupons</h2>
%%MSG%%
<p>Unspent 50%-off coupons: <strong>%%COUNT%%</strong></p>
<p style="color:#888">Each one takes 50% off a single store item, any time of year. Not for bundles, the Advent calendar or an item already on sale.</p>
<form method="POST" action="/config/admin/coupons/add">
<button type="submit"%%DISABLED%%>Add a 50% coupon</button>
</form>
</body></html>
)html";

static const char CONFIG_STORE_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Store</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2 id="storeTitle">Store</h2>
<form id="cheatForm" method="POST" action="/save-config/cheat" style="display:none;margin-top:8px">
<div class="row">
<input type="number" name="amount" placeholder="points to add">
<button type="submit">Add</button>
</div>
</form>
%%MSG%%
<div class="balance">Points: <strong>%%POINTS%%</strong></div>
%%SECTIONS%%

<script>
// Easter egg: tap the "Store" heading 7 times in a row (no other tap in between)
// to reveal a text field + button that grants that many points.
(function(){
    var taps = 0;
    var title = document.getElementById('storeTitle');
    var cheat = document.getElementById('cheatForm');
    document.addEventListener('click', function(e){
        if (e.target === title) {
            taps++;
            if (taps >= 7) { cheat.style.display = 'block'; }
        } else {
            taps = 0;
        }
    });
})();
</script>

</body></html>
)html";

// One store section's page (COM-506), shared by every entry in STORE_SECTIONS[] and served by
// handleConfigStoreGet() for /config/store?s=<key>. The landing page above lists the sections.
static const char CONFIG_STORE_SECTION_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Store · %%TITLE%%</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config/store">&larr; Store</a>
<h2>%%TITLE%%</h2>
%%NOTE%%
%%MSG%%
<div class="balance">Points: <strong>%%POINTS%%</strong></div>
%%ITEMS%%
</body></html>
)html";

static const char CONFIG_DRESS_HTML[] PROGMEM = R"html(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cat Control Panel · Dressing Room</title>
<style>%%STYLE%%</style>
</head><body>
<a class="back" href="/config">&larr; Configuration</a>
<h2>Dressing Room</h2>
%%MSG%%
<form method="POST" action="/save-config/dress">

<h3>Cat Colors</h3>
%%CAT_COLOR_OPTIONS%%

<h3>Stuffies</h3>
%%STUFFY_OPTIONS%%

<h3>Right Arm Slot (day &amp; night — pick a Buddy or a Toy)</h3>
%%RIGHT_ARM_OPTIONS%%

<h3>Blankets (night only)</h3>
%%BLANKET_OPTIONS%%

<h3>Room Themes</h3>
%%ROOM_THEME_OPTIONS%%

<h3>Accessories - Head</h3>
%%ACCESSORY_OPTIONS%%

<h3>Glasses</h3>
%%GLASSES_OPTIONS%%

<h3>Badges - Chest</h3>
%%BADGE_OPTIONS%%

<h3>Button Strip</h3>
%%STRIP_OPTIONS%%

<button type="submit" style="width:100%;margin-top:8px">Save</button>
</form>
</body></html>
)html";

static String htmlEscape(const String& s) {
    String out;
    out.reserve(s.length());
    for (size_t i = 0; i < s.length(); ++i) {
        char c = s[i];
        switch (c) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&#x27;"; break;
            default:   out += c;
        }
    }
    return out;
}

static String minutesToHHMM(int minutes) {
    char buf[6];
    snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
    return String(buf);
}

static bool parseHHMM(const String& s, int& outMinutes) {
    int h, m;
    if (sscanf(s.c_str(), "%d:%d", &h, &m) != 2) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    outMinutes = h * 60 + m;
    return true;
}

static void drawOtaProgress(size_t written, size_t total);
static OtaCheckResult performUpdateCheckOnly();
static void applyFoundUpdate(const OtaCheckResult& result);

// Every config/store page renders live device state (points, owned items, flash-sale
// status, ...) fresh per request — but without an explicit no-store, a browser is free to
// serve a stale cached copy indefinitely instead of re-fetching (e.g. a tab left open
// during the black cat sale would keep showing the SALE badge long after it actually ended).
static void sendHtmlPage(const String& page) {
    wm.server->sendHeader("Cache-Control", "no-store");
    wm.server->send(200, "text/html", page);
}

// A config page template with the shared stylesheet substituted for its %%STYLE%% slot.
static String loadPage(const char* html) {
    String page = String(FPSTR(html));
    page.replace("%%STYLE%%", String(FPSTR(CONFIG_STYLE)));
    return page;
}

static void handleConfigHome() {
    if (!configMgr.config().setupComplete) {
        wm.server->sendHeader("Location", "/setup");
        wm.server->send(302, "text/plain", "");
        return;
    }
    String page = loadPage(CONFIG_HOME_HTML);
    sendHtmlPage(page);
}

static void handleConfigAdminGet() {
    String page = loadPage(CONFIG_ADMIN_HTML);
    sendHtmlPage(page);
}

// First-run setup wizard: reached via the on-device "complete setup at <ip>" screen (see
// drawSetupPrompt()) once Wi-Fi is connected but configMgr.config().setupComplete is still
// false. Only offers the free-tier solid colors (STORE_COST_CAT_COLOR_SOLID) — tabby/calico
// stay store-only purchases, same as the "maybe" colors DIY-48's card described.
static void handleSetupGet() {
    String page = loadPage(CONFIG_SETUP_HTML);

    String colorOptions = "<label class='pick'><input type='radio' name='catColor' value='none' checked> "
                           "<span>White</span></label>";
    for (int i = 0; i < CAT_COLOR_COUNT; i++) {
        if (CAT_COLORS[i].cost != STORE_COST_CAT_COLOR_SOLID) continue;
        colorOptions += "<label class='pick'><input type='radio' name='catColor' value='";
        colorOptions += CAT_COLORS[i].id;
        colorOptions += "'> <span style='color:" + String(CAT_COLORS[i].webColor) + "'>"
                       + String(CAT_COLORS[i].label) + "</span></label>";
    }
    page.replace("%%COLOR_OPTIONS%%", colorOptions);
    page.replace("%%LAT%%", String(configMgr.config().latitude,  4));
    page.replace("%%LON%%", String(configMgr.config().longitude, 4));
    page.replace("%%UTC%%", String(configMgr.config().utcOffsetSeconds));

    String msg = "";
    if (wm.server->hasArg("err")) {
        String err = wm.server->arg("err");
        if (err == "city") msg = "<div class='banner err'>Please check your City/Timezone values.</div>";
        else msg = "<div class='banner err'>Please enter a name (max 16 characters).</div>";
    }
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

static bool markAllStoreSectionsSeen();  // with STORE_SECTIONS[] below

static void handleSetupPost() {
    String color = wm.server->arg("catColor");
    String name = wm.server->arg("name");
    if (!sanitizeCatName(name)) {
        wm.server->sendHeader("Location", "/setup?err=name");
        wm.server->send(302, "text/plain", "");
        return;
    }
    // No fallback exists yet at this point in the flow, so an empty submission still
    // needs a concrete default here, unlike the dressing room's rename fields.
    if (name.length() == 0) name = "Biscuit";

    float lat = wm.server->arg("lat").toFloat();
    float lon = wm.server->arg("lon").toFloat();
    int   utc = wm.server->arg("utc").toInt();
    if (lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f || utc < -50400 || utc > 50400) {
        wm.server->sendHeader("Location", "/setup?err=city");
        wm.server->send(302, "text/plain", "");
        return;
    }

    configMgr.config().points  = 70;
    int nameIdx = -1;  // -1 = white
    if (color == "none") {
        configMgr.config().equippedCatColor = EQUIP_NONE;
    } else {
        int idx = -1;
        for (int i = 0; i < CAT_COLOR_COUNT; i++) {
            if (color == CAT_COLORS[i].id && CAT_COLORS[i].cost == STORE_COST_CAT_COLOR_SOLID) { idx = i; break; }
        }
        if (idx >= 0) {
            configMgr.config().ownedCatColors  |= (1 << idx);
            configMgr.config().equippedCatColor = (uint8_t)idx;
            nameIdx = idx;
        } else {
            configMgr.config().equippedCatColor = EQUIP_NONE;
        }
    }
    // "The first name given" — becomes the fallback for every other color owned now or
    // bought later, until each is individually renamed (see getCatName()/DIY-56).
    configMgr.config().catNameDefault = name;
    setCatName(nameIdx, name);
    configMgr.config().latitude         = lat;
    configMgr.config().longitude        = lon;
    configMgr.config().utcOffsetSeconds = utc;
    configMgr.config().setupComplete = true;
    // The wizard ends on the store menu, which no longer marks anything seen (COM-517). A new
    // user has nothing to catch up on, so start with no NEW badges and no points flash.
    markAllStoreSectionsSeen();
    configMgr.save();

    // Same side effects handleConfigCityPost() applies when latitude/longitude/utc change.
    ntpClient.setTimeOffset(utc);
    lastWeatherFetch = millis() - WEATHER_UPDATE_INTERVAL_MS - 1;
    dirty.header = dirty.animal = dirty.animalBg = dirty.strip = true;
    wm.server->sendHeader("Location", "/config/store?welcome=1");
    wm.server->send(302, "text/plain", "");
}

// Registered unconditionally (see runWiFiManager()) so "/" always resolves to something,
// regardless of setup state at any point in the device's lifetime — WiFiManager registers
// its own "/" handler too, but WM_WebServer matches handlers in registration order and
// stops at the first match, and this one is registered before any of WiFiManager's own
// server->on() calls (see the registration comment in runWiFiManager()), so it always wins
// and WiFiManager's own root handler never actually runs. Sends first-time visitors
// straight into the wizard; once setup is complete, renders a minimal menu covering the
// same links WiFiManager's own root menu would (wifi/info/exit, per the `menu[]` array
// below), since handleRoot() on the WiFiManager instance itself is protected and can't be
// called directly to fall back to it.
static void handleRootPage() {
    if (!configMgr.config().setupComplete) {
        wm.server->sendHeader("Location", "/setup");
        wm.server->send(302, "text/plain", "");
        return;
    }
    String page = loadPage(ROOT_MENU_HTML);
    sendHtmlPage(page);
}

static void handleConfigCatGet() {
    String page = loadPage(CONFIG_CAT_HTML);
    page.replace("%%HUNGER%%", String(configMgr.config().hungerMinutes));
    page.replace("%%BOREDOM%%", String(configMgr.config().boredomMinutes));
    page.replace("%%SICKCOOLDOWN%%", String(configMgr.config().sickCooldownHours));
    page.replace("%%THIRSTFORCEMINUTES%%", String(configMgr.config().thirstForceMinutes));
    {
        unsigned long now = millis();
        String status;
        int remainMin = 0;
        if (forceThirstDeadlineMs != 0 && forceThirstDeadlineMs > now) {
            unsigned long remainMs = forceThirstDeadlineMs - now;
            remainMin = (int)((remainMs + 59999UL) / 60000UL);  // round up so it doesn't show 0 right after arming
            status = "Armed — thirsty in ~" + String(remainMin) + " min.";
        }
        page.replace("%%FORCETHIRST%%", String(remainMin));
        page.replace("%%FORCETHIRSTSTATUS%%", status);
    }
    {
        unsigned long now = millis();
        String status;
        int remainMin = 0;
        if (forceSickDeadlineMs != 0 && forceSickDeadlineMs > now) {
            unsigned long remainMs = forceSickDeadlineMs - now;
            remainMin = (int)((remainMs + 59999UL) / 60000UL);  // round up so it doesn't show 0 right after arming
            status = "Armed — sick in ~" + String(remainMin) + " min.";
        }
        page.replace("%%FORCESICK%%", String(remainMin));
        page.replace("%%FORCESICKSTATUS%%", status);
    }
    page.replace("%%SLEEPBED%%",  minutesToHHMM(configMgr.config().sleepBedMinutes));
    page.replace("%%SLEEPWAKE%%", minutesToHHMM(configMgr.config().sleepWakeMinutes));
    String msg = "";
    if (wm.server->hasArg("saved"))
        msg = "<div class='banner ok'>Settings saved.</div>";
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

static void handleConfigCityGet() {
    String page = loadPage(CONFIG_CITY_HTML);
    page.replace("%%LAT%%", String(configMgr.config().latitude,  4));
    page.replace("%%LON%%", String(configMgr.config().longitude, 4));
    page.replace("%%UTC%%", String(configMgr.config().utcOffsetSeconds));
    String msg = "";
    if (wm.server->hasArg("saved"))
        msg = "<div class='banner ok'>Settings saved.</div>";
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

// The nine item catalogs, as one switchable category (COM-387). Each catalog has its own
// struct type, so the store and dressing-room handlers used to repeat the same row/radio/lookup
// code once per catalog; they now loop over these categories and go through the accessors
// below instead. Enum order is the purchase lookup's search order (the store's section order
// is STORE_SECTIONS[]). Catalogs are still walked by index with the same owned-bitmask checks, so
// the append-only catalog rule is untouched.
enum ItemCategory : uint8_t {
    ITEM_STUFFY, ITEM_BLANKET, ITEM_ROOM_THEME, ITEM_CAT_COLOR,
    ITEM_ACCESSORY, ITEM_GLASSES, ITEM_BADGE, ITEM_TOY, ITEM_STRIP_COLOR, ITEM_CATEGORY_COUNT,
    // Store sections that aren't catalogs (COM-506) each get their own value past the catalogs, so
    // STORE_SECTIONS[] and the purchase redirect can tell them apart. Never index catalog arrays
    // with these.
    ITEM_RIGHT_ARM_SLOT = ITEM_CATEGORY_COUNT,
    ITEM_COMBO,     // STORE_COMBOS[] (COM-507)
    ITEM_CHRISTMAS  // the Christmas section (COM-637; also from Nov 15 for the Advent calendar, COM-655)
};

// One catalog entry's web-facing fields. `webColor` is nullptr for catalogs whose labels are
// never colored (stuffies, toys); a room theme without its own webColor reports "#fff".
struct CatalogEntry {
    const char* id;
    const char* label;
    const char* webColor;
    uint32_t cost;
};

static constexpr int ITEM_CATALOG_COUNTS[ITEM_CATEGORY_COUNT] = {
    STUFFY_COUNT, BLANKET_COLOR_COUNT, ROOM_THEME_COUNT, CAT_COLOR_COUNT,
    ACCESSORY_COUNT, GLASSES_COUNT, BADGE_COUNT, TOY_COUNT, STRIP_COLOR_COUNT,
};

static CatalogEntry catalogEntry(ItemCategory cat, int i) {
    switch (cat) {
        case ITEM_STUFFY:     return {STUFFIES[i].id, STUFFIES[i].label, nullptr, STUFFIES[i].cost};
        case ITEM_BLANKET:    return {BLANKET_COLORS[i].id, BLANKET_COLORS[i].label, BLANKET_COLORS[i].webColor, STORE_COST_BLANKET};
        case ITEM_ROOM_THEME: return {ROOM_THEMES[i].id, ROOM_THEMES[i].label,
                                      ROOM_THEMES[i].webColor ? ROOM_THEMES[i].webColor : "#fff", ROOM_THEMES[i].cost};
        case ITEM_CAT_COLOR:  return {CAT_COLORS[i].id, CAT_COLORS[i].label, CAT_COLORS[i].webColor, CAT_COLORS[i].cost};
        case ITEM_ACCESSORY:  return {ACCESSORIES[i].id, ACCESSORIES[i].label, ACCESSORIES[i].webColor, ACCESSORIES[i].cost};
        case ITEM_GLASSES:    return {GLASSES[i].id, GLASSES[i].label, GLASSES[i].webColor, GLASSES[i].cost};
        case ITEM_BADGE:      return {BADGES[i].id, BADGES[i].label, BADGES[i].webColor, BADGES[i].cost};
        case ITEM_STRIP_COLOR: return {STRIP_COLORS[i].id, STRIP_COLORS[i].label, STRIP_COLORS[i].webColor, STORE_COST_STRIP_COLOR};
        default:              return {TOYS[i].id, TOYS[i].label, nullptr, TOYS[i].cost};
    }
}

// The December-only Christmas store items (COM-637, COM-945, COM-946): entries in four of the catalogs,
// sold only while isChristmasStoreOpen() and kept all year once bought, the same model as Haunted
// Pumpkin Patch. The Christmas section lists them in this order, followed by the Christmas Bundle.
struct CatalogRef {
    ItemCategory cat;
    int8_t idx;
};
static constexpr CatalogRef CHRISTMAS_STORE_ITEMS[] = {
    {ITEM_ROOM_THEME, ROOM_THEME_IDX_COZY_FIREPLACE},
    {ITEM_ROOM_THEME, ROOM_THEME_IDX_FROSTED_TREE},
    {ITEM_ACCESSORY,  ACCESSORY_IDX_REINDEER_ANTLERS},
    {ITEM_GLASSES,    GLASSES_IDX_CANDY_CANE},
    {ITEM_GLASSES,    GLASSES_IDX_FROSTED_TREE},
    {ITEM_STUFFY,     STUFFY_IDX_REINDEER},
};

// Whether catalog entry `i` of `cat` is one of CHRISTMAS_STORE_ITEMS[].
static bool isChristmasStoreItem(ItemCategory cat, int i) {
    for (const CatalogRef& ref : CHRISTMAS_STORE_ITEMS) {
        if (ref.cat == cat && ref.idx == i) return true;
    }
    return false;
}

// Resolves `id` to one of CHRISTMAS_STORE_ITEMS[] whether or not the store is open right now.
// Returns false for any other id.
static bool findChristmasStoreItem(const char* id, ItemCategory& cat, int& idx) {
    for (const CatalogRef& ref : CHRISTMAS_STORE_ITEMS) {
        if (strcmp(catalogEntry(ref.cat, ref.idx).id, id) == 0) {
            cat = ref.cat;
            idx = ref.idx;
            return true;
        }
    }
    return false;
}

// Whether entry `i` is one of the catalog's year-round store entries, the ones its seen*Count
// counts (COM-517). Theme-week exclusives (DIY-108, the cost-0 entries) aren't store entries at
// all. The December-only Christmas items (COM-637) are sold but never counted, so they never
// show NEW: the Christmas section, which only appears for the season, announces them; counting them would
// either re-flag them every December or, once the count dropped back in January, hide the NEW on
// the next year-round item appended after them. Haunted Pumpkin Patch predates this and stays
// counted, since dropping it now would shift every device's saved room-theme count.
static bool isStoreCatalogEntry(ItemCategory cat, int i) {
    if (isChristmasStoreItem(cat, i)) return false;
    switch (cat) {
        case ITEM_ROOM_THEME: return isStoreRoomTheme(i);
        case ITEM_ACCESSORY:  return isStoreAccessory(i);
        case ITEM_GLASSES:    return isStoreGlasses(i);
        default:              return true;
    }
}

// Whether entry `i` is sold in the store right now. Theme-week exclusives (see
// isStoreCatalogEntry()) must never show up or be purchasable, whatever item id is posted.
// Seasonal items are sold only in their window: Haunted Pumpkin Patch (COM-503) in October, see
// isPumpkinPatchOnSale(), and the Christmas items (COM-637) in December, see isChristmasStoreOpen().
static bool isStoreItem(ItemCategory cat, int i) {
    if (isChristmasStoreItem(cat, i)) return isChristmasStoreOpen();
    if (cat == ITEM_ROOM_THEME && i == ROOM_THEME_IDX_PUMPKIN_PATCH && !isPumpkinPatchOnSale()) return false;
    return isStoreCatalogEntry(cat, i);
}

// How many store entries the catalog has: the count its seen*Count is compared against
// (COM-517). Counted with isStoreCatalogEntry(), not the full catalog size, so theme-week
// exclusives and the Christmas items never count as new.
static int storeCatalogStoreCount(ItemCategory cat) {
    int n = 0;
    for (int i = 0; i < ITEM_CATALOG_COUNTS[cat]; i++) {
        if (isStoreCatalogEntry(cat, i)) n++;
    }
    return n;
}

// The category's seen*Count field: how many of its store entries the user has been shown,
// stamped when its store section is opened (COM-517).
static uint8_t& storeSeenCount(ItemCategory cat) {
    AppConfig& c = configMgr.config();
    switch (cat) {
        case ITEM_STUFFY:     return c.seenStuffyCount;
        case ITEM_BLANKET:    return c.seenBlanketColorCount;
        case ITEM_ROOM_THEME: return c.seenRoomThemeCount;
        case ITEM_CAT_COLOR:  return c.seenCatColorCount;
        case ITEM_ACCESSORY:  return c.seenAccessoryCount;
        case ITEM_GLASSES:    return c.seenGlassesCount;
        case ITEM_BADGE:      return c.seenBadgeCount;
        case ITEM_STRIP_COLOR: return c.seenStripColorCount;
        default:              return c.seenToyCount;
    }
}

// The category's owned bitmask from ConfigManager, widened to 32 bits (the fields are a mix
// of uint8_t, uint16_t and uint32_t).
static uint32_t ownedItems(ItemCategory cat) {
    const AppConfig& c = configMgr.config();
    switch (cat) {
        case ITEM_STUFFY:     return c.ownedStuffies;
        case ITEM_BLANKET:    return c.ownedBlanketColors;
        case ITEM_ROOM_THEME: return c.ownedRoomThemes;
        case ITEM_CAT_COLOR:  return c.ownedCatColors;
        case ITEM_ACCESSORY:  return c.ownedAccessories;
        case ITEM_GLASSES:    return c.ownedGlasses;
        case ITEM_BADGE:      return c.ownedBadges;
        case ITEM_STRIP_COLOR: return c.ownedStripColors;
        default:              return c.ownedToys;
    }
}

// Sets or clears one bit of the category's owned bitmask.
static void setItemOwned(ItemCategory cat, int i, bool owned) {
    AppConfig& c = configMgr.config();
    uint32_t mask = ownedItems(cat);
    mask = owned ? (mask | (1u << i)) : (mask & ~(1u << i));
    switch (cat) {
        case ITEM_STUFFY:     c.ownedStuffies      = mask; break;
        case ITEM_BLANKET:    c.ownedBlanketColors = mask; break;
        case ITEM_ROOM_THEME: c.ownedRoomThemes    = mask; break;
        case ITEM_CAT_COLOR:  c.ownedCatColors     = mask; break;
        case ITEM_ACCESSORY:  c.ownedAccessories   = mask; break;
        case ITEM_GLASSES:    c.ownedGlasses       = mask; break;
        case ITEM_BADGE:      c.ownedBadges        = mask; break;
        case ITEM_STRIP_COLOR: c.ownedStripColors = mask; break;
        default:              c.ownedToys          = mask; break;
    }
}

// The category's equipped index in ConfigManager. Toys have no single equipped field of their
// own here; their slot is the shared right arm (equippedToy plus equippedRightArmKind).
static uint8_t* equippedItemField(ItemCategory cat) {
    AppConfig& c = configMgr.config();
    switch (cat) {
        case ITEM_STUFFY:     return &c.equippedStuffy;
        case ITEM_BLANKET:    return &c.equippedBlanketColor;
        case ITEM_ROOM_THEME: return &c.equippedRoomTheme;
        case ITEM_CAT_COLOR:  return &c.equippedCatColor;
        case ITEM_ACCESSORY:  return &c.equippedAccessory;
        case ITEM_GLASSES:    return &c.equippedGlasses;
        case ITEM_BADGE:      return &c.equippedBadge;
        case ITEM_STRIP_COLOR: return &c.equippedStripColor;
        default:              return &c.equippedToy;
    }
}

// Index of the entry whose id is `id`, or -1. `storeOnly` restricts the search to
// isStoreItem() entries, for purchases.
static int findCatalogIndex(ItemCategory cat, const String& id, bool storeOnly) {
    for (int i = 0; i < ITEM_CATALOG_COUNTS[cat]; i++) {
        if (storeOnly && !isStoreItem(cat, i)) continue;
        if (id == catalogEntry(cat, i).id) return i;
    }
    return -1;
}

// Resolves a purchasable store item id to its category and index: a catalog entry (store-only
// lookup, in ItemCategory order), or ITEM_RIGHT_ARM_SLOT with index -1 for "right_arm_slot".
// Returns false for anything else, including combo ids.
static bool findStoreItem(const String& id, ItemCategory& cat, int& idx) {
    for (int c = 0; c < ITEM_CATEGORY_COUNT; c++) {
        idx = findCatalogIndex((ItemCategory)c, id, true);
        if (idx >= 0) {
            cat = (ItemCategory)c;
            return true;
        }
    }
    cat = ITEM_RIGHT_ARM_SLOT;
    idx = -1;
    return id == "right_arm_slot";
}

// A store item's catalog price (before any flash sale), its display label, and whether its
// first copy is owned, for an item findStoreItem() resolved. Combos count a stuffy as owned
// once its first copy is, and only ever grant the first copy.
static uint32_t storeItemCost(ItemCategory cat, int idx) {
    return cat == ITEM_RIGHT_ARM_SLOT ? STORE_COST_RIGHT_ARM_SLOT : catalogEntry(cat, idx).cost;
}
static const char* storeItemLabel(ItemCategory cat, int idx) {
    return cat == ITEM_RIGHT_ARM_SLOT ? "Right Arm Slot" : catalogEntry(cat, idx).label;
}
static bool storeItemOwned(ItemCategory cat, int idx) {
    return cat == ITEM_RIGHT_ARM_SLOT ? configMgr.config().rightArmSlotUnlocked : (ownedItems(cat) & (1u << idx)) != 0;
}
static void setStoreItemOwned(ItemCategory cat, int idx, bool owned) {
    if (cat == ITEM_RIGHT_ARM_SLOT) configMgr.config().rightArmSlotUnlocked = owned;
    else setItemOwned(cat, idx, owned);
}

// ── Advent calendar rewards (COM-655) ─────────────────────────────────────────────────
// What a gift door gave is kept as one byte per gift slot in adventGifts: the category's code (see
// adventGiftCode()) in the high nibble and the catalog index in the low one (0 for the right-arm
// slot), or 0xFF for the
// points fallback and unopened doors. Entries past the low nibble's 16 (room themes can have up to
// 32 since COM-945) are never gifts, see isAdventGiftCandidate(), so the index always fits.
static constexpr uint8_t ADVENT_NO_GIFT = 0xFF;
static constexpr int ADVENT_GIFT_MAX_INDEX = 0x0F;
// The saved code for the right-arm slot. It's ITEM_RIGHT_ARM_SLOT's value from before COM-888 added
// a ninth catalog, and must never change: saved calendars use it. Catalogs from that one on are
// saved as their value plus one, to step over it.
static constexpr uint8_t ADVENT_GIFT_RIGHT_ARM = 8;
static constexpr uint8_t adventGiftCode(ItemCategory cat) {
    return cat == ITEM_RIGHT_ARM_SLOT ? ADVENT_GIFT_RIGHT_ARM : cat < ADVENT_GIFT_RIGHT_ARM ? cat : cat + 1;
}
static constexpr ItemCategory adventGiftCategory(uint8_t code) {
    return code == ADVENT_GIFT_RIGHT_ARM ? ITEM_RIGHT_ARM_SLOT : (ItemCategory)(code < ADVENT_GIFT_RIGHT_ARM ? code : code - 1);
}
static_assert(ITEM_TOY == 7 && ITEM_STRIP_COLOR == 8, "saved Advent gifts use these values, so only add categories after them");
static_assert(adventGiftCategory(adventGiftCode(ITEM_TOY)) == ITEM_TOY &&
              adventGiftCategory(adventGiftCode(ITEM_STRIP_COLOR)) == ITEM_STRIP_COLOR &&
              adventGiftCategory(adventGiftCode(ITEM_RIGHT_ARM_SLOT)) == ITEM_RIGHT_ARM_SLOT,
              "an Advent gift must read back as the category it was saved as");
static_assert(ITEM_CATEGORY_COUNT < 15, "an Advent gift's category code must fit a nibble and not collide with 0xFF");

static uint8_t packAdventGift(ItemCategory cat, int idx) {
    return (uint8_t)((adventGiftCode(cat) << 4) | (cat == ITEM_RIGHT_ARM_SLOT ? 0 : (idx & ADVENT_GIFT_MAX_INDEX)));
}

static uint8_t adventGiftByte(int slot) {
    return (uint8_t)(configMgr.config().adventGifts >> (8 * slot));
}

static void setAdventGiftByte(int slot, uint8_t b) {
    uint32_t& gifts = configMgr.config().adventGifts;
    gifts = (gifts & ~(0xFFu << (8 * slot))) | ((uint32_t)b << (8 * slot));
}

// Whether a gift door could give entry `i` of `cat` right now: a store item that's sold right now
// (isStoreItem(): never a theme-week exclusive, and seasonal items only in season), below the
// legendary price, whose first copy isn't owned and whose index fits the gift record.
static bool isAdventGiftCandidate(ItemCategory cat, int i) {
    return i <= ADVENT_GIFT_MAX_INDEX && isStoreItem(cat, i) && storeItemCost(cat, i) < STORE_COST_LEGENDARY && !storeItemOwned(cat, i);
}

/**
 * Picks a gift door's item uniformly at random among every candidate (a one-pass reservoir
 * pick, so there's no candidate list to allocate). Bundles are never candidates, since a gift is
 * one item.
 *
 * @return false when there's nothing left to give (the door then gives points instead).
 */
static bool pickAdventGift(ItemCategory& outCat, int& outIdx) {
    uint32_t seen = 0;
    for (int c = 0; c < ITEM_CATEGORY_COUNT; c++) {
        ItemCategory cat = (ItemCategory)c;
        for (int i = 0; i < ITEM_CATALOG_COUNTS[c]; i++) {
            if (!isAdventGiftCandidate(cat, i)) continue;
            if (esp_random() % ++seen == 0) {
                outCat = cat;
                outIdx = i;
            }
        }
    }
    static_assert(STORE_COST_RIGHT_ARM_SLOT < STORE_COST_LEGENDARY, "the right-arm slot is a gift candidate");
    if (!configMgr.config().rightArmSlotUnlocked && esp_random() % ++seen == 0) {
        outCat = ITEM_RIGHT_ARM_SLOT;
        outIdx = -1;
    }
    return seen > 0;
}

/**
 * Display name of what gift slot `slot` gave, for the calendar's reveal card, e.g.
 * "Blanket - Dusty Blue", using the same prefixes as the store's rows.
 *
 * @return The name (in a static buffer, valid until the next call), or nullptr for the points
 *     fallback or a slot not opened yet.
 */
static const char* adventGiftLabel(int slot) {
    uint8_t b = adventGiftByte(slot);
    if (b == ADVENT_NO_GIFT) return nullptr;
    ItemCategory cat = adventGiftCategory(b >> 4);
    int idx = b & ADVENT_GIFT_MAX_INDEX;
    if (cat == ITEM_RIGHT_ARM_SLOT) return "Right Arm Slot";
    if (cat >= ITEM_CATEGORY_COUNT || idx >= ITEM_CATALOG_COUNTS[cat]) return nullptr;
    static char buf[40];
    const char* prefix = cat == ITEM_BLANKET ? "Blanket - " : cat == ITEM_CAT_COLOR ? "Cat - " : cat == ITEM_STRIP_COLOR ? "Strip - " : "";
    snprintf(buf, sizeof(buf), "%s%s", prefix, catalogEntry(cat, idx).label);
    return buf;
}

/**
 * Opens door `day`: grants its reward (see advent::DOORS), marks it opened and saves. Calendar
 * points are a gift, not care, so they don't count toward XP. A gifted item isn't equipped, so
 * the cat's look never changes by surprise; the reveal card points to the Dressing Room. A
 * failed save rolls back every change (COM-388).
 *
 * @return false if the door can't be opened now or the save failed; nothing has changed then.
 */
static bool openAdventDoor(int day) {
    AppConfig& c = configMgr.config();
    if (!advent::isOpenable(c.adventOpened, day, adventTodayDoor())) return false;
    // Rollback snapshot of everything a door can change.
    const uint32_t prevPoints = c.points, prevOpened = c.adventOpened, prevGifts = c.adventGifts;
    const uint8_t prevCoupons = c.adventCoupons, prevVouchers = c.adventVouchers;
    ItemCategory giftCat = ITEM_STUFFY;
    int giftIdx = -1;
    bool gifted = false;

    const advent::Door& door = advent::DOORS[day - 1];
    switch (door.reward) {
        case advent::Reward::Points:
            c.points += door.value;
            break;
        case advent::Reward::Gift: {
            gifted = pickAdventGift(giftCat, giftIdx);
            if (gifted) {
                setStoreItemOwned(giftCat, giftIdx, true);
                setAdventGiftByte(door.value, packAdventGift(giftCat, giftIdx));
            } else {
                c.points += advent::GIFT_FALLBACK_POINTS;
                setAdventGiftByte(door.value, ADVENT_NO_GIFT);
            }
            break;
        }
        case advent::Reward::Coupon:
            if (c.adventCoupons < 255) c.adventCoupons++;
            break;
        case advent::Reward::Christmas:
            c.points += advent::CHRISTMAS_POINTS;
            if (c.adventVouchers < 255) c.adventVouchers++;
            break;
        case advent::Reward::Joke:
        case advent::Reward::Ornament:
            break;  // the joke is the reveal; the ornament is just the opened bit
    }
    c.adventOpened |= 1u << (day - 1);
    if (!configMgr.save()) {
        c.points = prevPoints;
        c.adventOpened = prevOpened;
        c.adventGifts = prevGifts;
        c.adventCoupons = prevCoupons;
        c.adventVouchers = prevVouchers;
        if (gifted) setStoreItemOwned(giftCat, giftIdx, false);
        return false;
    }
    return true;
}

// Whether STORE_COMBOS[i] is sold right now: always, except the December-only Christmas Bundle
// (COM-637), which follows isChristmasStoreOpen() like the items in it.
static bool isComboOnSale(int i) {
    return !STORE_COMBOS[i].christmas || isChristmasStoreOpen();
}

// Index into STORE_COMBOS[] of the combo whose id is `id` and that's on sale right now
// (isComboOnSale()), or -1. Purchases and storeSectionHasSale() go through this, so a closed
// Christmas Bundle can be neither bought nor mark a section on sale (and its rows aren't listed).
static int findCombo(const String& id) {
    for (int i = 0; i < STORE_COMBO_COUNT; i++) {
        if (id == STORE_COMBOS[i].id) return isComboOnSale(i) ? i : -1;
    }
    return -1;
}

// Resolves one of `combo`'s item ids to its category and index. A Christmas combo's items are
// looked up among CHRISTMAS_STORE_ITEMS[] (open or not, so assertCombosValid() can check it any
// month); every other combo's with the store-only findStoreItem().
static bool findComboItem(const StoreCombo& combo, const char* id, ItemCategory& cat, int& idx) {
    return combo.christmas ? findChristmasStoreItem(id, cat, idx) : findStoreItem(id, cat, idx);
}

// Whether `id` names a seasonal item or combo that isn't on sale right now (declared earlier for
// isKnownStoreItemId()): Haunted Pumpkin Patch outside October, a Christmas item or the
// Christmas Bundle outside December, or the Advent calendar outside Nov 15 – Dec 24.
static bool isSeasonalItemIdOffSale(const char* id) {
    if (strcmp(id, ROOM_THEMES[ROOM_THEME_IDX_PUMPKIN_PATCH].id) == 0) return !isPumpkinPatchOnSale();
    if (strcmp(id, ADVENT_CALENDAR_ID) == 0) return !isAdventCalendarOnSale();  // COM-655
    ItemCategory cat;
    int idx;
    if (findChristmasStoreItem(id, cat, idx)) return !isChristmasStoreOpen();
    for (int i = 0; i < STORE_COMBO_COUNT; i++) {
        if (strcmp(id, STORE_COMBOS[i].id) == 0) return !isComboOnSale(i);
    }
    return false;
}

// A combo's prices against what's owned right now: `full` is the summed catalog price of the
// items still missing, `charge` the combo price for them (the combo's own discount, pro-rated to
// the missing items' share of the full price, rounded, never below 1, then any flash sale on the
// combo's id), `missing` how many items it would grant, and `legendary` whether any still-missing
// item is priced at the legendary tier. A fully-owned combo has missing == 0 and charge == 0.
struct ComboPrice {
    uint32_t full;
    uint32_t charge;
    int missing;
    bool legendary;
};
static ComboPrice comboPrice(const StoreCombo& combo) {
    ComboPrice p = {0, 0, 0, false};
    uint32_t fullAll = 0;
    for (int i = 0; i < combo.itemCount; i++) {
        ItemCategory cat;
        int idx;
        if (!findComboItem(combo, combo.items[i], cat, idx)) continue;  // assertCombosValid() rules this out
        uint32_t cost = storeItemCost(cat, idx);
        fullAll += cost;
        if (cost >= STORE_COST_LEGENDARY && !storeItemOwned(cat, idx)) p.legendary = true;
        if (!storeItemOwned(cat, idx)) {
            p.full += cost;
            p.missing++;
        }
    }
    if (p.missing == 0 || fullAll == 0) return p;
    uint32_t charge = (uint32_t)(((uint64_t)combo.price * p.full + fullAll / 2) / fullAll);
    p.charge = flashSalePrice(combo.id, charge > 0 ? charge : 1);
    return p;
}

// Halts at boot if a combo is malformed: every item must resolve to a purchasable store item
// that costs more than 0 (so never a theme-week exclusive), must not be a seasonal item (the
// October-only Haunted Pumpkin Patch or a December-only Christmas item, which isStoreItem() hides
// the rest of the year), and must appear only once in its combo; and the combo price must be
// below the items' full price. A Christmas combo (COM-637) is the reverse: every item must be a
// Christmas item, so the whole combo comes and goes with them.
static void assertCombosValid() {
    for (int c = 0; c < STORE_COMBO_COUNT; c++) {
        const StoreCombo& combo = STORE_COMBOS[c];
        uint32_t full = 0;
        for (int i = 0; i < combo.itemCount; i++) {
            const char* id = combo.items[i];
            ItemCategory cat;
            int idx;
            bool ok = strcmp(id, ROOM_THEMES[ROOM_THEME_IDX_PUMPKIN_PATCH].id) != 0
                   && findComboItem(combo, id, cat, idx) && storeItemCost(cat, idx) > 0
                   && (combo.christmas || !isChristmasStoreItem(cat, idx));
            for (int j = 0; ok && j < i; j++) ok = strcmp(combo.items[j], id) != 0;
            if (!ok) {
                Serial.printf("FATAL: combo \"%s\" item \"%s\" isn't a unique, purchasable store item of the combo's season\n", combo.id, id);
                Serial.flush();
                abort();
            }
            full += storeItemCost(cat, idx);
        }
        if (combo.price == 0 || combo.price >= full) {
            Serial.printf("FATAL: combo \"%s\" price %u isn't below its items' full price %u\n", combo.id, (unsigned)combo.price, (unsigned)full);
            Serial.flush();
            abort();
        }
    }
}

// The ★ LEGENDARY, ✨ NEW and 🔥 SALE tag markup, shared by catalog rows (appendStoreItemTags()),
// combo rows and the store menu's section buttons so the tags look the same everywhere. NEW is
// cyan like the device's points flash (C_NEW_ITEM), which means the same thing (COM-517).
static const char STORE_TAG_LEGENDARY[] = " <span style='color:#ffcc33;font-weight:bold'>\xE2\x98\x85 LEGENDARY</span>";
static const char STORE_TAG_NEW[]       = " <span style='color:#00ffff;font-weight:bold'>\xE2\x9C\xA8 NEW</span>";
static const char STORE_TAG_SALE[]      = " <span style='color:#ff4444;font-weight:bold'>\xF0\x9F\x94\xA5 SALE</span>";
// The December-only Christmas items and bundle (COM-637). One span, like the other tags, so it's
// a single flex item in the row. Rows that can still be bought add when they leave the store;
// owned ones don't, since an owned item is kept.
static const char STORE_TAG_CHRISTMAS[] = " <span style='color:#7fd18b;font-weight:bold'>\xE2\x9D\x84 CHRISTMAS"
                                          "<span style='color:#888;font-weight:normal;font-size:.8rem'> \xC2\xB7 leaves Jan 1</span></span>";
static const char STORE_TAG_CHRISTMAS_OWNED[] = " <span style='color:#7fd18b;font-weight:bold'>\xE2\x9D\x84 CHRISTMAS</span>";

// What an item costs with a coupon (COM-655, COM-882): half its catalog price, the same
// discount and rounding as a flash sale, never free.
static uint32_t adventCouponPrice(uint32_t baseCost) {
    uint32_t half = baseCost / 2;
    return half > 0 ? half : 1;
}

/**
 * The tags shown after a store item's label: a gold "LEGENDARY" marker for anything priced at
 * the legendary tier (COM-382), the cyan "NEW" tag until the user has opened its section once
 * since it shipped (COM-517), and the red "SALE" tag while a flash sale has cut its price.
 * Shared by every store section so the tags always look the same everywhere.
 *
 * @param baseCost The item's catalog price, before any flash sale.
 * @param cost The price actually charged, from flashSalePrice().
 * @param isNew Whether the item is still unseen.
 */
static void appendStoreItemTags(String& html, uint32_t baseCost, uint32_t cost, bool isNew) {
    if (baseCost >= STORE_COST_LEGENDARY) html += STORE_TAG_LEGENDARY;
    if (isNew) html += STORE_TAG_NEW;
    if (cost != baseCost) html += STORE_TAG_SALE;
}

// The store's All page (COM-516): every section on one page, at /config/store?s=all. It isn't a
// STORE_SECTIONS[] entry, so no section may use this key (checked below).
static constexpr char STORE_ALL_KEY[] = "all";
// The seasonal Christmas section's key (COM-637, and the Advent calendar's from Nov 15, COM-655). Its items are also sold in their own
// sections, so a purchase made from it posts from=christmas to come back here.
static constexpr char STORE_CHRISTMAS_KEY[] = "christmas";

// Opens a buy form posting `item` to /save-config/store. `from` is the page to return to when it
// isn't the item's own section: STORE_ALL_KEY on the All page, STORE_CHRISTMAS_KEY on the
// Christmas section, else nullptr. redirectToStoreSection() honours only those two values.
static void appendBuyFormOpen(String& html, const char* item, const char* from) {
    html += "<form method='POST' action='/save-config/store'><input type='hidden' name='item' value='";
    html += item;
    html += "'>";
    if (from) {
        html += "<input type='hidden' name='from' value='";
        html += from;
        html += "'>";
    }
}

/**
 * Appends one store row: the label, its tags, then either the owned marker or a buy form that
 * posts `item` to /save-config/store.
 *
 * @param webColor CSS color for the label, or nullptr for an uncolored label.
 * @param labelPrefix Text before the label (e.g. "Blanket - "), or "".
 * @param ownedText The owned marker's text, or nullptr when the item can still be bought.
 * @param buyText The buy button's text before the price ("Buy for " / "Buy 2nd for ").
 * @param from The page to return to after buying (see appendBuyFormOpen()), or nullptr.
 * @param isNew Whether to tag the row NEW (see appendStoreItemTags()).
 * @param adventPay Whether a coupon or voucher (COM-655, COM-882) may pay for it:
 *     every item except the calendar itself (combos have their own row function).
 */
static void appendStoreItemRow(String& html, const char* item, const char* webColor,
                               const char* labelPrefix, const char* label, uint32_t baseCost,
                               const char* ownedText, const char* buyText, uint32_t points,
                               const char* from, bool isNew, bool adventPay = true) {
    uint32_t cost = flashSalePrice(item, baseCost);
    html += "<div class='item'><span";
    if (webColor) { html += " style='color:"; html += webColor; html += "'"; }
    html += ">";
    html += labelPrefix;
    html += label;
    html += "</span>";
    appendStoreItemTags(html, baseCost, cost, isNew);
    ItemCategory xmasCat;
    int xmasIdx;
    if (findChristmasStoreItem(item, xmasCat, xmasIdx)) html += ownedText ? STORE_TAG_CHRISTMAS_OWNED : STORE_TAG_CHRISTMAS;
    if (ownedText) {
        html += "<span class='owned'>";
        html += ownedText;
        html += "</span>";
    } else {
        // Coupon (half price) and voucher (free) buttons stack under the normal one. A
        // coupon is only offered without a flash sale on the item: both are 50%, so they never
        // stack and the cheaper price is always the one shown.
        bool coupon = adventPay && configMgr.config().adventCoupons > 0 && cost == baseCost;
        bool voucher = adventPay && configMgr.config().adventVouchers > 0;
        if (coupon || voucher) html += "<div class='pays'>";
        appendBuyFormOpen(html, item, from);
        html += "<button type='submit'";
        if (points < cost) html += " disabled";
        html += ">";
        html += buyText;
        html += String(cost);
        html += "</button></form>";
        if (coupon) {
            uint32_t couponCost = adventCouponPrice(baseCost);
            appendBuyFormOpen(html, item, from);
            html += "<input type='hidden' name='pay' value='coupon'><button type='submit'";
            if (points < couponCost) html += " disabled";
            html += ">Use coupon: ";
            html += String(couponCost);
            html += "</button></form>";
        }
        if (voucher) {
            appendBuyFormOpen(html, item, from);
            html += "<input type='hidden' name='pay' value='voucher'><button type='submit'>Free with voucher</button></form>";
        }
        if (coupon || voucher) html += "</div>";
    }
    html += "</div>\n";
}

// Store row for catalog entry `i` of `cat`. Stuffies can be bought twice (DIY-106), so the
// same item id posts a second purchase once the first copy is owned, labeled "Buy 2nd for N"
// so it's clear the button re-buys the same item; only owning both copies shows as owned.
static void appendStoreRow(String& html, ItemCategory cat, int i, uint32_t points, const char* from, bool isNew) {
    static const char* const LABEL_PREFIXES[ITEM_CATEGORY_COUNT] = {"", "Blanket - ", "", "Cat - ", "", "", "", "", "Strip - "};
    CatalogEntry e = catalogEntry(cat, i);
    bool owned = ownedItems(cat) & (1u << i);
    const char* ownedText = owned ? "Owned" : nullptr;
    const char* buyText = "Buy for ";
    if (cat == ITEM_STUFFY) {
        bool ownedSecond = configMgr.config().ownedStuffiesSecond & (1u << i);
        ownedText = ownedSecond ? "Owned (x2)" : nullptr;
        if (owned) buyText = "Buy 2nd for ";
    }
    appendStoreItemRow(html, e.id, e.webColor, LABEL_PREFIXES[cat], e.label, e.cost, ownedText, buyText, points, from, isNew);
}

// Store row for STORE_COMBOS[i] (COM-507): the label and tags, the item list (owned ones ticked),
// then "Owned" once every item is, or a buy form posting the combo id. The price shows the
// missing items' full price struck through, then the combo charge.
static void appendComboRow(String& html, int i, uint32_t points, const char* from) {
    const StoreCombo& combo = STORE_COMBOS[i];
    ComboPrice p = comboPrice(combo);
    html += "<div class='item'><div><span>";
    html += combo.label;
    html += "</span>";
    if (p.legendary) html += STORE_TAG_LEGENDARY;
    if (p.missing > 0 && isFlashSaleActive() && strcmp(currentFlashSale.itemId, combo.id) == 0) html += STORE_TAG_SALE;
    if (combo.christmas) html += p.missing > 0 ? STORE_TAG_CHRISTMAS : STORE_TAG_CHRISTMAS_OWNED;
    html += "<div style='font-size:.8rem;color:#888;margin-top:4px'>";
    bool first = true;
    for (int j = 0; j < combo.itemCount; j++) {
        ItemCategory cat;
        int idx;
        if (!findComboItem(combo, combo.items[j], cat, idx)) continue;
        if (!first) html += ", ";
        first = false;
        html += storeItemLabel(cat, idx);
        if (cat == ITEM_BLANKET) html += " blanket";
        else if (cat == ITEM_ROOM_THEME) html += " room";
        else if (cat == ITEM_CAT_COLOR) html += " cat";
        else if (cat == ITEM_STRIP_COLOR) html += " strip";
        if (storeItemOwned(cat, idx)) html += " <span class='owned'>\xE2\x9C\x93</span>";
    }
    html += "</div></div>";
    if (p.missing == 0) {
        html += "<span class='owned'>Owned</span>";
    } else {
        appendBuyFormOpen(html, combo.id, from);
        html += "<button type='submit'";
        if (points < p.charge) html += " disabled";
        html += ">Buy for <s>";
        html += String(p.full);
        html += "</s> ";
        html += String(p.charge);
        html += "</button></form>";
    }
    html += "</div>\n";
}

// The store's sections (COM-506): the landing page lists one button per entry, in this order,
// and /config/store?s=<key> shows that section's items alone. `cat` is the catalog the section
// sells, or a non-catalog value such as ITEM_RIGHT_ARM_SLOT or ITEM_COMBO. `key` is
// part of the section page's URL, so keep existing keys stable. The Christmas section
// (ITEM_CHRISTMAS, COM-637) only appears in December, or while the Advent calendar is on sale; see
// isStoreSectionShown().
struct StoreSection {
    const char* key;
    const char* title;
    const char* note;  // shown under the section page's heading, or nullptr
    ItemCategory cat;
};
static constexpr StoreSection STORE_SECTIONS[] = {
    {STORE_CHRISTMAS_KEY, "\xE2\x9D\x84 Christmas", "On sale through December 31. Anything you buy is yours to keep all year.", ITEM_CHRISTMAS},
    {"combos",      "Combos",             "Several items together, about 20% off. Items you already own are left out of the price.", ITEM_COMBO},
    {"cat_colors",  "Cat Colors",         nullptr,                                            ITEM_CAT_COLOR},
    {"stuffies",    "Stuffies",           nullptr,                                            ITEM_STUFFY},
    {"blankets",    "Blankets",           "Night only.",                                      ITEM_BLANKET},
    {"room_themes", "Room Themes",        nullptr,                                            ITEM_ROOM_THEME},
    {"head",        "Accessories - Head", nullptr,                                            ITEM_ACCESSORY},
    {"glasses",     "Glasses",            nullptr,                                            ITEM_GLASSES},
    {"badges",      "Badges - Chest",     nullptr,                                            ITEM_BADGE},
    {"toys",        "Toys",               "For the Right Arm slot.",                          ITEM_TOY},
    {"strip",       "Button Strip",       "The bar behind the buttons at the bottom of the screen.", ITEM_STRIP_COLOR},
    {"right_arm",   "Right Arm Slot",     "Day &amp; night, holds either a Buddy or a Toy.",  ITEM_RIGHT_ARM_SLOT},
};
static constexpr int STORE_SECTION_COUNT = sizeof(STORE_SECTIONS) / sizeof(STORE_SECTIONS[0]);
// One section per catalog plus the Right Arm Slot, Combos and Christmas, so a new ItemCategory
// can't ship without a store page (storeSectionFor() would otherwise fall back to the first
// section). A section that isn't a catalog gets its own value after ITEM_CHRISTMAS and adds to
// the right-hand side.
static_assert(STORE_SECTION_COUNT == ITEM_CATEGORY_COUNT + 3, "every ItemCategory needs a STORE_SECTIONS[] entry");
// No two sections may share a `cat`: storeSectionFor() returns the first match, so a reused value
// would send one section's purchases to the other's page. Recursive (like maxComboItemsFrom())
// so it stays a constant expression.
static constexpr bool storeSectionCatUniqueFrom(int i, int j) {
    return i >= STORE_SECTION_COUNT ? true
         : j >= STORE_SECTION_COUNT ? storeSectionCatUniqueFrom(i + 1, i + 2)
         : STORE_SECTIONS[i].cat != STORE_SECTIONS[j].cat && storeSectionCatUniqueFrom(i, j + 1);
}
static_assert(storeSectionCatUniqueFrom(0, 1), "two STORE_SECTIONS[] entries share an ItemCategory value");
// No section may use the All page's key: handleConfigStoreGet() checks it first, so that section
// would be unreachable, and its purchases would land on All.
static constexpr bool storeKeyEquals(const char* a, const char* b) {
    return *a != *b ? false : *a == '\0' ? true : storeKeyEquals(a + 1, b + 1);
}
static constexpr bool storeSectionKeysAvoidAll(int i) {
    return i >= STORE_SECTION_COUNT ? true
         : !storeKeyEquals(STORE_SECTIONS[i].key, STORE_ALL_KEY) && storeSectionKeysAvoidAll(i + 1);
}
static_assert(storeSectionKeysAvoidAll(0), "a STORE_SECTIONS[] entry uses the All page's key");
// redirectToStoreSection() sends from=christmas purchases to STORE_CHRISTMAS_KEY's page.
static_assert(STORE_SECTIONS[0].cat == ITEM_CHRISTMAS && storeKeyEquals(STORE_SECTIONS[0].key, STORE_CHRISTMAS_KEY),
              "the Christmas section must use STORE_CHRISTMAS_KEY");

// Whether `section` is offered right now: every section always, except Christmas (COM-637),
// which is only listed or reachable while isChristmasStoreOpen(), or while the Advent calendar
// (COM-655) is on sale, which opens it from Nov 15 with the calendar alone.
static bool isStoreSectionShown(const StoreSection& section) {
    return section.cat != ITEM_CHRISTMAS || isChristmasStoreOpen() || isAdventCalendarOnSale();
}

// The section that sells `cat` (or a non-catalog value like ITEM_RIGHT_ARM_SLOT). Every category has one.
static const StoreSection& storeSectionFor(ItemCategory cat) {
    for (int i = 0; i < STORE_SECTION_COUNT; i++) {
        if (STORE_SECTIONS[i].cat == cat) return STORE_SECTIONS[i];
    }
    return STORE_SECTIONS[0];
}

// Whether the item currently on flash sale is sold in `section`, so the landing page can mark
// that section's button. Uses the same store-only lookup as purchases, so an item the store
// isn't listing right now (e.g. Haunted Pumpkin Patch outside October) never marks a section.
static bool storeSectionHasSale(const StoreSection& section) {
    if (!isFlashSaleActive()) return false;
    if (section.cat == ITEM_RIGHT_ARM_SLOT) return strcmp(currentFlashSale.itemId, "right_arm_slot") == 0;
    if (section.cat == ITEM_COMBO) return findCombo(currentFlashSale.itemId) >= 0;
    if (section.cat == ITEM_CHRISTMAS) {
        if (strcmp(currentFlashSale.itemId, ADVENT_CALENDAR_ID) == 0) return isAdventCalendarOnSale();
        int combo = findCombo(currentFlashSale.itemId);
        if (combo >= 0) return STORE_COMBOS[combo].christmas;
        ItemCategory cat;
        int idx;
        return isChristmasStoreOpen() && findChristmasStoreItem(currentFlashSale.itemId, cat, idx);
    }
    return findCatalogIndex(section.cat, currentFlashSale.itemId, true) >= 0;
}

// Whether `section` has an item the user hasn't been shown yet (COM-517): its catalog has grown
// past its seen*Count (a firmware update appended an item), or the Right Arm Slot was never seen.
// Combos have no seen tracking, so they're never NEW, and neither is the Christmas section
// (COM-637): it only appears for the season (December, plus the Advent calendar from Nov 15),
// which is announcement enough (see isStoreCatalogEntry()).
static bool storeSectionHasNew(const StoreSection& section) {
    if (section.cat == ITEM_RIGHT_ARM_SLOT) return !configMgr.config().seenRightArmSlot;
    if (section.cat == ITEM_COMBO || section.cat == ITEM_CHRISTMAS) return false;
    return storeCatalogStoreCount(section.cat) > storeSeenCount(section.cat);
}

// True whenever any store section is NEW. Since opening a section is what marks it seen, the
// device's points flash stays on until every section with something new has been opened (or All).
static bool hasNewStoreItems() {
    for (int i = 0; i < STORE_SECTION_COUNT; i++) {
        if (storeSectionHasNew(STORE_SECTIONS[i])) return true;
    }
    return false;
}

// Marks everything in `section` as seen, clearing its NEW badge. Returns whether anything changed,
// so the caller only saves when it has to. Combos have nothing to mark.
static bool markStoreSectionSeen(const StoreSection& section) {
    if (!storeSectionHasNew(section)) return false;
    if (section.cat == ITEM_RIGHT_ARM_SLOT) configMgr.config().seenRightArmSlot = true;
    else storeSeenCount(section.cat) = (uint8_t)storeCatalogStoreCount(section.cat);
    return true;
}

// Marks every section seen: the All page, and the end of the first-run wizard, since nothing in
// the store is "new" to someone who has never seen it.
static bool markAllStoreSectionsSeen() {
    bool changed = false;
    for (int i = 0; i < STORE_SECTION_COUNT; i++) changed |= markStoreSectionSeen(STORE_SECTIONS[i]);
    return changed;
}

// The landing page: the balance, an All button (COM-516), which shows NEW or SALE whenever a
// section it lists does, then one button per section (COM-506), tagged NEW (COM-517) and SALE.
// Opening the menu marks nothing seen; only opening a section does.
static String storePurchaseMessage();  // defined with the section pages below

static void sendStoreLandingPage(uint32_t points) {
    String page = loadPage(CONFIG_STORE_HTML);
    page.replace("%%POINTS%%", String(points));
    String sections;
    bool anyNew = false;
    bool anySale = false;
    for (int i = 0; i < STORE_SECTION_COUNT; i++) {
        const StoreSection& section = STORE_SECTIONS[i];
        if (!isStoreSectionShown(section)) continue;
        sections += "<a class='nav' href='/config/store?s=";
        sections += section.key;
        sections += "'>";
        sections += section.title;
        if (storeSectionHasNew(section)) {  // never Combos, so All can take it as is
            sections += STORE_TAG_NEW;
            anyNew = true;
        }
        if (storeSectionHasSale(section)) {
            sections += STORE_TAG_SALE;
            // All leaves combos and the Christmas section out (it lists the Christmas items in
            // their own sections), so neither marks All; an item on sale still does via its section.
            if (section.cat != ITEM_COMBO && section.cat != ITEM_CHRISTMAS) anySale = true;
        }
        sections += "</a>\n";
    }
    String all = "<a class='nav' href='/config/store?s=";
    all += STORE_ALL_KEY;
    all += "'>All";
    if (anyNew) all += STORE_TAG_NEW;
    if (anySale) all += STORE_TAG_SALE;
    all += "</a>\n";
    page.replace("%%SECTIONS%%", all + sections);
    String msg = "";
    if (wm.server->hasArg("welcome")) {
        msg = "<div class='banner ok'>Welcome! Here's 70 points to get started.</div>";
    } else if (wm.server->hasArg("cheat")) {
        msg = "<div class='banner ok'>Points added!</div>";
    }
    // Coupons (from the Advent calendar, COM-655, or the admin page, COM-882) and vouchers are
    // spent from any item's row, so say so up front where they'd otherwise be easy to forget.
    uint8_t coupons = configMgr.config().adventCoupons, vouchers = configMgr.config().adventVouchers;
    if (coupons || vouchers) {
        msg += "<div class='banner ok'>You have ";
        if (coupons) {
            msg += String(coupons);
            msg += coupons == 1 ? " coupon (50% off one item)" : " coupons (50% off one item each)";
        }
        if (coupons && vouchers) msg += " and ";
        if (vouchers) {
            msg += String(vouchers);
            msg += vouchers == 1 ? " Christmas voucher (one free item)" : " Christmas vouchers (one free item each)";
        }
        msg += ". Use them from a single item's row (not bundles or the Advent calendar; a coupon "
               "isn't offered on an item that's already on sale).</div>";
    }
    msg += storePurchaseMessage();  // e.g. a purchase redirected here because its section closed
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

// The Advent calendar's store row (COM-655): legendary, named for the year it's for, and Owned
// once bought for this year. Coupons and vouchers can't pay for it.
static void appendAdventCalendarRow(String& html, uint32_t points, const char* from) {
    char label[24];
    snprintf(label, sizeof(label), "Advent Calendar %d", localYear());
    appendStoreItemRow(html, ADVENT_CALENDAR_ID, "#FFD400", "", label, STORE_COST_LEGENDARY,
                       ownsAdventCalendar() ? "Owned" : nullptr, "Buy for ", points, from, false, false);
}

// Appends `section`'s rows, as shown on its own page and on the All page (`fromAll`). Rows are
// tagged NEW from the seen counts as they are before this visit marks the section seen.
static void appendStoreSectionRows(String& rows, const StoreSection& section, uint32_t points, bool fromAll) {
    // Where a buy form returns to (see appendBuyFormOpen()): All, the Christmas section (whose
    // items belong to other sections), or else the item's own section.
    const char* from = fromAll ? STORE_ALL_KEY : section.cat == ITEM_CHRISTMAS ? STORE_CHRISTMAS_KEY : nullptr;
    if (section.cat == ITEM_RIGHT_ARM_SLOT) {
        appendStoreItemRow(rows, "right_arm_slot", nullptr, "", "Right Arm Slot", STORE_COST_RIGHT_ARM_SLOT,
                           configMgr.config().rightArmSlotUnlocked ? "Owned" : nullptr, "Buy for ", points, from,
                           !configMgr.config().seenRightArmSlot);
    } else if (section.cat == ITEM_COMBO) {
        for (int i = 0; i < STORE_COMBO_COUNT; i++) {
            if (isComboOnSale(i)) appendComboRow(rows, i, points, from);
        }
    } else if (section.cat == ITEM_CHRISTMAS) {
        // The Advent calendar (COM-655) while it's on sale, then the December-only items
        // (COM-637) and their bundle. Never NEW (see isStoreCatalogEntry()).
        if (isAdventCalendarOnSale()) appendAdventCalendarRow(rows, points, from);
        if (!isChristmasStoreOpen()) return;
        for (const CatalogRef& ref : CHRISTMAS_STORE_ITEMS) appendStoreRow(rows, ref.cat, ref.idx, points, from, false);
        for (int i = 0; i < STORE_COMBO_COUNT; i++) {
            if (STORE_COMBOS[i].christmas) appendComboRow(rows, i, points, from);
        }
    } else {
        // White isn't a CAT_COLORS[] entry (it's the always-available default, equipped via
        // EQUIP_NONE — see the comment above that catalog) but the wizard and Dress page both
        // list it as an explicit choice, so show it here too rather than have it look missing.
        if (section.cat == ITEM_CAT_COLOR) rows += "<div class='item'><span>Cat - White</span><span class='owned'>Owned</span></div>\n";
        // The strip's free default isn't a STRIP_COLORS[] entry either (COM-888).
        if (section.cat == ITEM_STRIP_COLOR) rows += "<div class='item'><span>Strip - Default</span><span class='owned'>Owned</span></div>\n";
        // A seen*Count counts store entries, not indexes: in ACCESSORIES[] and ROOM_THEMES[] the
        // store entries aren't a contiguous prefix (theme-week exclusives sit between them), so
        // a row is NEW when its rank among the catalog's store entries is past the seen count.
        // The rank counts every store entry, even the October-only Pumpkin Patch when it's
        // hidden, the same way storeCatalogStoreCount() does. The December-only Christmas items
        // aren't counted entries, so they take no rank and are never NEW.
        int seen = storeSeenCount(section.cat);
        int rank = 0;
        for (int i = 0; i < ITEM_CATALOG_COUNTS[section.cat]; i++) {
            bool isNew = isStoreCatalogEntry(section.cat, i) && rank++ >= seen;
            if (isStoreItem(section.cat, i)) appendStoreRow(rows, section.cat, i, points, from, isNew);
        }
    }
}

// A section's note paragraph, or "" if it has none. The Christmas section's note depends on the
// month: before December it only holds the Advent calendar (COM-655).
static String storeSectionNote(const StoreSection& section) {
    const char* note = section.note;
    const char* adventNote = nullptr;
    if (section.cat == ITEM_CHRISTMAS && isAdventCalendarOnSale()) {
        adventNote = "The Advent calendar has a door to open every day from Dec 1 to 25 and is on sale "
                     "until Dec 24. It's for this Christmas only.";
        note = isChristmasStoreOpen()
                   ? "The other Christmas items are on sale through December 31, and anything you buy is yours to keep all year."
                   : "More Christmas items arrive on Dec 1.";
    }
    if (!note && !adventNote) return "";
    String html = "<p style='color:#888'>";
    if (adventNote) {
        html += adventNote;
        if (note) html += " ";
    }
    if (note) html += note;
    html += "</p>";
    return html;
}

// The purchase-result banner for a section or All page, from the redirect's saved/err args.
static String storePurchaseMessage() {
    if (wm.server->hasArg("saved")) return "<div class='banner ok'>Purchase complete.</div>";
    if (wm.server->hasArg("err")) {
        String err = wm.server->arg("err");
        if (err == "funds") return "<div class='banner err'>Not enough points.</div>";
        if (err == "owned") return "<div class='banner err'>You already own that item.</div>";
        if (err == "save") return "<div class='banner err'>Purchase failed to save — please try again.</div>";
        if (err == "pay") return "<div class='banner err'>That coupon or voucher can't be used on this item.</div>";
        if (err == "closed") return "<div class='banner err'>That item isn't on sale right now.</div>";
    }
    return "";
}

// One section's page: its items, the balance and any purchase result (COM-506).
static void sendStoreSectionPage(const StoreSection& section, uint32_t points) {
    String page = loadPage(CONFIG_STORE_SECTION_HTML);
    page.replace("%%TITLE%%", section.title);
    page.replace("%%NOTE%%", storeSectionNote(section));
    page.replace("%%POINTS%%", String(points));
    String rows;
    appendStoreSectionRows(rows, section, points, false);
    page.replace("%%ITEMS%%", rows);
    page.replace("%%MSG%%", storePurchaseMessage());
    sendHtmlPage(page);
}

// The All page (COM-516): every section in STORE_SECTIONS[] order except Combos and Christmas
// (COM-637), each under its own heading, through the section page template. Both are left out
// because they only repackage items All already lists one by one. The whole catalog is far bigger than one section, so it's
// streamed as a chunked response, one section at a time, rather than built as one String: the
// peak heap use stays about one section page's, however many items the store grows to.
static void sendStoreAllPage(uint32_t points) {
    String page = loadPage(CONFIG_STORE_SECTION_HTML);
    page.replace("%%TITLE%%", "All");
    page.replace("%%NOTE%%", "");
    page.replace("%%POINTS%%", String(points));
    page.replace("%%MSG%%", storePurchaseMessage());
    int split = page.indexOf("%%ITEMS%%");
    if (split < 0) {  // the template lost its %%ITEMS%% slot: don't stream a garbled page
        sendHtmlPage(page);
        return;
    }
    String tail = page.substring(split + strlen("%%ITEMS%%"));
    page.remove(split);
    wm.server->sendHeader("Cache-Control", "no-store");  // same reason as sendHtmlPage()
    wm.server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    wm.server->send(200, "text/html", "");
    wm.server->sendContent(page);
    page = String();  // free the head before building sections
    for (int i = 0; i < STORE_SECTION_COUNT; i++) {
        const StoreSection& section = STORE_SECTIONS[i];
        // Combos and the Christmas section only repackage items All already lists one by one.
        if (section.cat == ITEM_COMBO || section.cat == ITEM_CHRISTMAS) continue;
        String chunk = "<h3>";
        chunk += section.title;
        chunk += "</h3>\n";
        chunk += storeSectionNote(section);
        appendStoreSectionRows(chunk, section, points, true);
        wm.server->sendContent(chunk);
    }
    // An empty chunk ends a chunked response, so only the final sendContent("") may be empty
    // (every section chunk has at least its heading).
    if (tail.length()) wm.server->sendContent(tail);
    wm.server->sendContent("");  // ends the chunked response
}

// /config/store shows the section menu; /config/store?s=<key> shows that section, and
// ?s=all every section (COM-516). An unknown key falls back to the menu.
//
// Seen tracking (COM-517): the menu marks nothing seen, a section page marks only its own section
// and All marks every section, which is what clears their NEW badges and, once no section is NEW,
// the device's points flash. Each page is sent before it's marked, so its rows still show NEW on
// this visit. A failed save only leaves the badges up until the next visit, so there's no rollback.
static void handleConfigStoreGet() {
    uint32_t points = configMgr.config().points;
    String key = wm.server->arg("s");
    bool seenChanged = false;
    if (key == STORE_ALL_KEY) {
        sendStoreAllPage(points);
        seenChanged = markAllStoreSectionsSeen();
    } else {
        const StoreSection* section = nullptr;
        for (int i = 0; i < STORE_SECTION_COUNT; i++) {
            if (key == STORE_SECTIONS[i].key && isStoreSectionShown(STORE_SECTIONS[i])) section = &STORE_SECTIONS[i];
        }
        if (section) {
            sendStoreSectionPage(*section, points);
            seenChanged = markStoreSectionSeen(*section);
        } else {
            sendStoreLandingPage(points);
        }
    }
    if (seenChanged) configMgr.save();
}

static void handleConfigBadgesGet() {
    uint32_t xp = configMgr.config().totalXp;
    uint32_t level = levelForXp(xp);
    String page = loadPage(CONFIG_BADGES_HTML);
    String msg = "";
    if (wm.server->hasArg("reset")) {
        msg = "<div class='banner ok'>Badge progress has been reset.</div>";
    } else if (wm.server->hasArg("err")) {
        String err = wm.server->arg("err");
        if (err == "resetConfirm") msg = "<div class='banner err'>Type \"reset\" exactly to confirm.</div>";
        else if (err == "resetSave") msg = "<div class='banner err'>Reset failed to save — please try again.</div>";
    }
    page.replace("%%MSG%%", msg);
    page.replace("%%LEVEL%%", String(level));
    page.replace("%%MEDALCOLOR%%", String(medalColorHexForLevel(level)));
    page.replace("%%XP%%", String(xp));
    page.replace("%%XPTONEXT%%", String(xpToNextLevel(xp)));
    page.replace("%%MILESTONES%%", String(level / MILESTONE_LEVEL_INTERVAL));
    page.replace("%%BONUS%%", String(MILESTONE_BONUS_POINTS));
    page.replace("%%INTERVAL%%", String(MILESTONE_LEVEL_INTERVAL));
    sendHtmlPage(page);
}

// Zeros lifetime XP (and therefore the derived level, back to 1) without touching the
// separate spendable Points balance or anything already bought in the Store — this only
// rewinds badge/medal progress. Lives in the Badges page's own "Danger Zone". Requires
// typing "reset" to guard against an accidental submit, same pattern as
// handleConfigResetPost(). Deliberately does NOT reset highestMilestoneLevel — otherwise
// re-leveling after this reset would re-pay milestone bonus points already earned, an
// unlimited points farm via repeated resets (see awardXp()).
static void handleConfigBadgesResetPost() {
    if (wm.server->arg("confirm") != "reset") {
        wm.server->sendHeader("Location", "/config/badges?err=resetConfirm");
        wm.server->send(302, "text/plain", "");
        return;
    }
    uint32_t prevXp = configMgr.config().totalXp;
    configMgr.config().totalXp = 0;
    if (!configMgr.save()) {
        configMgr.config().totalXp = prevXp;  // roll back in-memory state since persistence failed
        wm.server->sendHeader("Location", "/config/badges?err=resetSave");
        wm.server->send(302, "text/plain", "");
        return;
    }
    dirty.animal = true;  // redraw the on-device medal at level 1
    wm.server->sendHeader("Location", "/config/badges?reset=1");
    wm.server->send(302, "text/plain", "");
}

// Easter egg: grants an arbitrary number of points, reached only via the hidden field
// revealed by tapping the store heading 7 times in a row (see CONFIG_STORE_HTML's inline
// script). Non-positive or unreasonably large amounts are silently ignored rather than
// erroring — this is a debug cheat, not a validated form.
static void handleConfigStoreCheatPost() {
    long amount = wm.server->arg("amount").toInt();
    if (amount > 0 && amount <= 1000000) {
        configMgr.config().points += (uint32_t)amount;
        AwardXpResult xpResult = awardXp((uint32_t)amount);
        if (xpResult.leveledUp) triggerFireworks(xpResult.bonusPoints);
        configMgr.save();
    }
    wm.server->sendHeader("Location", "/config/store?cheat=1");
    wm.server->send(302, "text/plain", "");
}

// Wipes the entire config — cat name/schedule, city/timezone, and all gamification
// state — back to AppConfig's defaults. Lives in the Backup page's "Danger Zone" (see
// CONFIG_BACKUP_HTML). Requires typing "reset" to guard against an accidental submit.
static void handleConfigResetPost() {
    if (wm.server->arg("confirm") != "reset") {
        wm.server->sendHeader("Location", "/config/backup?err=resetConfirm");
        wm.server->send(302, "text/plain", "");
        return;
    }
    AppConfig prevConfig = configMgr.config();
    configMgr.resetToDefaults();
    if (!configMgr.save()) {
        configMgr.config() = prevConfig;  // roll back in-memory state since persistence failed
        wm.server->sendHeader("Location", "/config/backup?err=resetSave");
        wm.server->send(302, "text/plain", "");
        return;
    }
    // Same side effects handleConfigCityPost() applies when latitude/longitude/utc change,
    // since resetToDefaults() resets those too.
    ntpClient.setTimeOffset(configMgr.config().utcOffsetSeconds);
    lastWeatherFetch = millis() - WEATHER_UPDATE_INTERVAL_MS - 1;
    dirty.header = true;
    dirty.animal = true;
    dirty.animalBg = true;  // reset clears any equipped room theme back to default
    dirty.strip = true;     // ... and the strip color
    wm.server->sendHeader("Location", "/config/backup?reset=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigBackupGet() {
    String page = loadPage(CONFIG_BACKUP_HTML);
    page.replace("%%EXPORT_JSON%%", htmlEscape(configMgr.exportBackupJson()));
    String msg = "";
    if (wm.server->hasArg("saved")) {
        msg = "<div class='banner ok'>Backup restored.</div>";
    } else if (wm.server->hasArg("reset")) {
        msg = "<div class='banner ok'>Everything has been reset.</div>";
    } else if (wm.server->hasArg("err")) {
        String err = wm.server->arg("err");
        if (err == "empty") msg = "<div class='banner err'>Paste or choose a backup file first.</div>";
        else if (err == "parse") msg = "<div class='banner err'>That doesn't look like a valid backup file.</div>";
        else if (err == "save") msg = "<div class='banner err'>Restore failed to save — please try again.</div>";
        else if (err == "resetConfirm") msg = "<div class='banner err'>Type \"reset\" exactly to confirm.</div>";
        else if (err == "resetSave") msg = "<div class='banner err'>Reset failed to save — please try again.</div>";
    }
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

static void handleConfigBackupExportGet() {
    wm.server->sendHeader("Content-Disposition", "attachment; filename=\"cat-clock-backup.json\"");
    wm.server->send(200, "application/json", configMgr.exportBackupJson());
}

static void handleConfigBackupPost() {
    String json = wm.server->arg("json");
    json.trim();
    if (json.length() == 0) {
        wm.server->sendHeader("Location", "/config/backup?err=empty");
        wm.server->send(302, "text/plain", "");
        return;
    }
    // importBackupJson() merges into the live config, so keep a copy to roll back to if the
    // restore can't be persisted (same idea as the store purchase handler's rollback).
    AppConfig prevConfig = configMgr.config();
    if (!configMgr.importBackupJson(json)) {
        wm.server->sendHeader("Location", "/config/backup?err=parse");
        wm.server->send(302, "text/plain", "");
        return;
    }
    if (!configMgr.save()) {
        configMgr.config() = prevConfig;  // roll back in-memory state since persistence failed
        wm.server->sendHeader("Location", "/config/backup?err=save");
        wm.server->send(302, "text/plain", "");
        return;
    }
    // Same side effects handleConfigCityPost() applies when latitude/longitude/utc change,
    // since a restored backup may carry a different city/timezone than what's currently set.
    ntpClient.setTimeOffset(configMgr.config().utcOffsetSeconds);
    lastWeatherFetch = millis() - WEATHER_UPDATE_INTERVAL_MS - 1;
    dirty.header = true;
    dirty.animal = true;  // name/points/owned/equipped items may have changed
    dirty.animalBg = true;  // restored backup may carry a different equipped room theme
    dirty.strip = true;     // ... or strip color
    wm.server->sendHeader("Location", "/config/backup?saved=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigUpdateGet() {
    String page = loadPage(CONFIG_UPDATE_HTML);
    page.replace("%%CURRENT_VERSION%%", htmlEscape(FIRMWARE_VERSION));
    String lastChecked = "never";
    if (configMgr.config().lastUpdateCheckEpoch > 0) {
        uint32_t now = ntpClient.getEpochTime();
        uint32_t ago = now > configMgr.config().lastUpdateCheckEpoch ? now - configMgr.config().lastUpdateCheckEpoch : 0;
        lastChecked = htmlEscape(configMgr.config().lastUpdateCheckVersion) + " (" + String(ago / 60) + " min ago)";
    }
    page.replace("%%LAST_CHECKED%%", lastChecked);
    page.replace("%%AUTOUPDATE_CHECKED%%", configMgr.config().autoUpdateEnabled ? "checked" : "");
    String msg = "";
    if (wm.server->hasArg("saved")) {
        msg = "<div class='banner ok'>Saved.</div>";
    } else if (wm.server->hasArg("checked")) {
        // A found-and-applied update responds separately and reboots before reaching
        // this page (see handleConfigUpdateCheckPost), so landing here after a check
        // always means one of: skipped, failed, or already up to date.
        if (lastUpdateCheckSkipped) msg = "<div class='banner ok'>Check skipped — this is a dev build with nothing to compare against.</div>";
        else if (lastUpdateCheckFailed) msg = "<div class='banner err'>Check failed — see serial log.</div>";
        else msg = "<div class='banner ok'>Already up to date.</div>";
    }
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

static void handleConfigUpdatePost() {
    configMgr.config().autoUpdateEnabled = wm.server->hasArg("autoUpdate");
    configMgr.save();
    wm.server->sendHeader("Location", "/config/update?saved=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigUpdateCheckPost() {
    bool wasEnabled = configMgr.config().autoUpdateEnabled;
    configMgr.config().autoUpdateEnabled = true;  // manual check always runs regardless of the toggle
    OtaCheckResult result = performUpdateCheckOnly();
    configMgr.config().autoUpdateEnabled = wasEnabled;
    configMgr.save();

    if (!lastUpdateCheckFailed && !lastUpdateCheckSkipped && result.updateAvailable) {
        // Respond now, before applyFoundUpdate() blocks on the download+flash+reboot —
        // otherwise the browser just sees a dropped connection instead of this message.
        String page = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<style>" + String(FPSTR(CONFIG_STYLE)) + "</style></head><body>"
            "<h2>Found " + htmlEscape(result.latestVersion) + "</h2>"
            "<p>Installing now — the device will reboot when done. This page won't update further.</p>"
            "</body></html>";
        sendHtmlPage(page);
        applyFoundUpdate(result);  // reboots on success; only returns on failure
        return;
    }

    wm.server->sendHeader("Location", "/config/update?checked=0");
    wm.server->send(302, "text/plain", "");
}

// Human-readable summary of lastFlashSalePollStatus/currentFlashSale for the /config/admin/flashsale
// page — same "surface exactly why nothing happened" idea as the update page's skipped/failed
// banners above.
static String flashSalePollStatusText() {
    switch (lastFlashSalePollStatus) {
        case FlashSalePollStatus::NeverPolled:
            return "Never polled yet (polls automatically every " + String(FLASH_SALE_POLL_INTERVAL_MS / 60000UL) + " min, or use \"Poll now\" below).";
        case FlashSalePollStatus::SkippedNoUrl:
            return "Skipped — no API URL configured (set one below, or rebuild with CAT_BUDDY_API_URL set).";
        case FlashSalePollStatus::SkippedNoCaCert:
            return "Skipped — the configured URL is https:// but no CA is pinned in this firmware build (CAT_BUDDY_API_CA_CERT). Use a http:// URL for local testing instead.";
        case FlashSalePollStatus::Failed:
            return "Last poll failed: " + htmlEscape(lastFlashSalePollDetail);
        case FlashSalePollStatus::SkippedUnknownItem:
            return "Last poll succeeded, but the sale was skipped — " + htmlEscape(lastFlashSalePollDetail) + ".";
        case FlashSalePollStatus::NoActiveSale:
            return "Last poll succeeded — no active sale right now.";
        case FlashSalePollStatus::Ok: {
            String s = "Last poll succeeded — <strong>" + htmlEscape(lastFlashSalePollDetail) + "</strong> on sale";
            s += isFlashSaleActive() ? " (currently active)." : " (window not active right now).";
            return s;
        }
    }
    return "";
}

static void handleConfigFlashSaleGet() {
    String page = loadPage(CONFIG_FLASHSALE_HTML);
    page.replace("%%POLL_STATUS%%", flashSalePollStatusText());
    page.replace("%%POLL_HTTP_CODE%%", lastFlashSalePollHttpCode == 0 ? "(no request made)" : String(lastFlashSalePollHttpCode));
    page.replace("%%POLL_RAW_BODY%%", lastFlashSalePollRawBody.length() ? htmlEscape(lastFlashSalePollRawBody) : "(empty)");
    String msg = "";
    if (wm.server->hasArg("checked")) msg = "<div class='banner ok'>Polled — see status below.</div>";
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

static void handleConfigFlashSaleCheckPost() {
    fetchFlashSale();
    wm.server->sendHeader("Location", "/config/admin/flashsale?checked=1");
    wm.server->send(302, "text/plain", "");
}

// Formats a YYYYMMDD date-only int as "YYYY-MM-DD", for pre-filling an <input type=date>. 0
// (unset) formats as "".
static String dateToInputValue(int32_t yyyymmdd) {
    if (yyyymmdd <= 0) return "";
    int y = yyyymmdd / 10000, mo = (yyyymmdd / 100) % 100, d = yyyymmdd % 100;
    char buf[12];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, mo, d);
    return String(buf);
}

// Parses an <input type=date> value ("YYYY-MM-DD") into a YYYYMMDD int. Returns 0 on parse
// failure.
static int32_t parseDateInput(const String& s) {
    int y, mo, d;
    if (sscanf(s.c_str(), "%d-%d-%d", &y, &mo, &d) != 3) return 0;
    return (int32_t)y * 10000 + (int32_t)mo * 100 + (int32_t)d;
}

static constexpr const char* MONTH_ABBREV[] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};

// Formats a YYYYMMDD date-only int as "Aug 24, 2026", for the human-readable status line —
// e.g. via formatDateRange() below.
static String formatDate(int32_t yyyymmdd) {
    int y = yyyymmdd / 10000, mo = (yyyymmdd / 100) % 100, d = yyyymmdd % 100;
    if (mo < 1 || mo > 12) return String(yyyymmdd);  // malformed, fall back to raw digits
    return String(MONTH_ABBREV[mo - 1]) + " " + String(d) + ", " + String(y);
}

// Formats a start/end YYYYMMDD pair as "Aug 24 – Aug 31, 2026" (year shown once, at the end)
// when both dates share a year, or "Dec 28, 2026 – Jan 3, 2027" (full date on both sides)
// when a range spans a year boundary.
static String formatDateRange(int32_t startDate, int32_t endDate) {
    int startYear = startDate / 10000, endYear = endDate / 10000;
    if (startYear == endYear) {
        int mo = (startDate / 100) % 100, d = startDate % 100;
        String startPart = (mo >= 1 && mo <= 12) ? (String(MONTH_ABBREV[mo - 1]) + " " + String(d)) : String(startDate);
        return startPart + " \xE2\x80\x93 " + formatDate(endDate);  // "\xE2\x80\x93" = en dash (UTF-8)
    }
    return formatDate(startDate) + " \xE2\x80\x93 " + formatDate(endDate);
}

// Human-readable summary of the locally-stored birthday range for the
// /config/admin/themeweek page.
static String themeWeekStatusText() {
    int32_t startDate = configMgr.config().themeWeekBirthdayStartDate;
    int32_t endDate   = configMgr.config().themeWeekBirthdayEndDate;
    if (startDate == 0 || endDate == 0) return "No birthday scheduled.";

    String s = "Birthday: <strong>" + formatDateRange(startDate, endDate) + "</strong>";
    if (isBirthdayWeekActive()) {
        s += " (currently active).";
    } else {
        int64_t now = flashSaleNow();
        int64_t end = (int64_t)addOneCalendarDay(endDate) * 10000;
        s += (now >= 0 && now >= end) ? " (already ended)." : " (not active yet).";
    }
    return s;
}

/**
 * One-line summary of the Halloween theme week for the /config/admin/themeweek page: the
 * override mode, and in Auto mode whether it's active now or held off by an overlapping
 * birthday.
 *
 * @return HTML-safe status text.
 */
static String halloweenStatusText() {
    uint8_t mode = configMgr.config().themeWeekHalloweenMode;
    if (mode == HALLOWEEN_MODE_OFF) return "Halloween: <strong>off</strong> (won't apply).";
    if (mode == HALLOWEEN_MODE_PREVIEW) {
        return String("Halloween: <strong>preview</strong> (forced on, with the Oct 31 ghost)") +
               (isBirthdayWeekActive() ? ", waiting for the birthday to end." : ".");
    }
    String s = "Halloween: <strong>Oct 24 \xE2\x80\x93 Oct 31</strong>, automatic";
    if (!isHalloweenWeekActive())      s += " (not active now).";
    else if (isBirthdayWeekActive())   s += " (birthday is showing instead).";
    else                               s += " (currently active).";
    return s;
}

/**
 * One-line summary of the Christmas theme week for the /config/admin/themeweek page, the same
 * shape as halloweenStatusText().
 *
 * @return HTML-safe status text.
 */
static String christmasStatusText() {
    uint8_t mode = configMgr.config().themeWeekChristmasMode;
    if (mode == CHRISTMAS_MODE_OFF) return "Christmas: <strong>off</strong> (won't apply).";
    // Birthday always wins; Halloween only overlaps Christmas while one of them is in Preview.
    const char* shadow = isBirthdayWeekActive() ? "the birthday" : isHalloweenWeekActive() ? "Halloween" : nullptr;
    if (mode == CHRISTMAS_MODE_PREVIEW) {
        return String("Christmas: <strong>preview</strong> (forced on, with the Dec 25 presents)") +
               (shadow ? String(", waiting for ") + shadow + " to end." : String("."));
    }
    String s = "Christmas: <strong>Dec 1 \xE2\x80\x93 Dec 26</strong>, automatic";
    if (!isChristmasWeekActive()) s += " (not active now).";
    else if (shadow)              s += String(" (") + shadow + " is showing instead).";
    else                          s += " (currently active).";
    return s;
}

/**
 * One-line summary of the Advent calendar (COM-655) for the /config/admin/themeweek page: whether
 * it's owned this year, how many doors are open, and the unspent coupons and vouchers.
 *
 * @return HTML-safe status text.
 */
static String adventStatusText() {
    const AppConfig& c = configMgr.config();
    String s = "Advent calendar: ";
    if (ownsAdventCalendar()) {
        s += "<strong>owned for ";
        s += String(c.adventYear);
        s += "</strong>, ";
        s += String(advent::openedCount(c.adventOpened));
        s += "/25 doors opened";
    } else {
        s += "<strong>not owned this year</strong>";
        s += isAdventCalendarOnSale() ? " (on sale now)" : " (on sale Nov 15 \xE2\x80\x93 Dec 24)";
    }
    s += ". Coupons: ";
    s += String(c.adventCoupons);
    s += ", vouchers: ";
    s += String(c.adventVouchers);
    s += ".";
    return s;
}

static void handleConfigThemeWeekGet() {
    String page = loadPage(CONFIG_THEMEWEEK_HTML);
    page.replace("%%STATUS%%", themeWeekStatusText());
    page.replace("%%HALLOWEEN_STATUS%%", halloweenStatusText());
    uint8_t mode = configMgr.config().themeWeekHalloweenMode;
    page.replace("%%HW_AUTO%%",    mode == HALLOWEEN_MODE_AUTO    ? " selected" : "");
    page.replace("%%HW_PREVIEW%%", mode == HALLOWEEN_MODE_PREVIEW ? " selected" : "");
    page.replace("%%HW_OFF%%",     mode == HALLOWEEN_MODE_OFF     ? " selected" : "");
    page.replace("%%CHRISTMAS_STATUS%%", christmasStatusText());
    uint8_t xmode = configMgr.config().themeWeekChristmasMode;
    page.replace("%%XM_AUTO%%",    xmode == CHRISTMAS_MODE_AUTO    ? " selected" : "");
    page.replace("%%XM_PREVIEW%%", xmode == CHRISTMAS_MODE_PREVIEW ? " selected" : "");
    page.replace("%%XM_OFF%%",     xmode == CHRISTMAS_MODE_OFF     ? " selected" : "");
    page.replace("%%ADVENT_STATUS%%", adventStatusText());
    {
        uint8_t day = configMgr.config().adventPreviewDay;
        String options = day == 0 ? "<option value='0' selected>All doors</option>" : "<option value='0'>All doors</option>";
        for (int d = 1; d <= advent::DOOR_COUNT; d++) {
            options += "<option value='";
            options += String(d);
            options += d == day ? "' selected>Dec " : "'>Dec ";
            options += String(d);
            options += "</option>";
        }
        page.replace("%%ADVENT_DAY_OPTIONS%%", options);
    }
    page.replace("%%START_VALUE%%", dateToInputValue(configMgr.config().themeWeekBirthdayStartDate));
    page.replace("%%END_VALUE%%", dateToInputValue(configMgr.config().themeWeekBirthdayEndDate));
    String msg = "";
    if (wm.server->hasArg("scheduled")) msg = "<div class='banner ok'>Scheduled — see status below.</div>";
    else if (wm.server->hasArg("cleared")) msg = "<div class='banner ok'>Cleared.</div>";
    else if (wm.server->hasArg("halloween")) msg = "<div class='banner ok'>Halloween mode saved.</div>";
    else if (wm.server->hasArg("christmas")) msg = "<div class='banner ok'>Christmas mode saved.</div>";
    else if (wm.server->hasArg("adventday")) msg = "<div class='banner ok'>Advent preview day saved.</div>";
    else if (wm.server->hasArg("adventreset")) msg = "<div class='banner ok'>Advent calendar reset.</div>";
    else if (wm.server->hasArg("err")) msg = "<div class='banner err'>End date must be on or after the start date.</div>";
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

// advent::HtmlSink that appends to an Arduino String.
static void appendToString(void* ctx, const char* text) {
    *static_cast<String*>(ctx) += text;
}

/**
 * GET /config/admin/advent (COM-804): the Advent calendar's status, which door is "today" (the
 * Preview day while Christmas is in Preview, as on the clock) and a row per door. Read-only; a
 * calendar not owned this year shows every door shut, since adventOpened still holds the last
 * year's doors until the next purchase resets it.
 */
static void handleConfigAdventGet() {
    const AppConfig& c = configMgr.config();
    const bool owned = ownsAdventCalendar(), preview = isChristmasPreview();
    const int mmdd = localTodayMmdd();
    const int today = adventTodayDoor();
    const int highlight = advent::highlightDoor(mmdd, preview, c.adventPreviewDay);

    String page = loadPage(CONFIG_ADVENT_HTML);
    page.replace("%%ADVENT_STATUS%%", adventStatusText());
    String todayText;
    if (preview) {
        todayText = c.adventPreviewDay == 0
            ? String("Christmas is in <strong>Preview</strong>, acting as every day at once.")
            : "Christmas is in <strong>Preview</strong>, acting as <strong>Dec " + String(c.adventPreviewDay) + "</strong>.";
        if (!owned) todayText += " The calendar isn't owned this year, so no door can be opened.";
    } else if (mmdd < 0) {
        todayText = "The clock hasn't synced its time yet.";
    } else if (highlight > 0) {
        todayText = "Today is <strong>Dec " + String(highlight) + "</strong>.";
    } else if (mmdd >= 1226 && mmdd <= 1231) {
        todayText = owned ? "Christmas is over; missed doors can still be opened until Dec 31."
                          : "Christmas is over.";
    } else {
        todayText = "Doors open from Dec 1.";
    }
    page.replace("%%ADVENT_TODAY%%", todayText);

    String doors;
    doors.reserve(4096);
    advent::appendDoorTable(appendToString, &doors, owned ? c.adventOpened : 0, today, highlight,
                            owned ? adventGiftLabel : nullptr);
    page.replace("%%DOORS%%", doors);
    sendHtmlPage(page);
}

/**
 * GET /config/admin/coupons (COM-882): the unspent 50%-off coupon count and a button that adds
 * one. The count is the one the Advent calendar's doors add to, so the store treats both alike.
 */
static void handleConfigCouponsGet() {
    const uint8_t count = configMgr.config().adventCoupons;
    String page = loadPage(CONFIG_COUPONS_HTML);
    String msg = "";
    if (wm.server->arg("err") == "save") {
        msg = "<div class='banner err'>The coupon couldn't be saved. Please try again.</div>";
    } else {
        if (wm.server->hasArg("added")) msg = "<div class='banner ok'>Coupon added.</div>";
        if (count == UINT8_MAX) msg += "<p>That's the most coupons the clock can hold, so no more can be added.</p>";
    }
    page.replace("%%MSG%%", msg);
    page.replace("%%COUNT%%", String(count));
    page.replace("%%DISABLED%%", count == UINT8_MAX ? " disabled style='background:#333;color:#777'" : "");
    sendHtmlPage(page);
}

/**
 * POST /config/admin/coupons/add (COM-882): adds one coupon, stopping at 255, and redirects back
 * to the page so a reload can't add another. A failed save takes the coupon back.
 */
static void handleConfigCouponsAddPost() {
    uint8_t& coupons = configMgr.config().adventCoupons;
    const char* location = "/config/admin/coupons?added=1";
    if (coupons == UINT8_MAX) {
        location = "/config/admin/coupons";  // the page itself says it's full
    } else {
        coupons++;
        if (!configMgr.save()) {
            coupons--;
            location = "/config/admin/coupons?err=save";
        }
    }
    wm.server->sendHeader("Location", location);
    wm.server->send(302, "text/plain", "");
}

static void handleConfigThemeWeekSetPost() {
    int32_t start = parseDateInput(wm.server->arg("start"));
    int32_t end   = parseDateInput(wm.server->arg("end"));
    if (start == 0 || end == 0 || end < start) {
        wm.server->sendHeader("Location", "/config/admin/themeweek?err=1");
        wm.server->send(302, "text/plain", "");
        return;
    }
    configMgr.config().themeWeekBirthdayStartDate = start;
    configMgr.config().themeWeekBirthdayEndDate   = end;
    configMgr.save();
    checkThemeWeekTransition();  // apply immediately if the new range is already active
    wm.server->sendHeader("Location", "/config/admin/themeweek?scheduled=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigThemeWeekClearPost() {
    configMgr.config().themeWeekBirthdayStartDate = 0;
    configMgr.config().themeWeekBirthdayEndDate   = 0;
    configMgr.save();
    checkThemeWeekTransition();  // revert immediately if it was currently applied
    wm.server->sendHeader("Location", "/config/admin/themeweek?cleared=1");
    wm.server->send(302, "text/plain", "");
}

/**
 * Shared body of the per-theme Auto/Preview/Off POST handlers: parses `mode` (auto, preview or
 * off, the same 0/1/2 values for every theme), stores it in `field`, and runs
 * checkThemeWeekTransition() straight away so Preview applies and Off reverts on this request.
 * Redirects to the theme-week page with `?<flag>=1`, or answers 400 for an unknown mode.
 *
 * @param field The theme's mode field in AppConfig.
 * @param flag  Query flag for the "saved" banner, e.g. "halloween".
 */
static void handleThemeWeekModePost(uint8_t& field, const char* flag) {
    static_assert(HALLOWEEN_MODE_AUTO == CHRISTMAS_MODE_AUTO && HALLOWEEN_MODE_PREVIEW == CHRISTMAS_MODE_PREVIEW &&
                  HALLOWEEN_MODE_OFF == CHRISTMAS_MODE_OFF, "theme-week modes share one encoding");
    String m = wm.server->arg("mode");
    uint8_t mode;
    if (m == "auto")         mode = HALLOWEEN_MODE_AUTO;
    else if (m == "preview") mode = HALLOWEEN_MODE_PREVIEW;
    else if (m == "off")     mode = HALLOWEEN_MODE_OFF;
    else {
        wm.server->send(400, "text/plain", "Invalid mode");
        return;
    }
    field = mode;
    configMgr.save();
    checkThemeWeekTransition();
    wm.server->sendHeader("Location", String("/config/admin/themeweek?") + flag + "=1");
    wm.server->send(302, "text/plain", "");
}

/**
 * POST /config/admin/themeweek/halloween: saves the Halloween override (`mode` = auto,
 * preview or off) and runs checkThemeWeekTransition() straight away, so Preview applies and
 * Off reverts on this request. Redirects back to the theme-week page, or answers 400 for an
 * unknown mode.
 */
static void handleConfigThemeWeekHalloweenPost() {
    handleThemeWeekModePost(configMgr.config().themeWeekHalloweenMode, "halloween");
}

/**
 * POST /config/admin/themeweek/christmas: saves the Christmas override, the same way as
 * handleConfigThemeWeekHalloweenPost().
 */
static void handleConfigThemeWeekChristmasPost() {
    handleThemeWeekModePost(configMgr.config().themeWeekChristmasMode, "christmas");
}

/**
 * POST /config/admin/themeweek/advent-day: saves the Advent calendar's Preview day (`day` = 0 for
 * all doors, or 1–25), which only applies while Christmas is in Preview. 400 for anything else.
 */
static void handleConfigAdventDayPost() {
    String arg = wm.server->arg("day");
    int day = arg.toInt();
    if (arg.length() == 0 || day < 0 || day > advent::DOOR_COUNT || (day == 0 && arg != "0")) {
        wm.server->send(400, "text/plain", "Invalid day");
        return;
    }
    configMgr.config().adventPreviewDay = (uint8_t)day;
    configMgr.save();
    wm.server->sendHeader("Location", "/config/admin/themeweek?adventday=1");
    wm.server->send(302, "text/plain", "");
}

/**
 * POST /config/admin/themeweek/advent-reset: shuts every Advent door again and forgets the gift
 * record, and with `ownership` also un-buys this year's calendar. For testing: rewards already
 * granted (points, items, coupons, vouchers) are kept. Repaints the backdrop, since opened
 * ornaments hang on the Christmas Night, Frosted Christmas Tree and Cozy Fireplace trees.
 */
static void handleConfigAdventResetPost() {
    AppConfig& c = configMgr.config();
    c.adventOpened = 0;
    c.adventGifts = 0xFFFFFFFF;
    if (wm.server->hasArg("ownership")) c.adventYear = 0;
    configMgr.save();
    dirty.animal = dirty.animalBg = true;
    wm.server->sendHeader("Location", "/config/admin/themeweek?adventreset=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigCatPost() {
    int   hunger  = wm.server->arg("hunger").toInt();
    int   boredom = wm.server->arg("boredom").toInt();
    int   sickCooldown = wm.server->arg("sickCooldown").toInt();
    int   forceSickMinutes = wm.server->arg("forceSickMinutes").toInt();
    int   thirstForceMinutes = wm.server->arg("thirstForceMinutes").toInt();
    int   forceThirstMinutes = wm.server->arg("forceThirstMinutes").toInt();
    int   sleepBed = 0, sleepWake = 0;
    bool  sleepBedOk  = parseHHMM(wm.server->arg("sleepBed"),  sleepBed);
    bool  sleepWakeOk = parseHHMM(wm.server->arg("sleepWake"), sleepWake);
    if (hunger < 1 || hunger > 1440 || boredom < 1 || boredom > 1440
        || sickCooldown < 1 || sickCooldown > 168
        || forceSickMinutes < 0 || forceSickMinutes > 1440
        || thirstForceMinutes < 1 || thirstForceMinutes > 1440
        || forceThirstMinutes < 0 || forceThirstMinutes > 1440
        || !sleepBedOk || !sleepWakeOk) {
        wm.server->send(400, "text/plain", "Invalid values");
        return;
    }
    configMgr.config().hungerMinutes    = hunger;
    configMgr.config().boredomMinutes   = boredom;
    configMgr.config().sickCooldownHours = sickCooldown;
    if (forceSickMinutes > 0) forceSickDeadlineMs = millis() + (unsigned long)forceSickMinutes * 60000UL;
    configMgr.config().thirstForceMinutes = thirstForceMinutes;
    if (forceThirstMinutes > 0) forceThirstDeadlineMs = millis() + (unsigned long)forceThirstMinutes * 60000UL;
    configMgr.config().sleepBedMinutes  = sleepBed;
    configMgr.config().sleepWakeMinutes = sleepWake;
    configMgr.save();
    dirty.animal = true;
    wm.server->sendHeader("Location", "/config/cat?saved=1");
    wm.server->send(302, "text/plain", "");
}

static void handleConfigCityPost() {
    float lat = wm.server->arg("lat").toFloat();
    float lon = wm.server->arg("lon").toFloat();
    int   utc = wm.server->arg("utc").toInt();
    if (lat < -90.0f || lat > 90.0f || lon < -180.0f || lon > 180.0f || utc < -50400 || utc > 50400) {
        wm.server->send(400, "text/plain", "Invalid values");
        return;
    }
    configMgr.config().latitude         = lat;
    configMgr.config().longitude        = lon;
    configMgr.config().utcOffsetSeconds = utc;
    configMgr.save();
    ntpClient.setTimeOffset(utc);
    lastWeatherFetch = millis() - WEATHER_UPDATE_INTERVAL_MS - 1;
    dirty.header = true;
    wm.server->sendHeader("Location", "/config/city?saved=1");
    wm.server->send(302, "text/plain", "");
}

// Sends the purchase result back to the section the item is sold in (COM-506), so buying keeps
// the user on that section's page, or to the All page when the form posted from=all (COM-516), or
// to the Christmas section for from=christmas (COM-637). Only those exact values are honoured, so
// the arg can't redirect anywhere else. `cat` is ITEM_RIGHT_ARM_SLOT for the Right Arm Slot.
static void redirectToStoreSection(ItemCategory cat, const char* query) {
    String from = wm.server->arg("from");
    String location = "/config/store?s=";
    location += from == STORE_ALL_KEY ? STORE_ALL_KEY
              : from == STORE_CHRISTMAS_KEY ? STORE_CHRISTMAS_KEY
              : storeSectionFor(cat).key;
    location += "&";
    location += query;
    wm.server->sendHeader("Location", location);
    wm.server->send(302, "text/plain", "");
}

// Buys STORE_COMBOS[comboIdx] (COM-507): charges comboPrice()'s pro-rated price and grants every
// item not owned yet (a stuffy's first copy only). Equips nothing, unlike a single purchase,
// since a combo spans several slots. A failed save rolls back the points and every bit it set.
static void purchaseCombo(int comboIdx) {
    const StoreCombo& combo = STORE_COMBOS[comboIdx];
    ComboPrice p = comboPrice(combo);
    if (p.missing == 0) {
        redirectToStoreSection(ITEM_COMBO, "err=owned");
        return;
    }
    if (configMgr.config().points < p.charge) {
        redirectToStoreSection(ITEM_COMBO, "err=funds");
        return;
    }
    // Remember which items this purchase granted, so a failed save clears only those.
    bool granted[STORE_COMBO_MAX_ITEMS] = {};
    configMgr.config().points -= p.charge;
    for (int i = 0; i < combo.itemCount; i++) {
        ItemCategory cat;
        int idx;
        if (!findComboItem(combo, combo.items[i], cat, idx) || storeItemOwned(cat, idx)) continue;
        setStoreItemOwned(cat, idx, true);
        granted[i] = true;
    }
    if (!configMgr.save()) {
        configMgr.config().points += p.charge;
        for (int i = 0; i < combo.itemCount; i++) {
            ItemCategory cat;
            int idx;
            if (granted[i] && findComboItem(combo, combo.items[i], cat, idx)) setStoreItemOwned(cat, idx, false);
        }
        redirectToStoreSection(ITEM_COMBO, "err=save");
        return;
    }
    dirty.animal = true;
    redirectToStoreSection(ITEM_COMBO, "saved=1");
}

/**
 * Buys this year's Advent calendar (COM-655) at the legendary price, or its flash-sale price.
 * Recording the year is what makes it owned (see ownsAdventCalendar()), and a new purchase starts
 * with every door shut and no gifts recorded. Coupons and vouchers won from last year's calendar
 * are kept. A failed save rolls everything back.
 */
static void purchaseAdventCalendar() {
    if (!isAdventCalendarOnSale()) {
        redirectToStoreSection(ITEM_CHRISTMAS, "err=closed");
        return;
    }
    if (ownsAdventCalendar()) {
        redirectToStoreSection(ITEM_CHRISTMAS, "err=owned");
        return;
    }
    AppConfig& c = configMgr.config();
    uint32_t cost = flashSalePrice(ADVENT_CALENDAR_ID, STORE_COST_LEGENDARY);
    if (c.points < cost) {
        redirectToStoreSection(ITEM_CHRISTMAS, "err=funds");
        return;
    }
    uint32_t prevPoints = c.points, prevOpened = c.adventOpened, prevGifts = c.adventGifts;
    uint16_t prevYear = c.adventYear;
    c.points -= cost;
    c.adventYear = (uint16_t)localYear();
    c.adventOpened = 0;
    c.adventGifts = 0xFFFFFFFF;
    if (!configMgr.save()) {
        c.points = prevPoints;
        c.adventYear = prevYear;
        c.adventOpened = prevOpened;
        c.adventGifts = prevGifts;
        redirectToStoreSection(ITEM_CHRISTMAS, "err=save");
        return;
    }
    dirty.animal = true;  // the points balance, and the gift icon if a door is already openable
    redirectToStoreSection(ITEM_CHRISTMAS, "saved=1");
}

// POST /save-config/store: buys `item`. `pay` (COM-655) spends a coupon or voucher instead
// of the full price: "coupon" pays half (not with a flash sale on the item, since both are 50%),
// "voucher" pays nothing. Neither works on a combo or on the calendar itself.
static void handleConfigStorePost() {
    String item = wm.server->arg("item");
    String pay = wm.server->arg("pay");
    bool payCoupon = pay == "coupon", payVoucher = pay == "voucher";
    if (pay.length() && !payCoupon && !payVoucher) {
        wm.server->send(400, "text/plain", "Unknown payment");
        return;
    }
    if (item == ADVENT_CALENDAR_ID) {
        if (pay.length()) redirectToStoreSection(ITEM_CHRISTMAS, "err=pay");
        else purchaseAdventCalendar();
        return;
    }
    int comboIdx = findCombo(item);
    if (comboIdx >= 0) {
        if (pay.length()) redirectToStoreSection(ITEM_COMBO, "err=pay");
        else purchaseCombo(comboIdx);
        return;
    }
    uint32_t cost;
    bool alreadyOwned;
    ItemCategory cat;
    int idx;
    // Store-only lookup (isStoreItem()): the theme-week-exclusive entries (DIY-108, in
    // ROOM_THEMES[]/ACCESSORIES[]/GLASSES[]) must never be purchasable here, no matter what
    // item id is posted.
    if (!findStoreItem(item, cat, idx)) {
        wm.server->send(400, "text/plain", "Unknown item");
        return;
    }
    if (idx >= 0) {
        CatalogEntry e = catalogEntry(cat, idx);
        cost = flashSalePrice(e.id, e.cost);
        // Stuffies can be bought twice (DIY-106) — only maxed at 2 copies counts as
        // "already owned" here; owning just the 1st copy still allows this same item id
        // to be bought again for the 2nd, handled in the purchase branch below.
        alreadyOwned = (cat == ITEM_STUFFY ? configMgr.config().ownedStuffiesSecond : ownedItems(cat)) & (1u << idx);
    } else {
        cost = flashSalePrice("right_arm_slot", STORE_COST_RIGHT_ARM_SLOT);
        alreadyOwned = configMgr.config().rightArmSlotUnlocked;
    }
    if (alreadyOwned) {
        redirectToStoreSection(cat, "err=owned");
        return;
    }
    uint32_t baseCost = storeItemCost(cat, idx);
    if (payCoupon) {
        if (configMgr.config().adventCoupons == 0 || cost != baseCost) {
            redirectToStoreSection(cat, "err=pay");
            return;
        }
        cost = adventCouponPrice(baseCost);
    } else if (payVoucher) {
        if (configMgr.config().adventVouchers == 0) {
            redirectToStoreSection(cat, "err=pay");
            return;
        }
        cost = 0;
    }
    if (configMgr.config().points < cost) {
        redirectToStoreSection(cat, "err=funds");
        return;
    }

    configMgr.config().points -= cost;
    if (payCoupon) configMgr.config().adventCoupons--;
    if (payVoucher) configMgr.config().adventVouchers--;
    // 1st copy already owned — this purchase is for the 2nd copy (DIY-106). Doesn't touch
    // equippedStuffy/equippedStuffyRight; the user picks which arm gets it via the dressing
    // room, same as unlocking the right arm slot doesn't auto-equip either.
    bool secondStuffy = cat == ITEM_STUFFY && (configMgr.config().ownedStuffies & (1u << idx));
    // Snapshot the slot an auto-equip below may overwrite, so a failed save restores it too
    // rather than leaving it pointing at an item that's no longer owned.
    uint8_t* equipped = idx >= 0 ? equippedItemField(cat) : nullptr;
    uint8_t prevEquipped = equipped ? *equipped : EQUIP_NONE;
    if (idx < 0) {
        configMgr.config().rightArmSlotUnlocked = true;  // starts empty — see equippedStuffyRightIndex()
    } else if (secondStuffy) {
        configMgr.config().ownedStuffiesSecond |= (1u << idx);
    } else {
        setItemOwned(cat, idx, true);
        // A newly bought item becomes equipped, except a toy — a toy shares the right-arm slot
        // with a stuffy (DIY-110), so buying one shouldn't silently switch the slot away from
        // whatever's already equipped there. Same reasoning as why buying a stuffy never
        // auto-equips it to the right arm either.
        if (cat != ITEM_TOY) *equippedItemField(cat) = idx;
    }
    if (!configMgr.save()) {
        // Roll back in-memory state since persistence failed.
        configMgr.config().points += cost;
        if (payCoupon) configMgr.config().adventCoupons++;
        if (payVoucher) configMgr.config().adventVouchers++;
        if (idx < 0) configMgr.config().rightArmSlotUnlocked = false;
        else if (secondStuffy) configMgr.config().ownedStuffiesSecond &= ~(1u << idx);
        else setItemOwned(cat, idx, false);
        if (equipped) *equipped = prevEquipped;
        redirectToStoreSection(cat, "err=save");
        return;
    }
    dirty.animal = true;
    dirty.animalBg = true;  // a newly bought room theme auto-equips, changing the backdrop
    if (cat == ITEM_STRIP_COLOR) dirty.strip = true;  // so does a strip color
    redirectToStoreSection(cat, "saved=1");
}

/**
 * Appends one dressing-room radio option.
 *
 * @param valuePrefix Prepended to `value` in the posted value ("stuffy:" / "toy:" for the
 *     combined right-arm field), or "".
 * @param webColor CSS color for the label, or nullptr for an uncolored label.
 * @param disabled Greys out the option and disables its radio.
 * @param note Raw text after the label, inside the option (e.g. " (also on left arm)"), or "".
 */
static void appendPickRadio(String& html, const char* field, const char* valuePrefix, const char* value,
                            const char* label, const char* webColor, bool checked,
                            bool disabled = false, const char* note = "") {
    html += "<label class='pick";
    if (disabled) html += " disabled";
    html += "'><input type='radio' name='";
    html += field;
    html += "' value='";
    html += valuePrefix;
    html += value;
    html += "'";
    if (checked) html += " checked";
    if (disabled) html += " disabled";
    html += "> ";
    if (webColor) { html += "<span style='color:"; html += webColor; html += "'>"; }
    html += label;
    if (webColor) html += "</span>";
    html += note;
    html += "</label>";
}

static const char NOT_OWNED_HTML[] = "<p style='color:#888'>Not owned yet — visit the Store.</p>";

// A "None" option (labelled `noneLabel`) plus one option per owned entry of `cat`, or the not-owned
// notice if none
// are owned. Used by every single-slot picker on the dressing room page.
static String buildPickGroup(const char* field, ItemCategory cat, int equippedIdx, const char* noneLabel = "None") {
    uint32_t owned = ownedItems(cat);
    if (owned == 0) return NOT_OWNED_HTML;
    String html;
    appendPickRadio(html, field, "", "none", noneLabel, nullptr, equippedIdx < 0);
    for (int i = 0; i < ITEM_CATALOG_COUNTS[cat]; i++) {
        if (!(owned & (1u << i))) continue;
        CatalogEntry e = catalogEntry(cat, i);
        appendPickRadio(html, field, "", e.id, e.label, e.webColor, i == equippedIdx);
    }
    return html;
}

// One option per owned stuffy, shared by the left ("stuffy") and right-arm ("rightArm",
// values prefixed "stuffy:") slot pickers. `otherArmIdx` is the *other* slot's
// currently-equipped stuffy (< 0 if none): matching it greys out and disables that option
// here, so the user can't select a stuffy that's already on the other arm in the first place
// — see the same-stuffy-on-both-arms guard in handleConfigDressPost() below, which this keeps
// the user from ever needing to hit. Owning a 2nd copy of that stuffy (DIY-106) lifts the
// disable, since a 2nd copy means there's genuinely one for each arm — `otherArmNote` (e.g.
// " (also on right arm)") still shows so it's clear that arm is also wearing it.
static void appendStuffyRadios(String& html, const char* field, const char* valuePrefix,
                               int equippedIdx, int otherArmIdx, const char* otherArmNote) {
    uint16_t ownedStuffies = configMgr.config().ownedStuffies;
    uint16_t ownedStuffiesSecond = configMgr.config().ownedStuffiesSecond;
    for (int i = 0; i < STUFFY_COUNT; i++) {
        if (!(ownedStuffies & (1 << i))) continue;
        bool onOtherArm = (i == otherArmIdx);
        bool conflicts = onOtherArm && !(ownedStuffiesSecond & (1 << i));
        appendPickRadio(html, field, valuePrefix, STUFFIES[i].id, STUFFIES[i].label, nullptr,
                        i == equippedIdx, conflicts, onOtherArm ? otherArmNote : "");
    }
}

// Combined right-arm slot picker (DIY-110 restructure) — a single radio group covering both
// sub-categories that can occupy the shared right-arm slot (equippedRightArmKind), so
// picking one is an explicit either/or choice rather than the earlier priority-based
// implicit hide. Values are prefixed ("stuffy:<id>" / "toy:<id>") so
// handleConfigDressPost() can tell which sub-catalog a selection belongs to without having
// to search both by id — store item ids are already globally unique (assertStoreIdsUnique())
// but the prefix keeps the parsing explicit rather than relying on that. The stuffy half
// shares appendStuffyRadios()'s left/right conflict logic (a stuffy already on the left
// arm is disabled here unless a 2nd copy is owned, DIY-106); toys have no such conflict since
// they have no left-arm slot to clash with.
static String buildRightArmRadioOptions(int equippedLeftStuffyIdx) {
    uint16_t ownedToys = configMgr.config().ownedToys;
    uint8_t kind = configMgr.config().equippedRightArmKind;
    // Both resolvers are already -1 unless the slot's kind matches.
    int equippedToyIdx = equippedToyIndex();

    String options;
    appendPickRadio(options, "rightArm", "", "none", "None", nullptr,
                    kind != RIGHT_ARM_KIND_STUFFY && kind != RIGHT_ARM_KIND_TOY);
    appendStuffyRadios(options, "rightArm", "stuffy:", equippedStuffyRightIndex(), equippedLeftStuffyIdx,
                       " (also on left arm)");
    for (int i = 0; i < TOY_COUNT; i++) {
        if (!(ownedToys & (1 << i))) continue;
        appendPickRadio(options, "rightArm", "toy:", TOYS[i].id, TOYS[i].label, nullptr, i == equippedToyIdx);
    }
    return options;
}

static void handleConfigDressGet() {
    String page = loadPage(CONFIG_DRESS_HTML);

    page.replace("%%BLANKET_OPTIONS%%", buildPickGroup("blanketColor", ITEM_BLANKET, equippedBlanketIndex()));

    int equippedStuffyIdx = equippedStuffyIndex();
    String stuffyOptions = NOT_OWNED_HTML;
    if (configMgr.config().ownedStuffies != 0) {
        stuffyOptions = "";
        appendPickRadio(stuffyOptions, "stuffy", "", "none", "None", nullptr, equippedStuffyIdx < 0);
        appendStuffyRadios(stuffyOptions, "stuffy", "", equippedStuffyIdx, equippedStuffyRightIndex(),
                           " (also on right arm)");
    }
    page.replace("%%STUFFY_OPTIONS%%", stuffyOptions);

    String rightArmOptions;
    if (!configMgr.config().rightArmSlotUnlocked) {
        rightArmOptions = "<p style='color:#888'>Not unlocked yet — visit the Store.</p>";
    } else if (configMgr.config().ownedStuffies == 0 && configMgr.config().ownedToys == 0) {
        rightArmOptions = NOT_OWNED_HTML;
    } else {
        rightArmOptions = buildRightArmRadioOptions(equippedStuffyIdx);
    }
    page.replace("%%RIGHT_ARM_OPTIONS%%", rightArmOptions);

    page.replace("%%ROOM_THEME_OPTIONS%%", buildPickGroup("roomTheme", ITEM_ROOM_THEME, equippedRoomThemeIndex()));

    // Cat color has no "not owned" state (white is always available), and each color carries
    // a rename field next to its radio.
    uint8_t ownedCatColors = configMgr.config().ownedCatColors;
    int equippedCatColorIdx = equippedCatColorIndex();
    String catColorOptions;
    appendPickRadio(catColorOptions, "catColor", "", "none", "White", nullptr, equippedCatColorIdx < 0);
    catColorOptions += "<input name='name_white' maxlength='16' value='" + htmlEscape(getCatName(-1)) + "'>";
    for (int i = 0; i < CAT_COLOR_COUNT; i++) {
        if (!(ownedCatColors & (1 << i))) continue;
        appendPickRadio(catColorOptions, "catColor", "", CAT_COLORS[i].id, CAT_COLORS[i].label,
                        CAT_COLORS[i].webColor, i == equippedCatColorIdx);
        catColorOptions += "<input name='name_" + String(CAT_COLORS[i].id) + "' maxlength='16' value='"
                          + htmlEscape(getCatName(i)) + "'>";
    }
    page.replace("%%CAT_COLOR_OPTIONS%%", catColorOptions);

    page.replace("%%ACCESSORY_OPTIONS%%", buildPickGroup("accessory", ITEM_ACCESSORY, equippedAccessoryIndex()));
    page.replace("%%GLASSES_OPTIONS%%", buildPickGroup("glasses", ITEM_GLASSES, equippedGlassesIndex()));
    page.replace("%%BADGE_OPTIONS%%", buildPickGroup("badge", ITEM_BADGE, equippedBadgeIndex()));
    page.replace("%%STRIP_OPTIONS%%", buildPickGroup("stripColor", ITEM_STRIP_COLOR, equippedStripColorIndex(), "Default"));

    String msg = "";
    if (wm.server->hasArg("saved"))
        msg = "<div class='banner ok'>Saved.</div>";
    page.replace("%%MSG%%", msg);
    sendHtmlPage(page);
}

// Applies one single-slot equip field from the dressing room form: "none" unequips, a catalog
// id equips that entry if it's owned, and an absent/empty field leaves the slot alone. Sends a
// 400 and returns false for an unknown or unowned id, before touching the slot.
static bool applyEquipField(const char* field, ItemCategory cat, bool& changed) {
    String id = wm.server->arg(field);
    if (id.length() == 0) return true;
    int idx = EQUIP_NONE;
    if (id != "none") {
        idx = findCatalogIndex(cat, id, false);
        if (idx < 0 || !(ownedItems(cat) & (1u << idx))) {
            wm.server->send(400, "text/plain", "Invalid selection");
            return false;
        }
    }
    *equippedItemField(cat) = idx;
    changed = true;
    return true;
}

static void handleConfigDressPost() {
    bool changed = false;

    // A dressing-room page loaded before the right-arm restructure still posts the old
    // separate stuffyRight/toy field names, which no template generated after this update
    // ever emits (CONFIG_DRESS_HTML only has the combined "rightArm" field now) — so either
    // one present here can only mean a stale cached page. Checked first, before anything else
    // in this function mutates configMgr.config() (e.g. blanketColor just below writes
    // directly rather than through a local first) — a check placed after any such mutation
    // would let a rejected submission still leave that earlier write live in memory even
    // though the 400 skips configMgr.save(), the same in-memory/disk divergence the
    // stuffy/right-arm locals below are already careful to avoid (see DIY-56 review).
    if (wm.server->arg("rightArm").length() == 0 &&
        (wm.server->hasArg("stuffyRight") || wm.server->hasArg("toy"))) {
        wm.server->send(400, "text/plain", "Stale page — please reload the Dressing Room and try again");
        return;
    }

    // Validate every submitted name field up front, before any equip mutation below touches
    // configMgr.config() in memory, so a rejected name 400s atomically instead of leaving
    // in-memory equip state diverged from disk (see DIY-56 review).
    bool hasWhiteName = wm.server->hasArg("name_white");
    String whiteName = wm.server->arg("name_white");
    if (hasWhiteName && !sanitizeCatName(whiteName)) {
        wm.server->send(400, "text/plain", "Invalid name");
        return;
    }
    String colorNames[CAT_COLOR_COUNT];
    bool hasColorName[CAT_COLOR_COUNT] = {};
    for (int i = 0; i < CAT_COLOR_COUNT; i++) {
        if (!(configMgr.config().ownedCatColors & (1 << i))) continue;
        String argName = "name_" + String(CAT_COLORS[i].id);
        if (!wm.server->hasArg(argName)) continue;
        colorNames[i] = wm.server->arg(argName);
        if (!sanitizeCatName(colorNames[i])) {
            wm.server->send(400, "text/plain", "Invalid name");
            return;
        }
        hasColorName[i] = true;
    }

    if (!applyEquipField("blanketColor", ITEM_BLANKET, changed)) return;

    // A stuffy is one physical toy — the left (drawPeeking/drawFull) and right-arm
    // (drawHeld/drawHeldPeeking, DIY-64) slots are separate equip choices but must name
    // different stuffies. Both slots are resolved into local variables first — without
    // touching configMgr.config() — so the conflict check below can reject before anything
    // is mutated. Committing straight into configMgr.config() as each slot resolved (as this
    // used to) meant a rejected request could still leave the in-memory config (which
    // rendering reads live) holding the same stuffy on both arms, since the 400 return skips
    // configMgr.save() but not the earlier writes.
    int newStuffy = configMgr.config().equippedStuffy;
    bool stuffyChanged = false;
    String stuffyId = wm.server->arg("stuffy");
    if (stuffyId == "none") {
        newStuffy = EQUIP_NONE;
        stuffyChanged = true;
    } else if (stuffyId.length() > 0) {
        int idx = findCatalogIndex(ITEM_STUFFY, stuffyId, false);
        if (idx < 0 || !(configMgr.config().ownedStuffies & (1 << idx))) {
            wm.server->send(400, "text/plain", "Invalid selection");
            return;
        }
        newStuffy = idx;
        stuffyChanged = true;
    }

    // The right-arm slot (DIY-64) holds exactly one of a stuffy or a toy (DIY-110 restructure)
    // — a single combined field ("rightArm", values "none" / "stuffy:<id>" / "toy:<id>")
    // rather than the separate stuffyRight/toy fields this replaced, so the two are a real
    // either/or choice instead of two independently-settable fields that then needed a
    // priority rule to reconcile at draw time. Resolved into locals first, same reasoning as
    // newStuffy/stuffyChanged above — the same-stuffy-on-both-arms conflict check below must
    // see the fully-resolved kind before anything is mutated.
    int newStuffyRight = configMgr.config().equippedStuffyRight;
    int newToy = configMgr.config().equippedToy;
    int newRightArmKind = configMgr.config().equippedRightArmKind;
    bool rightArmChanged = false;
    String rightArmId = wm.server->arg("rightArm");
    if (rightArmId == "none") {
        newRightArmKind = RIGHT_ARM_KIND_NONE;
        rightArmChanged = true;
    } else if (rightArmId.startsWith("stuffy:")) {
        if (!configMgr.config().rightArmSlotUnlocked) {
            wm.server->send(400, "text/plain", "Right arm slot not unlocked");
            return;
        }
        int idx = findCatalogIndex(ITEM_STUFFY, rightArmId.substring(7), false);
        if (idx < 0 || !(configMgr.config().ownedStuffies & (1 << idx))) {
            wm.server->send(400, "text/plain", "Invalid selection");
            return;
        }
        newStuffyRight = idx;
        newRightArmKind = RIGHT_ARM_KIND_STUFFY;
        rightArmChanged = true;
    } else if (rightArmId.startsWith("toy:")) {
        if (!configMgr.config().rightArmSlotUnlocked) {
            wm.server->send(400, "text/plain", "Right arm slot not unlocked");
            return;
        }
        int idx = findCatalogIndex(ITEM_TOY, rightArmId.substring(4), false);
        if (idx < 0 || !(configMgr.config().ownedToys & (1 << idx))) {
            wm.server->send(400, "text/plain", "Invalid selection");
            return;
        }
        newToy = idx;
        newRightArmKind = RIGHT_ARM_KIND_TOY;
        rightArmChanged = true;
    } else if (rightArmId.length() > 0) {
        wm.server->send(400, "text/plain", "Invalid selection");
        return;
    }

    // Only enforced when this request actually touched a stuffy slot and the right arm's
    // resolved kind is a stuffy — a config from before this guard existed could already have
    // the same stuffy on both arms, and an unrelated field change (e.g. blanket color)
    // shouldn't 400 out just because that pre-existing state happens to conflict. Owning a
    // 2nd copy of the stuffy (DIY-106) lifts the conflict — there's genuinely one for each arm
    // in that case. The kind check matters now too: a stale equippedStuffyRight index that
    // happens to equal newStuffy must never trip this once the slot actually holds a toy or
    // nothing.
    if ((stuffyChanged || rightArmChanged) &&
        newRightArmKind == RIGHT_ARM_KIND_STUFFY &&
        newStuffy != EQUIP_NONE && newStuffy == newStuffyRight &&
        !(configMgr.config().ownedStuffiesSecond & (1 << newStuffy))) {
        wm.server->send(400, "text/plain", "Can't equip the same stuffy on both arms");
        return;
    }

    if (stuffyChanged) { configMgr.config().equippedStuffy = newStuffy; changed = true; }
    if (rightArmChanged) {
        configMgr.config().equippedRightArmKind = newRightArmKind;
        if (newRightArmKind == RIGHT_ARM_KIND_STUFFY) configMgr.config().equippedStuffyRight = newStuffyRight;
        else if (newRightArmKind == RIGHT_ARM_KIND_TOY) configMgr.config().equippedToy = newToy;
        changed = true;
    }

    if (!applyEquipField("roomTheme", ITEM_ROOM_THEME, changed)) return;

    if (!applyEquipField("catColor", ITEM_CAT_COLOR, changed)) return;  // "none" falls back to white, catBodyColor()

    if (!applyEquipField("accessory", ITEM_ACCESSORY, changed)) return;

    if (!applyEquipField("glasses", ITEM_GLASSES, changed)) return;

    if (!applyEquipField("badge", ITEM_BADGE, changed)) return;

    if (!applyEquipField("stripColor", ITEM_STRIP_COLOR, changed)) return;  // "none" is the default strip

    // Rename any owned cat (including white) — one optional field per color, submitted
    // alongside its radio button. Absent fields (e.g. a plain equip-only submission from
    // an older cached page) are left untouched rather than clobbered with an empty name.
    // Values were already validated above, before any mutation in this function ran.
    if (hasWhiteName) {
        setCatName(-1, whiteName);
        changed = true;
    }
    for (int i = 0; i < CAT_COLOR_COUNT; i++) {
        if (!hasColorName[i]) continue;
        setCatName(i, colorNames[i]);
        changed = true;
    }

    if (changed) {
        configMgr.save();
        dirty.animal = true;
        dirty.animalBg = true;  // equip/unequip changes the backdrop directly
        dirty.strip = true;     // ... and may change the strip color
    }
    wm.server->sendHeader("Location", "/config/dress?saved=1");
    wm.server->send(302, "text/plain", "");
}

// ── WiFi setup screens ────────────────────────────────────────────────────────
static void drawWifiConnecting(const String& ssid) {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("Connecting to", CX, 90, 2);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    tft.drawCentreString(ssid.c_str(), CX, 130, 4);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("please wait...", CX, 200, 2);
}

static void drawWifiPortal() {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawCentreString("Connect to WiFi:", CX, 70, 2);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    tft.drawCentreString("CYD-Clock", CX, 110, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawCentreString("then open browser:", CX, 175, 2);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString("192.168.4.1", CX, 210, 4);
}

static void drawSetupPrompt() {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawCentreString("Almost there!", CX, 70, 2);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("Complete setup at:", CX, 110, 2);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString(WiFi.localIP().toString().c_str(), CX, 150, 4);
}

static void drawOtaProgress(size_t written, size_t total) {
    static int lastPct = -1;
    int pct = total > 0 ? (int)(written * 100 / total) : 0;
    if (pct == lastPct) return;
    lastPct = pct;

    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("Updating firmware", CX, 90, 2);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    char pctStr[8];
    snprintf(pctStr, sizeof(pctStr), "%d%%", pct);
    tft.drawCentreString(pctStr, CX, 130, 4);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("do not power off", CX, 200, 2);
}

// Check step only — shared by the periodic loop() check and the manual "check now"
// button. Split out from the apply step so handleConfigUpdateCheckPost() can respond
// to the browser with "found, installing" *before* blocking on the download below.
static OtaCheckResult performUpdateCheckOnly() {
    lastUpdateCheckFailed  = false;
    lastUpdateCheckSkipped = false;
    if (!configMgr.config().autoUpdateEnabled) return OtaCheckResult{};

    OtaCheckResult result = otaClient.checkForUpdate(OTA_MANIFEST_URL, FIRMWARE_VERSION, OTA_ASSET_NAME);
    if (result.skipped) {
        lastUpdateCheckSkipped = true;
        return result;
    }
    if (result.checkFailed) {
        lastUpdateCheckFailed = true;
        return result;  // stay silent on the main screen, retry next interval
    }

    configMgr.config().lastUpdateCheckVersion = result.latestVersion;
    configMgr.config().lastUpdateCheckEpoch   = ntpClient.getEpochTime();
    configMgr.save();
    return result;
}

// Download + flash step — blocks (no async path without FreeRTOS task juggling);
// drawOtaProgress() is what keeps that from looking frozen. Reboots on success, so
// this only returns on failure.
static void applyFoundUpdate(const OtaCheckResult& result) {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(C_DIM, TFT_BLACK);
    tft.drawCentreString("Update found", CX, 90, 2);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    tft.drawCentreString(result.latestVersion.c_str(), CX, 130, 4);
    delay(1200);  // let it be read before the progress screen takes over

    drawOtaProgress(0, 1);
    OtaApplyResult applyResult = otaClient.applyUpdate(result.downloadUrl, drawOtaProgress);
    if (applyResult == OtaApplyResult::Success) {
        tft.fillScreen(TFT_BLACK);
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.drawCentreString("Rebooting...", CX, 130, 4);
        delay(500);
        ESP.restart();
    }

    // Flash failed or download failed — running firmware is untouched, retry next interval.
    lastUpdateCheckFailed = true;
    dirty.header = dirty.animal = dirty.strip = true;  // screen was overwritten
    dirty.animalBg = true;
}

// ── WiFiManager ───────────────────────────────────────────────────────────────
static void runWiFiManager(ConfigManager& cfg) {
    (void)cfg;  // config now managed exclusively via /config web page
    wm.setAPCallback([](WiFiManager*) { drawWifiPortal(); });
    wm.setTitle("Cat Control Panel");
    wm.setClass("invert");  // dark-mode base for elements CONFIG_STYLE doesn't target (.msg, dt/dd, etc.)
    wm.setCustomHeadElement(WM_CUSTOM_HEAD.c_str());
    wm.setCustomMenuHTML("<form action='/config' method='get'><button>Cat Control Panel</button></form><br/>");
    // "update" (WiFiManager's stock browser-upload OTA page) is intentionally left out
    // of this menu — it's surfaced instead from /config/update, alongside the DIY-41
    // auto-update controls. The route itself (server->on(R_update, ...)) is registered
    // unconditionally by WiFiManager regardless of menu membership, so /update still works.
    const char* menu[] = {"wifi", "custom", "info", "sep", "exit"};
    wm.setMenu(menu, 5);
    // Register every custom route from inside setWebServerCallback rather than after
    // wm.autoConnect() returns. The callback fires right after WiFiManager (re)creates its
    // webserver object, before any of its own server->on() calls (see
    // WiFiManager::setupHTTPServer()) — including the (re)creation that happens inside
    // autoConnect()'s blocking startConfigPortal() when there are no saved credentials.
    // getConfigPortalActive() is true only during that AP-mode phase (no WiFi yet) — skip
    // registration there so WiFiManager's own stock pages (SSID/password entry) run
    // untouched at 192.168.4.1, exactly as drawWifiPortal() tells the user to expect. Once
    // WiFi connects, autoConnect() returns and the app's explicit wm.startWebPortal() call
    // fires this same callback again with getConfigPortalActive() now false — that's when
    // "/" (and everything else, including the /setup wizard drawSetupPrompt() points users
    // at via their real LAN IP) actually gets wired up. WM_WebServer matches handlers in
    // registration order and stops at the first match, so "/" being registered first here
    // wins over WiFiManager's own root handler once we do register it (see
    // handleRootPage()'s comment for why that's unconditional from that point on).
    wm.setWebServerCallback([]() {
        if (wm.getConfigPortalActive()) {
            // Still choosing WiFi — send "/" straight to WiFiManager's own network-scan/
            // credential-entry page instead of falling through to its stock root menu
            // (which links to "custom"/"info"/"exit", none of which make sense before
            // WiFi is even configured). Registered here, before WiFiManager wires up its
            // own "/" handler, so it wins per the first-match-wins ordering noted above.
            wm.server->on("/", HTTP_GET, []() {
                wm.server->sendHeader("Location", "/wifi");
                wm.server->send(302, "text/plain", "");
            });
            return;
        }
        wm.server->on("/",                     HTTP_GET,  handleRootPage);
        wm.server->on("/config",               HTTP_GET,  handleConfigHome);
        wm.server->on("/config/admin",         HTTP_GET,  handleConfigAdminGet);
        wm.server->on("/setup",                HTTP_GET,  handleSetupGet);
        wm.server->on("/config/cat",           HTTP_GET,  handleConfigCatGet);
        wm.server->on("/config/city",          HTTP_GET,  handleConfigCityGet);
        wm.server->on("/config/store",         HTTP_GET,  handleConfigStoreGet);
        wm.server->on("/config/dress",         HTTP_GET,  handleConfigDressGet);
        wm.server->on("/config/badges",        HTTP_GET,  handleConfigBadgesGet);
        wm.server->on("/config/backup",        HTTP_GET,  handleConfigBackupGet);
        wm.server->on("/config/backup/export", HTTP_GET,  handleConfigBackupExportGet);
        wm.server->on("/config/update",        HTTP_GET,  handleConfigUpdateGet);
        wm.server->on("/config/update/check",  HTTP_POST, handleConfigUpdateCheckPost);
        wm.server->on("/config/admin/flashsale",       HTTP_GET,  handleConfigFlashSaleGet);
        wm.server->on("/config/admin/flashsale/check", HTTP_POST, handleConfigFlashSaleCheckPost);
        wm.server->on("/config/admin/themeweek",       HTTP_GET,  handleConfigThemeWeekGet);
        wm.server->on("/config/admin/themeweek/set",   HTTP_POST, handleConfigThemeWeekSetPost);
        wm.server->on("/config/admin/themeweek/clear", HTTP_POST, handleConfigThemeWeekClearPost);
        wm.server->on("/config/admin/themeweek/halloween", HTTP_POST, handleConfigThemeWeekHalloweenPost);
        wm.server->on("/config/admin/themeweek/christmas", HTTP_POST, handleConfigThemeWeekChristmasPost);
        wm.server->on("/config/admin/themeweek/advent-day",   HTTP_POST, handleConfigAdventDayPost);
        wm.server->on("/config/admin/themeweek/advent-reset", HTTP_POST, handleConfigAdventResetPost);
        wm.server->on("/config/admin/advent",                 HTTP_GET,  handleConfigAdventGet);
        wm.server->on("/config/admin/coupons",         HTTP_GET,  handleConfigCouponsGet);
        wm.server->on("/config/admin/coupons/add",     HTTP_POST, handleConfigCouponsAddPost);
        wm.server->on("/save-config/setup",        HTTP_POST, handleSetupPost);
        wm.server->on("/save-config/cat",          HTTP_POST, handleConfigCatPost);
        wm.server->on("/save-config/city",         HTTP_POST, handleConfigCityPost);
        wm.server->on("/save-config/store",        HTTP_POST, handleConfigStorePost);
        wm.server->on("/save-config/cheat",        HTTP_POST, handleConfigStoreCheatPost);
        wm.server->on("/save-config/reset",        HTTP_POST, handleConfigResetPost);
        wm.server->on("/save-config/badges-reset", HTTP_POST, handleConfigBadgesResetPost);
        wm.server->on("/save-config/dress",        HTTP_POST, handleConfigDressPost);
        wm.server->on("/save-config/backup",       HTTP_POST, handleConfigBackupPost);
        wm.server->on("/save-config/update",       HTTP_POST, handleConfigUpdatePost);
    });
    wm.autoConnect("CYD-Clock");
    wm.startWebPortal();
}

// ── Arduino ───────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    assertStoreIdsUnique();
    assertCombosValid();

    pinMode(TFT_BACKLIGHT_PIN, OUTPUT);
    digitalWrite(TFT_BACKLIGHT_PIN, HIGH);

    tft.init();
    tft.setRotation(0);
#if defined(BOARD_CYD)
    tft.invertDisplay(false);  // ST7789_Init.h hardcodes INVON; this panel needs INVOFF
#endif
    tft.fillScreen(TFT_BLACK);
    touchDriver.begin();

    configMgr.begin();
    configMgr.load();

    {
        WiFi.mode(WIFI_STA);  // init driver so esp_wifi_get_config can read NVS
        String ssid = wm.getWiFiSSID();
        if (ssid.length() > 0)
            drawWifiConnecting(ssid);
        else
            drawWifiPortal();
    }

    runWiFiManager(configMgr);

    ntpClient.begin();
    ntpClient.setTimeOffset(configMgr.config().utcOffsetSeconds);
    ntpClient.update();

    weather.fetch(configMgr.config().latitude, configMgr.config().longitude);
    lastWeatherFetch  = millis();
    lastUpdateCheck   = millis();
    lastFlashSalePoll = millis();

    // Confirms this boot is good before the *next* auto-update can overwrite the other
    // OTA slot — see STATUS.md's DIY-41 notes on what this actually guarantees under
    // PlatformIO's prebuilt Arduino core.
    if (weather.data().valid) {
        esp_ota_mark_app_valid_cancel_rollback();
    }

    tft.fillScreen(TFT_BLACK);

    cat.lastBlink = millis();
    // Status seeded on first updateCatStatus() call once NTP is synced
    // dirty flags are all true at declaration — first loop draws everything
}

void loop() {
    wm.process();
    ntpClient.update();

    unsigned long now = millis();
    if (peekUntilMs > 0 && now >= peekUntilMs) peekUntilMs = 0;  // peek expired

    // Firmware update check — the network check itself runs unconditionally, ahead of
    // the sleep-window and setup-prompt early returns below, so neither an overnight
    // sleep window nor an in-progress first-run setup can starve it for hours at a
    // time. The flash+reboot step is heavier (lights the screen full-brightness,
    // reboots the device) so it's deferred via otaUpdatePending until control reaches
    // past both of those early returns below — i.e. only once the device is awake and
    // past first-run setup.
    if (now - lastUpdateCheck > UPDATE_CHECK_INTERVAL_MS) {
        lastUpdateCheck = now;
        OtaCheckResult result = performUpdateCheckOnly();
        if (!lastUpdateCheckFailed && !lastUpdateCheckSkipped && result.updateAvailable) {
            pendingOtaUpdate  = result;
            otaUpdatePending  = true;
        }
    }

    // Flash-sale poll (DIY-79) — same placement/reasoning as the OTA check above: runs
    // unconditionally ahead of the sleep-window and setup-prompt early returns so an overnight
    // sleep window can't starve it, and it's a lightweight JSON GET (no flash/reboot) so there's
    // no need to defer it like the OTA apply step is.
    if (now - lastFlashSalePoll > FLASH_SALE_POLL_INTERVAL_MS) {
        lastFlashSalePoll = now;
        fetchFlashSale();
    }

    // Theme-week transition check (DIY-108, COM-379) — entirely local (no network involved),
    // so it just runs every tick rather than being gated behind a poll interval like the
    // flash-sale check above. The admin page's Set/Clear/Halloween-mode handlers also call this
    // directly so a change takes effect on the same request rather than waiting for the next tick.
    checkThemeWeekTransition();

    // First-run setup: hold on the "complete setup at <ip>" screen until the wizard (cat
    // color + name) has been finished. Checked ahead of the sleep window below so a fresh
    // device configured at night doesn't have its setup prompt preempted by the sleep screen.
    if (!configMgr.config().setupComplete) {
        if (!setupPromptActive) {
            drawSetupPrompt();
            setupPromptActive = true;
        }
        delay(50);
        return;
    }
    if (setupPromptActive) {
        setupPromptActive = false;
        tft.fillScreen(TFT_BLACK);
        dirty.header = dirty.animal = dirty.animalBg = dirty.strip = true;
    }

    {
        time_t epoch = ntpClient.getEpochTime();
        time_t utcCheck = epoch - (time_t)configMgr.config().utcOffsetSeconds;
        bool ntpSynced = utcCheck > 1000000000;  // sanity: must be a real NTP-synced time (post-2001)
        struct tm* tmNow = localtime(&epoch);
        int nowMinutes = tmNow->tm_hour * 60 + tmNow->tm_min;
        bool inSleepWindow = ntpSynced && isInSleepWindow(nowMinutes);
        asleep = inSleepWindow && peekUntilMs == 0;

        handleTouch();  // may start a peek if `asleep` was true

        bool sleepingNow = inSleepWindow && peekUntilMs == 0;  // re-check post-touch

        // Level-up fireworks — a full-screen takeover, so it fully owns the loop iteration
        // while active and skips the sleep screen / setup prompt / normal dirty-flag redraw
        // below. If the sleep window kicks in mid-animation, just cancel silently rather than
        // fighting for the screen — the level/bonus points were already recorded by awardXp(),
        // only the celebratory animation is skipped; nothing else is lost.
        if (fireworks.active) {
            if (sleepingNow) {
                fireworks.active = false;
            } else {
                updateFireworksAnim();
                delay(50);
                return;
            }
        }

        // Advent calendar (COM-655) — also a full-screen takeover while open, so it owns the
        // iteration the same way. The sleep window starting closes it. update() gets a fresh
        // millis() for the same reason as updateFireworksAnim(): the tap that opened it was
        // stamped after this iteration's `now`. Closing it, by a tap, the idle timeout or the
        // sleep window, repaints every zone, which also hangs any new ornament on the tree.
        {
            static bool adventWasOpen = false;
            if (adventUi.isOpen()) {
                if (sleepingNow) adventUi.close();
                else adventUi.update(millis());
            }
            if (adventUi.isOpen()) {
                adventWasOpen = true;
                delay(50);
                return;
            }
            if (adventWasOpen) {
                adventWasOpen = false;
                tft.fillScreen(TFT_BLACK);
                dirty.header = dirty.animal = dirty.strip = true;
                dirty.animalBg = true;
            }
        }

        bool wasPeekingAsleep = peekingAsleep;
        peekingAsleep = inSleepWindow && peekUntilMs > 0;       // re-check post-touch, mirrors sleepingNow
        // Force a clean repaint on any peekingAsleep transition — covers the sleep
        // window itself ending mid-peek, which otherwise wouldn't force a redraw and
        // could leave the blanket/bear scene stuck on screen after waking. The backdrop is
        // repainted too (COM-268): drawAnimal()'s per-frame clear only covers CAT_CX ± 50, and
        // the night scene's stuffies can reach past it (Sylveon's outer feeler and head bow, out
        // to x ~55 on the left slot and ~185 on the right), so without a full repaint those
        // pixels stay on the day screen after the peek ends. Once per transition, not per frame.
        if (peekingAsleep != wasPeekingAsleep) dirty.animal = dirty.animalBg = true;
        if (sleepingNow) {
            updateSleepScreen(now);
            delay(50);
            return;
        }
        if (sleepScreenActive) {
            sleepScreenActive = false;
            // Full clear: the sleep clock's last-drawn position may sit outside the
            // partial clear-rects the zone draws use, leaving stray digits behind otherwise.
            tft.fillScreen(TFT_BLACK);
            dirty.header = dirty.animal = dirty.strip = true;  // clean full repaint on wake/peek
            dirty.animalBg = true;  // fillScreen just wiped the zone's backdrop too
        }
    }

    // Apply any update found by the check above — only reached once we're awake and
    // past first-run setup (both early-return above this point otherwise), so a
    // sleeping or mid-setup device is never abruptly lit up full-brightness and
    // rebooted by an overnight or mid-wizard update.
    if (otaUpdatePending) {
        otaUpdatePending = false;
        applyFoundUpdate(pendingOtaUpdate);  // reboots on success; only returns on failure
    }

    // IP display expiry
    if (showIpUntilMs > 0 && now >= showIpUntilMs) {
        showIpUntilMs = 0;
        dirty.header  = true;
    }

    // Weather refresh
    if (now - lastWeatherFetch > WEATHER_UPDATE_INTERVAL_MS) {
        weather.fetch(configMgr.config().latitude, configMgr.config().longitude);
        lastWeatherFetch = now;
        dirty.header = true;
    }

    // Cat animation, hunger, boredom, and health status — frozen while peeking during
    // the sleep window so the sleeping scene stays calm and static (no blinking/hunger/
    // boredom/sick/thirst state changes).
    if (!peekingAsleep) {
        updateCatAnim();
        updateCatStatus();
        updateCatBoredom();
        updateCatHealth();
        updateCatThirst();
    }

    // Header tick — full redraw on minute change, seconds-only otherwise
    {
        static int prevSec = -1;
        static int prevMin = -1;
        time_t ep = ntpClient.getEpochTime();
        struct tm* tm = localtime(&ep);
        if (tm->tm_sec != prevSec) {
            prevSec = tm->tm_sec;
            if (tm->tm_min != prevMin) { prevMin = tm->tm_min; dirty.header = true; }
            else                        { dirty.headerTick = true; }
        }
    }

    // Points flash — while the store has an unseen new item, toggle the points balance's
    // color every 500ms; repaint once more with the flash off the moment it's cleared
    // (i.e. the user just opened the last store section with something new) so it doesn't linger mid-flash.
    {
        static unsigned long lastFlash = 0;
        static bool wasNew = false;
        bool isNew = hasNewStoreItems();
        if (isNew && now - lastFlash >= 500) {
            lastFlash = now;
            pointsFlashOn = !pointsFlashOn;
            drawPoints();
        } else if (!isNew && wasNew) {
            pointsFlashOn = false;
            drawPoints();
        }
        wasNew = isNew;
    }

    // Advent calendar gift icon (COM-655) — pulses every 500ms while a door is waiting, stays
    // steady while the calendar is only there to look back at, and is drawn or erased once more
    // whenever it appears or goes (e.g. the sleep window hiding it).
    {
        static unsigned long lastAdventPulse = 0;
        static bool wasShown = false, wasWaiting = false;
        bool shown = adventIconShown();
        bool waiting = shown && adventDoorWaiting();
        if (waiting && now - lastAdventPulse >= 500) {
            lastAdventPulse = now;
            adventIconLit = !adventIconLit;
            drawAdventIcon();
        } else if (shown != wasShown || waiting != wasWaiting) {
            adventIconLit = true;
            if (!peekingAsleep) drawAdventIcon();
        }
        wasShown = shown;
        wasWaiting = waiting;
    }

    // Sale flash — while any flash sale is active, toggle the "SALE!" banner's color every
    // 500ms; repaint once more with the flash off the moment the sale window ends so it
    // doesn't linger.
    {
        static unsigned long lastSaleFlash = 0;
        static bool wasSaleActive = false;
        bool saleActive = isFlashSaleActive();
        if (saleActive && now - lastSaleFlash >= 500) {
            lastSaleFlash = now;
            saleFlashOn = !saleFlashOn;
            drawSaleFlash();
        } else if (!saleActive && wasSaleActive) {
            saleFlashOn = false;
            drawSaleFlash();
        }
        wasSaleActive = saleActive;
    }

    // Hogwarts at Night's window flicker and shooting star (COM-378), and Haunted Pumpkin Patch's
    // lantern flicker and bat (COM-503); each is a no-op under any other theme.
    updateHogwartsNightAnim(now);
    updatePumpkinPatchAnim(now);
    updateCozyFireplaceAnim(now);

    // Care strip — repainted when meds lights up or greys out (the cat got sick or better), or when
    // all four buttons grey out for the sleep-window peek scene and light up again after it.
    {
        static bool wasSick = false, wasPeeking = false;
        const bool sick = cat.health == CatHealth::Sick;
        if (sick != wasSick || peekingAsleep != wasPeeking) dirty.strip = true;
        wasSick    = sick;
        wasPeeking = peekingAsleep;
    }

    if (dirty.header)             { drawHeader();      dirty.header     = false; dirty.headerTick = false; }
    else if (dirty.headerTick)   { drawHeaderTick();  dirty.headerTick = false; }
    if (dirty.animal)             { drawAnimal();                                dirty.animal = false; dirty.eyesOnly = false; dirty.hungerLines = false; dirty.zzzFx = false; }
    else if (dirty.eyesOnly)      { drawEyes(CAT_CX, CAT_CY, cat.eyeOpen);     dirty.eyesOnly = false; }
    else if (dirty.hungerLines)   { drawHungerLines(CAT_CX, CAT_CY, cat.rumbling); dirty.hungerLines = false; }
    else if (dirty.zzzFx)         { drawBoredomZzz(CAT_CX, CAT_CY, cat.napping);   dirty.zzzFx = false; }
    if (dirty.strip)              { drawCareStrip();                             dirty.strip = false; }

    delay(50);
}

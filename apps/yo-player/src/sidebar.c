// sidebar - implementation (see sidebar.h). Modelled on apps/swarm's chrome.c, which already drives a left
// icon rail with this exact focus model.

#include "sidebar.h"

#include "gfx.h"
#include "theme.h"
#include "pad.h"
#include "ui/label.h"
#include "ui/icon-font.h"
#include "ui-fonts.h"         // uiInitLabel / uiLabelYForCenter: the entry names are Manrope like all UI text
#include "i18n.h"             // (V3.1.0) tr: the names in the language in use
#include "ui-draw.h"          // rounded fills, uiWithAlpha, UI_SCREEN_W
#include "account.h"          // signed in or not: the account entry's name and icon
#include "downloads.h"        // getDownloadStatus: the download indicator
#include "button-repeat.h"    // (Test 16) UP/DOWN held walk on through the entries
#include <sys/sys_time.h>
#include <stdio.h>             // snprintf
#include <string.h>
#include <stdlib.h>            // (Test 33) malloc: the power symbol's pixels
#include <math.h>              // ... and its shape

// Ember's rail at 1920x1080. Collapsed (Bild 1 and 3) it is a 112-px column with no surface of its own: the
// accent logo tile, then one 64x64 slot per entry, 14 apart, and Settings alone at the foot.
#define LOGO_X         26
#define LOGO_Y         48         // the top of the safe area
#define LOGO_SIZE      60
#define LOGO_RADIUS    18
#define LOGO_TEXT      19         // "TEE" 19/800 in on-accent
#define WORDMARK_GAP   14         // expanded: the tile -> "Vanced" 26/800, as in Bild 4's logo row
#define WORDMARK_TEXT  26
#define SLOT_X         24
#define SLOT_SIZE      64
#define SLOT_RADIUS    20
#define SLOT_TOP       158        // the logo's 48 + 60, its 36 below it, and the column's 14 gap
#define SLOT_STEP      72         // 64 + 8: at Bild 1's 14 the ninth of the old rail's stack (History) ran into
                                  // the account entry
#define GROUP_GAP      44         // (Test 33) more room over Subscriptions: the "MINE" group's heading
#define GROUP_TEXT     15         // ... 15/800 in text-3
#define POWER_SIZE     30         // (Test 33) Quit's power symbol, drawn as big as the font's icons (Test 34: and Shorts')
#define SLOT_FOOT      54         // Settings' slot ends 54 above the bottom edge (Bild 1 and 3)
#define ICON_SIZE      30
#define ICON_CENTER_X  (SLOT_X + SLOT_SIZE / 2)
#define ICON_REST_ALPHA 0x9E      // a resting icon in the collapsed rail: text-1 at 62 %, as Bild 1 and 3 draw it
// Expanded (Bild 4 and 5) it is a panel over the content: a row per entry at the SAME height as its slot,
// so nothing moves when it opens, with the name 18 px after the icon.
#define PANEL_MIN_W    300
#define ROW_X          20         // a row runs from 20 in to 20 short of the panel's edge
#define ROW_RADIUS     18
#define ROW_PAD_R      18         // the name -> the row's right end
#define LABEL_X        (ICON_CENTER_X + ICON_SIZE / 2 + 18)
#define LABEL_SIZE     24         // Ember's panel entries: 24/700
#define LABEL_WEIGHT   UI_WEIGHT_BOLD
#define EDGE_W         2          // the panel's right edge, a hairline against the dimmed content
#define DISABLED_ALPHA 110
// The names are rendered once in white and tinted when drawn, the way the icons beside them are: the tint
// follows the highlight, and re-colouring a rendered label means rasterising it again - which setLabelColor
// used to do in the draw path on every move of the highlight.
#define TEXT_TINTABLE 0xFFFFFFFFu

// (V3.0.0) while a download runs, the Downloads entry shows it in its own slot: the arrow moved up, "1/10" (the
// running download's place in the batch) under it and its progress - a white bar that fills green - at the foot
#define DL_ICON_DY     2          // the arrow's top, from the slot's
#define DL_ICON_SIZE   24
#define DL_COUNT_DY    40         // the count's capitals centred this far down the slot
#define DL_COUNT_SIZE  17         // 17/800
#define DL_BAR_DY      56
#define DL_BAR_H       6
#define DL_BAR_TRACK   0xFFF0F7FBu
#define DL_BAR_FILL    0xFF22C55Eu
#define DL_TEXT_SIZE   20         // expanded: "1/10 · 45%" after the name

// Three of the eleven have an exact glyph in the embedded set (search, download, cog). The others have none - there is
// no home, trending, broadcast, subscription, library, person or power symbol in it - so they borrow the nearest
// honest reading rather than a made-up one: a pointing hand for what was picked out for you, an up arrow for what is
// rising, the signal arcs for what is on air, a star for channels you follow, stacked pages for your lists of videos,
// and a lock for the sign-in - closed for "Login", open once signed in ("Account"). (Test 33) Quit's power symbol is
// drawn here instead (makePowerTexture): the font's nearest, the spinner's open ring, has a notch on one end.
static const IconId ITEM_ICONS[SIDE_COUNT] = {
   ICON_SEARCH,      // Search
   ICON_HAND_POINTER_O,   // For you
   ICON_UP_BIG,      // Trending
   ICON_WIFI,        // Live
   ICON_FILE_VIDEO,  // (Test 34) Shorts - bound but not drawn: shortsTex is
   ICON_STAR,        // Subscriptions
   ICON_DOCS,        // Library
   ICON_DOWNLOAD,    // Downloads
   ICON_LOCK,        // Login (signed in: accountIcon, the open lock)
   ICON_COG,         // Settings
   ICON_CIRCLE_NOTCH,   // Quit - bound but not drawn: powerTex is
};

static const char *ITEM_NAMES[SIDE_COUNT] = {
   N_("Search"), N_("For you"), N_("Trending"), N_("Live"), N_("Shorts"), N_("Subscriptions"), N_("Library"), N_("Downloads"),
   N_("Login"), N_("Settings"), N_("Quit"),
};

static Icon  icons[SIDE_COUNT];
static Label labels[SIDE_COUNT];
static Icon  accountIcon;      // SIDE_ACCOUNT while signed in: the open lock ...
static Label accountLabel;     // ... and "Account"
static Label logoLabel, wordmarkLabel;
static Icon  dlIcon;
static Label dlCountLabel, dlTextLabel;
static Label groupLabel;         // (Test 33) "MINE", over its group in the open panel
static GfxTexture powerTex;      // (Test 33) Quit's symbol
static GfxTexture shortsTex;     // (Test 34) Shorts': a phone standing up, a play triangle in it
static char  dlCountText[32];   // what dlCountLabel shows
static int   current = SIDE_SUBS;   // what the content is showing
static int   picked  = SIDE_SUBS;   // where the highlight sits while focused
static int   focused;
static int   panelWidth = PANEL_MIN_W;   // PANEL_MIN_W, or wider when the longest name needs it

int isSidebarItemEnabled(SidebarItem item) { (void)item; return 1; }   // every entry leads somewhere now
const char *sidebarItemName(SidebarItem item)
{
   if (item == SIDE_ACCOUNT && isAccountSignedIn()) return tr("Account");
   return (item >= 0 && item < SIDE_COUNT) ? tr(ITEM_NAMES[item]) : "";
}

// the account entry follows the sign-in; every other entry is what it always is
static Icon  *entryIcon(int index)  { return index == SIDE_ACCOUNT && isAccountSignedIn() ? &accountIcon : &icons[index]; }
static Label *entryLabel(int index) { return index == SIDE_ACCOUNT && isAccountSignedIn() ? &accountLabel : &labels[index]; }

// (V3.1.0) the entries' names in the language in use, and the panel as wide as the longest needs
static void makeNames(void)
{
   panelWidth = PANEL_MIN_W;
   for (int i = 0; i < SIDE_COUNT; i++) {
      uiInitLabel(&labels[i], LABEL_WEIGHT, 0, 0, AUTO, LABEL_SIZE, TEXT_TINTABLE, TEXT_NOWRAP, tr(ITEM_NAMES[i]));
      // The panel takes its longest name whole: "Continue watching" at 24/700 needs about 350 px where the
      // design's panel is 300, and an ellipsis in a menu of nine fixed words would only hide which entry it is.
      int needed = LABEL_X + labels[i].tt.tex.w + ROW_PAD_R + ROW_X;
      if (needed > panelWidth) panelWidth = needed;
   }
   uiInitLabel(&accountLabel, LABEL_WEIGHT, 0, 0, AUTO, LABEL_SIZE, TEXT_TINTABLE, TEXT_NOWRAP, tr("Account"));
   int needed = LABEL_X + accountLabel.tt.tex.w + ROW_PAD_R + ROW_X;
   if (needed > panelWidth) panelWidth = needed;
   uiInitLabel(&dlCountLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, DL_COUNT_SIZE, TEXT_TINTABLE, TEXT_NOWRAP, "");
   uiInitLabel(&dlTextLabel, LABEL_WEIGHT, 0, 0, AUTO, DL_TEXT_SIZE, TEXT_TINTABLE, TEXT_NOWRAP, "");
   dlCountText[0] = 0;
   uiInitLabel(&groupLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, GROUP_TEXT, TEXT_TINTABLE, TEXT_NOWRAP, tr("MINE"));
}

static void freeNames(void)
{
   for (int i = 0; i < SIDE_COUNT; i++) freeLabel(&labels[i]);
   freeLabel(&accountLabel);
   freeLabel(&dlCountLabel);
   freeLabel(&dlTextLabel);
   freeLabel(&groupLabel);
}

// (Test 34) the distance to Shorts' symbol: a rounded upright frame, and a play triangle inside it (negative inside)
static float shortsDistance(float fx, float fy)
{
   const float cx = 0.5f, cy = 0.5f, halfW = 0.27f, halfH = 0.40f, radius = 0.10f, half = 0.055f;
   float qx = fabsf(fx - cx) - (halfW - radius), qy = fabsf(fy - cy) - (halfH - radius);
   float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
   float inside = qx > qy ? qx : qy;
   float box = sqrtf(ox * ox + oy * oy) + (inside < 0.0f ? inside : 0.0f) - radius;
   float frame = fabsf(box) - half;
   // the triangle (0.42, 0.37) - (0.42, 0.63) - (0.64, 0.50): the largest of its three edges' signed distances
   static const float tx[3] = { 0.42f, 0.42f, 0.64f }, ty[3] = { 0.37f, 0.63f, 0.50f };
   float tri = -1.0f;
   for (int e = 0; e < 3; e++) {
      float ax = tx[e], ay = ty[e], bx = tx[(e + 1) % 3], by = ty[(e + 1) % 3];
      float nx = ay - by, ny = bx - ax, len = sqrtf(nx * nx + ny * ny);   // outward for this order of corners
      float d = ((fx - ax) * nx + (fy - ay) * ny) / len;
      if (d > tri) tri = d;
   }
   return frame < tri ? frame : tri;
}

// (Test 33) The power symbol, white with its coverage in alpha, to be tinted as the font's icons are: a ring open at
// the top, about 40 degrees either side, with round ends, and a bar down through the opening to the ring's middle.
// Worked out per pixel as a distance to the shape, as ui-hints.c draws the console's symbols. (Test 34) shorts = 1
// draws Shorts' symbol instead.
static GfxTexture makeSymbolTexture(int size, int shorts)
{
   GfxTexture tex;
   memset(&tex, 0, sizeof tex);
   uint32_t *pixels = (uint32_t *)malloc((size_t)size * size * 4);
   if (!pixels) return tex;
   const float cx = 0.5f, cy = 0.54f, r = 0.36f, half = 0.058f, gap = 0.70f;
   const float barTop = 0.09f, barEnd = 0.47f;
   float pixel = 1.0f / (float)size;
   float ex = sinf(gap) * r, ey = cosf(gap) * r;   // the ring's ends: (cx -+ ex, cy - ey)
   for (int y = 0; y < size; y++)
      for (int x = 0; x < size; x++) {
         float fx = ((float)x + 0.5f) * pixel, fy = ((float)y + 0.5f) * pixel;
         float dx = fx - cx, dy = fy - cy;
         float ring;
         if (fabsf(atan2f(dx, -dy)) > gap) ring = fabsf(sqrtf(dx * dx + dy * dy) - r) - half;
         else {   // in the opening: the nearer of the two round ends
            float d1 = sqrtf((dx - ex) * (dx - ex) + (dy + ey) * (dy + ey));
            float d2 = sqrtf((dx + ex) * (dx + ex) + (dy + ey) * (dy + ey));
            ring = (d1 < d2 ? d1 : d2) - half;
         }
         float along = fy < barTop ? fy - barTop : fy > barEnd ? fy - barEnd : 0.0f;
         float bar = sqrtf((fx - cx) * (fx - cx) + along * along) - half;
         float d = shorts ? shortsDistance(fx, fy) : ring < bar ? ring : bar;
         float a = 0.5f - d / pixel;
         a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
         pixels[y * size + x] = ((uint32_t)(a * 255.0f + 0.5f) << 24) | 0x00FFFFFFu;   // ARGB, as uploadGfxTexture takes
      }
   uint32_t offset = uploadGfxTexture(pixels, size, size, size * 4);
   free(pixels);
   if (!offset) return tex;
   tex.offset = offset;
   tex.w = tex.h = size;
   tex.pitch = (size * 4 + 63) & ~63;
   return tex;
}

void initSidebar(void)
{
   focused = 0;
   current = picked = SIDE_SUBS;

   // the name is the name in every language - Manrope always (uiInitTextLabel keeps ASCII in it), as the XMB shows it
   uiInitTextLabel(&logoLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, LOGO_TEXT, activeTheme->onAccent, TEXT_NOWRAP, "TEE");
   uiInitTextLabel(&wordmarkLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, WORDMARK_TEXT, activeTheme->textPrimary, TEXT_NOWRAP, "Vanced");
   for (int i = 0; i < SIDE_COUNT; i++) initIcon(&icons[i], ITEM_ICONS[i], ICON_SIZE);
   initIcon(&accountIcon, ICON_LOCK_OPEN, ICON_SIZE);
   initIcon(&dlIcon, ICON_DOWNLOAD, DL_ICON_SIZE);
   powerTex = makeSymbolTexture(POWER_SIZE, 0);   // (Test 33)
   shortsTex = makeSymbolTexture(POWER_SIZE, 1);  // (Test 34)
   makeNames();
}

// (V3.1.0) after the language changed (Settings > Language): the names anew, where the rail is stays as it is
void relabelSidebar(void)
{
   freeNames();
   makeNames();
   // (Test 33) the logo's word and the wordmark were rendered in the design in use: anew, for a new one
   freeLabel(&logoLabel);
   freeLabel(&wordmarkLabel);
   uiInitTextLabel(&logoLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, LOGO_TEXT, activeTheme->onAccent, TEXT_NOWRAP, "TEE");
   uiInitTextLabel(&wordmarkLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, WORDMARK_TEXT, activeTheme->textPrimary, TEXT_NOWRAP, "Vanced");
}

void termSidebar(void)
{
   for (int i = 0; i < SIDE_COUNT; i++) freeIcon(&icons[i]);
   freeNames();
   freeIcon(&accountIcon);
   freeIcon(&dlIcon);
   freeLabel(&logoLabel);
   freeLabel(&wordmarkLabel);
   if (powerTex.offset) retireGfxTexture(&powerTex);   // (Test 33) the frame being drawn may still name it
   if (shortsTex.offset) retireGfxTexture(&shortsTex);
}

void setSidebarCurrent(SidebarItem item)
{
   if (item < 0 || item >= SIDE_COUNT) return;
   current = item;
   if (!focused) picked = item;   // while unfocused the highlight simply follows what is on screen
}

int isSidebarFocused(void) { return focused; }

static ButtonRepeat railRepeat;   // (Test 16) a held UP/DOWN repeats, as in the lists

void setSidebarFocused(int focus)
{
   focused = focus ? 1 : 0;
   if (focused) {
      picked = current;   // always open on the entry you are actually looking at
      railRepeat.timer = sys_time_get_system_time();   // a direction held from the page waits the hold delay
      railRepeat.repeats = 0;
   }
}

// one entry on; a fresh press wraps round at either end, a held one stops there (it would spin round for ever)
static int step(int from, int delta, int wrap)
{
   int next = from + delta;
   if (next < 0) next = wrap ? SIDE_COUNT - 1 : 0;
   if (next >= SIDE_COUNT) next = wrap ? 0 : SIDE_COUNT - 1;
   return next;
}

int updateSidebar(void)
{
   if (!focused) return -1;

   PadButtonState down = getPadButtonState(PAD_BTN_DOWN), up = getPadButtonState(PAD_BTN_UP);
   if      (isRepeatDue(&railRepeat, down)) picked = step(picked, 1, down == PAD_BUTTON_STATE_PRESSED);
   else if (isRepeatDue(&railRepeat, up))   picked = step(picked, -1, up == PAD_BUTTON_STATE_PRESSED);

   // O and RIGHT leave the rail without changing anything: RIGHT points back at the page, and you land where you
   // were on it. Only X commits the highlighted entry - RIGHT used to as well, so a RIGHT meant as "back" opened
   // whatever the highlight had been moved to.
   if (isPadButtonPressed(PAD_BTN_CIRCLE) || isPadButtonPressed(PAD_BTN_RIGHT)) { focused = 0; return -1; }

   if (isPadButtonPressed(PAD_BTN_CROSS)) return picked;
   return -1;
}

// the top of an entry's slot - the same in both states, so the icons stay put when the panel opens. (Test 33) Quit
// is pinned to the foot of the rail, Settings and the account entry stack on top of it; the rest stack under the
// logo, the "MINE" group GROUP_GAP further down.
static int slotY(int index, int screenH)
{
   if (index >= SIDE_ACCOUNT) return screenH - SLOT_FOOT - SLOT_SIZE - (SIDE_COUNT - 1 - index) * SLOT_STEP;
   return SLOT_TOP + index * SLOT_STEP + (index >= SIDE_SUBS ? GROUP_GAP : 0);
}

// (Test 33) the middle of the room over the "MINE" group and of the one over the foot's three
static int groupHeadY(int screenH) { return (slotY(SIDE_SUBS - 1, screenH) + SLOT_SIZE + slotY(SIDE_SUBS, screenH)) / 2; }
static int footLineY(int screenH)  { return (slotY(SIDE_DOWNLOADS, screenH) + SLOT_SIZE + slotY(SIDE_ACCOUNT, screenH)) / 2; }

// a name (rendered in TEXT_TINTABLE) drawn in `color`, alpha included
static void drawTinted(const Label *label, int x, int y, uint32_t color)
{
   if (label->tt.tex.w <= 0) return;
   drawGfxTexture(x, y, label->tt.tex.w, label->tt.tex.h, label->tt.tex, 0.0f, 0.0f, 1.0f, 1.0f, color,
                  GFX_FILTER_NEAREST);
}

// An entry's icon with its ink centred in the slot both ways: drawIcon places a glyph by its em box, and the
// glyph does not fill that box, so the box's middle is not the icon's.
static void drawEntryIcon(int index, int slotTop, uint32_t color)
{
   if (!isSidebarItemEnabled((SidebarItem)index)) color = uiWithAlpha(color, DISABLED_ALPHA);
   if (index == SIDE_QUIT || index == SIDE_SHORTS) {   // (Test 33/34) the drawn symbols
      const GfxTexture *tex = index == SIDE_QUIT ? &powerTex : &shortsTex;
      if (tex->offset)
         drawGfxTexture(ICON_CENTER_X - POWER_SIZE / 2, slotTop + (SLOT_SIZE - POWER_SIZE) / 2, POWER_SIZE, POWER_SIZE,
                        *tex, 0.0f, 0.0f, 1.0f, 1.0f, color, GFX_FILTER_LINEAR);
      return;
   }
   Icon *icon = entryIcon(index);
   if (!icon->tex || icon->tex->h <= 0) return;
   drawIconCentered(icon, ICON_CENTER_X, slotTop + (SLOT_SIZE - icon->tex->h) / 2 - icon->offsetY, color);
}

static void drawLogo(int expanded)
{
   uiFillRounded(LOGO_X, LOGO_Y, LOGO_SIZE, LOGO_SIZE, LOGO_RADIUS, activeTheme->accent);
   uiDrawLabelAt(&logoLabel, LOGO_X + (LOGO_SIZE - logoLabel.tt.tex.w) / 2, uiLabelYForCenter(&logoLabel, LOGO_Y, LOGO_SIZE));
   if (expanded)
      uiDrawLabelAt(&wordmarkLabel, LOGO_X + LOGO_SIZE + WORDMARK_GAP, uiLabelYForCenter(&wordmarkLabel, LOGO_Y, LOGO_SIZE));
}

// The collapsed rail: no surface of its own, just the logo and the icons on the page background, with
// `active` on its accent-soft square in the accent colour and the others at 62 % of text-1.
// The Downloads entry's icon while a download runs or waits (both states): the arrow, the count and the bar in
// its slot. 0 when nothing downloads (the entry then draws its icon as any other).
static int drawDownloadStatus(int slotTop, uint32_t color, int *percentOut)
{
   int index, total, percent;
   if (!getDownloadStatus(&index, &total, &percent)) return 0;
   snprintf(dlCountText, sizeof dlCountText, "%d/%d", index, total);
   setLabelText(&dlCountLabel, dlCountText);   // rasterises only when the text changes
   if (dlIcon.tex && dlIcon.tex->h > 0) drawIconCentered(&dlIcon, ICON_CENTER_X, slotTop + DL_ICON_DY - dlIcon.offsetY, color);
   drawTinted(&dlCountLabel, ICON_CENTER_X - dlCountLabel.tt.tex.w / 2,
              uiLabelYForCenter(&dlCountLabel, slotTop + DL_COUNT_DY - 10, 20), activeTheme->textPrimary);
   uiDrawProgressBar(SLOT_X + 8, slotTop + DL_BAR_DY, SLOT_SIZE - 16, DL_BAR_H, (float)percent / 100.0f, DL_BAR_TRACK,
                     DL_BAR_FILL, DL_BAR_H / 2);
   if (percentOut) *percentOut = percent;
   return 1;
}

static void drawCollapsed(int screenH, int active)
{
   drawLogo(0);
   // (Test 33) the groups, quietly: a short hairline in the room over "MINE" and over the foot
   uiFillRect(SLOT_X + 18, groupHeadY(screenH) - 1, SLOT_SIZE - 36, 2, activeTheme->hairline);
   uiFillRect(SLOT_X + 18, footLineY(screenH) - 1, SLOT_SIZE - 36, 2, activeTheme->hairline);
   for (int i = 0; i < SIDE_COUNT; i++) {
      int y = slotY(i, screenH);
      if (i == active) uiFillRounded(SLOT_X, y, SLOT_SIZE, SLOT_SIZE, SLOT_RADIUS, activeTheme->accentSoft);
      uint32_t color = i == active ? activeTheme->accent : uiWithAlpha(activeTheme->textPrimary, ICON_REST_ALPHA);
      if (i == SIDE_DOWNLOADS && drawDownloadStatus(y, activeTheme->accent, NULL)) continue;
      drawEntryIcon(i, y, color);
   }
}

// The expanded panel. The highlight (where X would go) is the accent-soft row with an accent icon and its
// name in accent-text; the entry the content belongs to keeps its accent icon and reads in text-1 while the
// highlight is elsewhere, so both stay visible at once; the rest are text-2.
static void drawExpanded(int screenH)
{
   uiFillRect(panelWidth, 0, UI_SCREEN_W - panelWidth, screenH, activeTheme->scrim);
   uiFillRect(0, 0, panelWidth, screenH, activeTheme->surface1);
   uiFillRect(panelWidth - EDGE_W, 0, EDGE_W, screenH, activeTheme->hairline);
   drawLogo(1);
   // (Test 33) "MINE" over its group, a hairline over the foot's three
   drawTinted(&groupLabel, ROW_X + 16, uiLabelYForCenter(&groupLabel, groupHeadY(screenH) - 12, 24), activeTheme->textTertiary);
   uiFillRect(ROW_X + 16, footLineY(screenH) - 1, panelWidth - 2 * ROW_X - 32, 2, activeTheme->hairline);

   for (int i = 0; i < SIDE_COUNT; i++) {
      int y = slotY(i, screenH);
      int isPicked  = (i == picked);
      int isCurrent = (i == current);
      if (isPicked) uiFillRounded(ROW_X, y, panelWidth - 2 * ROW_X, SLOT_SIZE, ROW_RADIUS, activeTheme->accentSoft);
      uint32_t iconColor = (isPicked || isCurrent) ? activeTheme->accent : activeTheme->textSecondary;
      uint32_t nameColor = isPicked ? activeTheme->accentText : isCurrent ? activeTheme->textPrimary : activeTheme->textSecondary;
      if (!isSidebarItemEnabled((SidebarItem)i)) nameColor = uiWithAlpha(nameColor, DISABLED_ALPHA);
      int percent = 0;
      int downloading = i == SIDE_DOWNLOADS && drawDownloadStatus(y, activeTheme->accent, &percent);
      if (!downloading) drawEntryIcon(i, y, iconColor);
      const Label *name = entryLabel(i);
      drawTinted(name, LABEL_X, uiLabelYForCenter(name, y, SLOT_SIZE), nameColor);
      if (downloading) {   // "Downloads  1/10 · 45%"
         char text[40];
         snprintf(text, sizeof text, "%s \xC2\xB7 %d%%", dlCountText, percent);
         setLabelText(&dlTextLabel, text);
         drawTinted(&dlTextLabel, LABEL_X + name->tt.tex.w + 14, uiLabelYForCenter(&dlTextLabel, y, SLOT_SIZE),
                    activeTheme->textSecondary);
      }
   }
}

void drawSidebar(int screenH)
{
   // The panel runs the full height, Settings at its foot as in the rail. It used to stop above the
   // button-hint row: that row was centred, wide enough to reach under the panel, and painting over it made
   // the hints look broken. The hint rows are right-aligned now and start far to the right of the panel.
   if (focused) drawExpanded(screenH);
   else         drawCollapsed(screenH, current);
}

void drawSidebarPassive(int screenH, SidebarItem active)
{
   drawCollapsed(screenH, (active >= 0 && active < SIDE_COUNT) ? (int)active : -1);
}

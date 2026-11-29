// welcome-screen - a new version's changes and the support page, once per version (see welcome-screen.h).
//
// Three pages on the app's ground, inside the safe area, in the language chosen at the first start (V3.1.0: Home asks
// for it before this). Page 1 (V4): the performance update - 1440p60 and 4K30 "should" work on every YouTube video,
// 4K60 is not fully stable yet, and high resolutions want a LAN cable and a good HDD or an SSD (TEE: "eine LAN
// verbindung ist ab 1440p definitiv meiner meinung nach nötig da der wlan chip der ps3 viel zu schwach ist") - with
// the link to tell TEE how it went. Page 2: the version's other changes. Page 3: "Support TheErsysEnding:" with the link
// and the QR code the About card shows. X goes on (and closes the last page), O closes at once.

#include "screens/welcome-screen.h"
#include "app-paths.h"          // APP_VERSION, getAppDataDir
#include "vfs.h"                // readFile / writeFile
#include "ui-hints.h"           // UiHints; brings ui-draw.h and ui-fonts.h
#include "qr-linktree.h"        // drawQrCode, QR_URL
#include "i18n.h"               // (V3.1.0) tr
#include "gfx.h"
#include "theme.h"
#include "pad.h"
#include "font.h"
#include "ui/label.h"
#include "screen-manager.h"
#include "string-utilities.h"   // strCopy
#include "dbg.h"
#include <string.h>
#include <stdio.h>

#define LEFT_X        176                  // where every Ember page's content starts
#define TEXT_W        (UI_SAFE_RIGHT - LEFT_X)
#define VERSION_Y     110                  // the version line's baseline
#define TITLE_SIZE    104                  // "1440p60 · 4K30"
#define TITLE_GAP     118                  // version baseline -> the title's baseline
#define HEADING_SIZE  72                   // page 2's "What's new"
#define LEAD_SIZE     30
#define NOTE_SIZE     26
#define LIST_SIZE     24
#define BLOCK_GAP     34                   // between the blocks of text
#define NOTE_PAD      28                   // inside the notes' panel
#define QR_SCALE      12                   // page 3: 37 modules -> 444 px
#define QR_GAP        64                   // page 3: the text -> the code
#define LINK_SIZE     40
#define ITEM_GAP      12                   // between two points of a list
#define BULLET        "\xE2\x80\xA2  "     // "•  "

#define FILE_NAME     "welcome.txt"

// one label each; translated, a point may pass a Label's 255 bytes (uiInitLongLabel)
static const char *CHANGES[] = {
   N_("New: 4K at 60 frames a second, a beta - choose 2160p60 in START > Quality. It is not fully stable yet and often "
      "falls back to 1440p60."),
   N_("A new design: gold on black - the blue one stays in Settings > General > Design - and a new rail with Library and "
      "Quit; hold SELECT for the PS button."),
   N_("Shorts: a page of their own in the rail, and searching for youtube shorts works again."),
   N_("New videos: the newest videos of the channels you follow, under Subscriptions - which loads much faster without an "
      "account."),
   N_("Downloads in 2160p and 480p. Downloads to the XMB play to their end now, Shorts too (60 fps videos go there as "
      "720p60)."),
   N_("A slow connection pauses with a spinner instead of stuttering, and Auto steps down for it and back up later."),
   N_("Fixed: a short stop right after a video started, a little video memory lost with every video, and the arrows in "
      "Settings."),
};
#define CHANGE_COUNT ((int)(sizeof CHANGES / sizeof CHANGES[0]))

static Label   versionLabel, titleLabel, leadLabel, noteLabel, needLabel, askLabel, link4kLabel;   // page 1
static Label   headingLabel, changesLabels[CHANGE_COUNT];                              // page 2
static Label   supportLabel, linkLabel, scanLabel;                                     // page 3
static UiHints nextHints, closeHints;
static int     page;   // 0 the performance update, 1 the changes, 2 the support page

// "V3.1.0 Test 13" -> "3.1.0", "V3.1.0 4K30 BETA" -> "3.1.0 4K30 BETA": a version is welcomed once, its test builds with it
static void baseVersion(char *out, int cap)
{
   const char *v = APP_VERSION;
   if (*v == 'V' || *v == 'v') v++;
   const char *test = strstr(v, " Test");
   int n = 0, end = test ? (int)(test - v) : (int)strlen(v);
   while (n < end && n < cap - 1) { out[n] = v[n]; n++; }
   out[n] = 0;
}

static void welcomePath(char *out, int cap) { snprintf(out, cap, "%s/%s", getAppDataDir(), FILE_NAME); }

int isWelcomeDue(void)
{
   char path[160], seen[48], version[48];
   welcomePath(path, sizeof path);
   baseVersion(version, sizeof version);
   int length = readFile(path, seen, sizeof seen - 1);
   if (length < 0) length = 0;
   seen[length] = 0;
   while (length > 0 && (seen[length - 1] == '\n' || seen[length - 1] == '\r')) seen[--length] = 0;
   return strcmp(seen, version) != 0;
}

static void markWelcomed(void)
{
   char path[160], version[48];
   welcomePath(path, sizeof path);
   baseVersion(version, sizeof version);
   if (writeFile(path, version, (uint64_t)strlen(version)) != 0) logWarn("[welcome] %s could not be written\n", path);
   else logInfo("[welcome] version %s welcomed\n", version);
}

static int qrSpan(int scale) { return (QR_SIZE + 2 * QR_QUIET) * scale; }

static void initWelcome(void)
{
   page = 0;
   char version[160];
   snprintf(version, sizeof version, tr("TEE Vanced %s  \xC2\xB7  what's new"), APP_VERSION);
   uiInitLabel(&versionLabel, UI_WEIGHT_BOLD, 0, 0, TEXT_W, 26, activeTheme->textSecondary, TEXT_NOWRAP_ELLIPSIS, version);

   // page 1: the performance update, across the whole width (page 3 has the QR code)
   uiInitTextLabel(&titleLabel, UI_WEIGHT_EXTRABOLD, 0, 0, TEXT_W, TITLE_SIZE, activeTheme->accent, TEXT_NOWRAP,
                   "1440p60 \xC2\xB7 4K30");
   uiInitLongLabel(&leadLabel, UI_WEIGHT_SEMIBOLD, 0, 0, TEXT_W, LEAD_SIZE, activeTheme->textPrimary, TEXT_WRAP,
                   tr("The big performance update: TEE VP9 decodes up to twice as fast - 1440p60 and 4K30 should now work "
                      "on every YouTube video."));
   uiInitLongLabel(&noteLabel, UI_WEIGHT_SEMIBOLD, 0, 0, TEXT_W - 2 * NOTE_PAD, NOTE_SIZE, activeTheme->textPrimary,
                   TEXT_WRAP, tr("4K60 is new and not fully stable yet: it often falls back to 1440p60. Choose it in "
                                 "START > Quality."));
   uiInitLongLabel(&needLabel, UI_WEIGHT_SEMIBOLD, 0, 0, TEXT_W - 2 * NOTE_PAD, NOTE_SIZE, activeTheme->textPrimary,
                   TEXT_WRAP, tr("High resolutions need a LAN cable - from 1440p on it is a must, the PS3's Wi-Fi is far "
                                 "too weak. A good HDD should do, an SSD is best."));
   uiInitLongLabel(&askLabel, UI_WEIGHT_SEMIBOLD, 0, 0, TEXT_W, LEAD_SIZE, activeTheme->textSecondary, TEXT_WRAP,
                   tr("Please share your experience with it:"));
   uiInitTextLabel(&link4kLabel, UI_WEIGHT_EXTRABOLD, 0, 0, TEXT_W, LINK_SIZE, activeTheme->accent, TEXT_NOWRAP, QR_URL);

   // page 2: the changes
   uiInitLabel(&headingLabel, UI_WEIGHT_EXTRABOLD, 0, 0, TEXT_W, HEADING_SIZE, activeTheme->accent, TEXT_NOWRAP_ELLIPSIS,
               tr("What's new"));
   for (int i = 0; i < CHANGE_COUNT; i++) {
      char line[1024];
      snprintf(line, sizeof line, "%s%s", BULLET, tr(CHANGES[i]));
      uiInitLongLabel(&changesLabels[i], UI_WEIGHT_SEMIBOLD, 0, 0, TEXT_W, NOTE_SIZE, activeTheme->textPrimary, TEXT_WRAP, line);
   }

   // page 3: support
   uiInitLabel(&supportLabel, UI_WEIGHT_EXTRABOLD, 0, 0, TEXT_W - qrSpan(QR_SCALE) - QR_GAP, 72, activeTheme->textPrimary,
               TEXT_WRAP, tr("Support TheErsysEnding:"));
   uiInitTextLabel(&linkLabel, UI_WEIGHT_EXTRABOLD, 0, 0, TEXT_W, LINK_SIZE, activeTheme->accent, TEXT_NOWRAP, QR_URL);
   uiInitLongLabel(&scanLabel, UI_WEIGHT_SEMIBOLD, 0, 0, 760, LEAD_SIZE, activeTheme->textSecondary, TEXT_WRAP,
                   tr("Scan the code with your phone: links, streams and contact."));
   uiInitHints(&nextHints);
   uiAddHint(&nextHints, GLYPH_CROSS, tr("Continue"));
   uiInitHints(&closeHints);
   uiAddHint(&closeHints, GLYPH_CROSS, tr("Close"));
}

static void updateWelcome(void)
{
   if (isPadButtonPressed(PAD_BTN_CIRCLE) || (page == 2 && isPadButtonPressed(PAD_BTN_CROSS))) {
      markWelcomed();
      popScreen();
      return;
   }
   if (page < 2 && isPadButtonPressed(PAD_BTN_CROSS)) page++;
}

// a label placed by its first baseline; returns the baseline under its last line
static int drawAt(Label *label, int x, int baseline)
{
   uiDrawLabelAt(label, x, uiLabelYForBaseline(label, baseline));
   UiTextMetrics m = uiGetTextMetrics(label->font, label->size);
   int extra = label->tt.tex.h - m.texH;
   return baseline + (extra > 0 ? extra : 0);
}

static void drawWelcome(void)
{
   int screenW = getGfxScreenWidth(), screenH = getGfxScreenHeight();
   fillGfxRectangle(0, 0, screenW, screenH, activeTheme->appBg);
   if (page == 0) {
      int base = drawAt(&versionLabel, LEFT_X, VERSION_Y);
      base = drawAt(&titleLabel, LEFT_X, base + TITLE_GAP);
      base = drawAt(&leadLabel, LEFT_X, base + 66);
      // what to expect, each on a panel of its own: 4K60, then the connection and the disk it wants
      int panelY = base + BLOCK_GAP;
      Label *notes[2] = { &noteLabel, &needLabel };
      for (int i = 0; i < 2; i++) {
         int panelH = 2 * NOTE_PAD + notes[i]->tt.tex.h;
         uiFillRounded(LEFT_X - 4, panelY, TEXT_W + 8, panelH, UI_RADIUS_PANEL, activeTheme->surface);
         uiDrawLabelAt(notes[i], LEFT_X + NOTE_PAD, panelY + NOTE_PAD);
         panelY += panelH + ITEM_GAP * 2;
      }
      base = drawAt(&askLabel, LEFT_X, panelY + BLOCK_GAP + 6);
      drawAt(&link4kLabel, LEFT_X, base + 60);
      uiDrawHints(&nextHints, UI_SAFE_RIGHT, UI_HINTS_BOTTOM_Y, UI_ALIGN_RIGHT);
   } else if (page == 1) {
      int base = drawAt(&versionLabel, LEFT_X, VERSION_Y);
      base = drawAt(&headingLabel, LEFT_X, base + 100);
      int top = base + BLOCK_GAP + 10;
      for (int i = 0; i < CHANGE_COUNT; i++) {
         uiDrawLabelAt(&changesLabels[i], LEFT_X, top);
         top += changesLabels[i].tt.tex.h + 2 * ITEM_GAP;
      }
      uiDrawHints(&nextHints, UI_SAFE_RIGHT, UI_HINTS_BOTTOM_Y, UI_ALIGN_RIGHT);
   } else {
      int span = qrSpan(QR_SCALE);
      int qrX = UI_SAFE_RIGHT - span, qrY = (screenH - span) / 2;
      int base = drawAt(&supportLabel, LEFT_X, qrY + 90);
      base = drawAt(&linkLabel, LEFT_X, base + 90);
      drawAt(&scanLabel, LEFT_X, base + 70);
      drawQrCode(qrX, qrY, QR_SCALE);
      uiDrawHints(&closeHints, UI_SAFE_RIGHT, UI_HINTS_BOTTOM_Y, UI_ALIGN_RIGHT);
   }
}

static void termWelcome(void)
{
   freeLabel(&versionLabel); freeLabel(&titleLabel); freeLabel(&leadLabel); freeLabel(&noteLabel); freeLabel(&needLabel);
   freeLabel(&askLabel);
   freeLabel(&link4kLabel); freeLabel(&headingLabel);
   for (int i = 0; i < CHANGE_COUNT; i++) freeLabel(&changesLabels[i]);
   freeLabel(&supportLabel); freeLabel(&linkLabel); freeLabel(&scanLabel);
   uiTermHints(&nextHints);
   uiTermHints(&closeHints);
}

// Screen vtable order: init, resume, update, draw, suspend, term, status.
static Screen welcomeScreen = { initWelcome, NULL, updateWelcome, drawWelcome, NULL, termWelcome, SCREEN_TERMINATED };

void openWelcome(void) { pushScreen(&welcomeScreen); }

// display-area-screen - Settings > Display area (V4.0.4, asked for by a user whose TV cuts the picture's edges off and
// lets nobody turn that off: older HDTVs and CRTs overscan).
//
// A frame runs along the canvas's four edges, with a mark in each corner. LEFT makes the display area smaller, RIGHT
// larger, a per cent at a time (held, it repeats), from 80 to 100 %; the whole app shrinks round the screen's middle at
// once (gfx.h setGfxDisplayArea: the viewport does it, so this page, the rail, the player and the video all go with it),
// so on such a TV the frame's corners come into sight. X keeps the value (settings.txt display-area=), O puts back the
// one there was, Triangle goes back to 100 %.

#include "screens/display-area-screen.h"
#include "i18n.h"               // tr: the texts in the language in use
#include "settings.h"           // getDisplayArea / setDisplayArea
#include "ui-hints.h"           // UiHints; brings ui-draw.h and ui-fonts.h
#include "gfx.h"
#include "theme.h"
#include "pad.h"
#include "font.h"
#include "ui/label.h"
#include "button-repeat.h"
#include "screen-manager.h"
#include "dbg.h"
#include <stdio.h>
#include <string.h>

#define AREA_MIN      80
#define AREA_MAX      100
#define EDGE          6         // the frame along the canvas's edges
#define CORNER_LEN    150       // a corner mark's two arms ...
#define CORNER_W      18        // ... and their width
#define TITLE_BASE    386       // the title's baseline
#define TITLE_SIZE    60        // "Display area", larger than a page's title: the page is read from the sofa
#define EXPLAIN_SIZE  26
#define VALUE_SIZE    120       // "92 %"
#define VALUE_BASE    548
#define EXPLAIN_W     1120      // the explanation's lines
#define EXPLAIN_BASE  640       // ... its first baseline
#define HINTS_GAP     56        // the explanation's last line -> the hint row

static Label   titleLabel, valueLabel, explainLabel;
static UiHints hints;
static ButtonRepeat sizeRepeat;
static struct {
   int screenW, screenH;
   int original;   // the display area when the page opened: O puts it back
   int current;    // what the screen shows now
} state;

static void showArea(int percent)
{
   if (percent < AREA_MIN) percent = AREA_MIN;
   if (percent > AREA_MAX) percent = AREA_MAX;
   state.current = percent;
   setGfxDisplayArea(percent);   // from the next frame on, everything at this size
   char text[16];
   snprintf(text, sizeof text, "%d %%", percent);
   setLabelText(&valueLabel, text);
}

static void initDisplayArea(void)
{
   state.screenW = getGfxScreenWidth();
   state.screenH = getGfxScreenHeight();
   state.original = getGfxDisplayArea();
   uiInitLabel(&titleLabel, UI_PAGE_TITLE_WEIGHT, 0, 0, AUTO, TITLE_SIZE, activeTheme->textPrimary, TEXT_NOWRAP,
               tr("Display area"));
   uiInitLabel(&valueLabel, UI_WEIGHT_EXTRABOLD, 0, 0, AUTO, VALUE_SIZE, activeTheme->accent, TEXT_NOWRAP, "100 %");
   const char *explain = tr("If your TV cuts off the edges of the picture, make it smaller until you see all four corners "
                            "of the frame.");
   uiInitLongLabel(&explainLabel, UI_BODY_WEIGHT, 0, 0, EXPLAIN_W, EXPLAIN_SIZE, activeTheme->textSecondary, TEXT_WRAP,
                   explain);
   // its lines centred - the page is one centred column - in the font the label picked, as the player's failure text
   renderFontAligned(&explainLabel.tt, explainLabel.font, explainLabel.size, explain, activeTheme->textSecondary, EXPLAIN_W,
                     TEXT_WRAP, NULL, NULL, TEXT_ALIGN_CENTER);
   uiInitHints(&hints);
   uiAddHint(&hints, GLYPH_DPAD_LEFT, "");
   uiAddHint(&hints, GLYPH_DPAD_RIGHT, tr("Size"));
   uiAddHint(&hints, GLYPH_TRIANGLE, tr("Reset"));
   uiAddHint(&hints, GLYPH_CROSS, tr("Save"));
   uiAddHint(&hints, GLYPH_CIRCLE, tr("Cancel"));
   memset(&sizeRepeat, 0, sizeof sizeRepeat);
   showArea(state.original);
}

static void updateDisplayArea(void)
{
   if (isPadButtonPressed(PAD_BTN_CIRCLE)) {   // as it was
      setGfxDisplayArea(state.original);
      popScreen();
      return;
   }
   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      if (setDisplayArea(state.current) != 0) logWarn("[display] %d %% could not be saved: it applies until the app closes\n",
                                                      state.current);
      else logInfo("[display] display area %d %%\n", state.current);
      popScreen();
      return;
   }
   if (isPadButtonPressed(PAD_BTN_TRIANGLE)) showArea(AREA_MAX);
   if      (isRepeatDue(&sizeRepeat, getPadButtonState(PAD_BTN_LEFT)))  showArea(state.current - 1);
   else if (isRepeatDue(&sizeRepeat, getPadButtonState(PAD_BTN_RIGHT))) showArea(state.current + 1);
}

// the frame: a line along each edge of the canvas and an L in each corner - all of it shrinks with the display area,
// so its corners are where the picture ends
static void drawFrame(void)
{
   int w = state.screenW, h = state.screenH;
   uint32_t c = activeTheme->accent;
   fillGfxRectangle(0, 0, w, EDGE, c);
   fillGfxRectangle(0, h - EDGE, w, EDGE, c);
   fillGfxRectangle(0, 0, EDGE, h, c);
   fillGfxRectangle(w - EDGE, 0, EDGE, h, c);
   fillGfxRectangle(0, 0, CORNER_LEN, CORNER_W, c);                          // top left
   fillGfxRectangle(0, 0, CORNER_W, CORNER_LEN, c);
   fillGfxRectangle(w - CORNER_LEN, 0, CORNER_LEN, CORNER_W, c);             // top right
   fillGfxRectangle(w - CORNER_W, 0, CORNER_W, CORNER_LEN, c);
   fillGfxRectangle(0, h - CORNER_W, CORNER_LEN, CORNER_W, c);               // bottom left
   fillGfxRectangle(0, h - CORNER_LEN, CORNER_W, CORNER_LEN, c);
   fillGfxRectangle(w - CORNER_LEN, h - CORNER_W, CORNER_LEN, CORNER_W, c);  // bottom right
   fillGfxRectangle(w - CORNER_W, h - CORNER_LEN, CORNER_W, CORNER_LEN, c);
}

static void drawDisplayArea(void)
{
   int w = state.screenW;
   fillGfxRectangle(0, 0, w, state.screenH, activeTheme->appBg);
   drawFrame();
   uiDrawLabelAt(&titleLabel, (w - titleLabel.tt.tex.w) / 2, uiLabelYForBaseline(&titleLabel, TITLE_BASE));
   uiDrawLabelAt(&valueLabel, (w - valueLabel.tt.tex.w) / 2, uiLabelYForBaseline(&valueLabel, VALUE_BASE));
   int explainY = uiLabelYForBaseline(&explainLabel, EXPLAIN_BASE);
   uiDrawLabelAt(&explainLabel, (w - explainLabel.tt.tex.w) / 2, explainY);
   uiDrawHints(&hints, (w - uiGetHintsWidth(&hints)) / 2, explainY + explainLabel.tt.tex.h + HINTS_GAP, UI_ALIGN_LEFT);
}

static void termDisplayArea(void)
{
   uiTermHints(&hints);
   freeLabel(&titleLabel);
   freeLabel(&valueLabel);
   freeLabel(&explainLabel);
}

// Screen vtable order: init, resume, update, draw, suspend, term, status.
static Screen displayAreaScreen = { initDisplayArea, NULL, updateDisplayArea, drawDisplayArea, NULL, termDisplayArea,
                                    SCREEN_TERMINATED };

void openDisplayAreaScreen(void) { pushScreen(&displayAreaScreen); }

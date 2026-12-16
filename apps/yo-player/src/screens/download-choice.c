// download-choice - R3 on a video: in which form to download it (see download-choice.h).
//
// Three rows like the playlist chooser's, the last choice preselected (settings.txt download-quality=): the two
// that only TEE Vanced plays - 1440p60 VP9 on TEE VP9, 1080p60 H.264 on the TEE Decoder - land in the app's own
// Downloads page; the third is the remuxed MP4 the XMB's own player keeps up with, handed to its Video column as
// before. X downloads, O goes back.
// (V4.0.3) eight rows: the XMB's MP4 in 720p too, and the sound alone as an M4A for the XMB's Music column (asked for on
// PSX-Place). The rows are a little lower so that the eight end well above the hint row.

#include "screens/download-choice.h"
#include "i18n.h"   // (V3.1.0) tr: the texts in the language in use
#include "downloads.h"
#include "settings.h"           // getDownloadQuality / setDownloadQuality, getVp9Spes
#include "ui-hints.h"           // UiHints; brings ui-draw.h and ui-fonts.h
#include "gfx.h"
#include "theme.h"
#include "anim.h"               // interpolateColor: the focused plate's colour
#include "pad.h"
#include "font.h"
#include "ui/label.h"
#include "ui/icon-font.h"
#include "button-repeat.h"
#include "screen-manager.h"
#include <string.h>

#define CONTENT_X      176
#define HEADER_Y       67
#define HEADER_H       45
#define SUBTITLE_BASE  158      // the video's title, under the page title
#define LIST_TOP       210
#define ROW_H          90       // (V4.0.3) was 96: eight rows end at 918, above the hint row (958)
#define PLATE_H        (ROW_H - 12)
#define NAME_BASE      36       // the name's baseline in the plate (V4.0.3: 38 in a plate of 84)
#define NOTE_BASE      64       // the note's (68)
#define LIST_W         1152
#define ROW_PAD        24
#define ICON_SIZE      26
#define ICON_GAP       16
#define NAME_SIZE      26       // "1440p 60 fps · VP9", 26/800
#define NOTE_SIZE      20       // what it is for, 20/600 in text-2

// (V3.1.1 Test 34) the rows in the page's order, 2160p first: DownloadQuality keeps its numbers for the job files
// (Test 35) and 480p, for the app and for the XMB; the XMB's first row is named for what YouTube has, up to 1080p
// (V4.0.3) and 720p and the sound alone for the XMB
static const DownloadQuality ROW_QUALITY[DOWNLOAD_QUALITY_COUNT] = { DOWNLOAD_2160P, DOWNLOAD_1440P, DOWNLOAD_1080P60, DOWNLOAD_480P,
                                                                     DOWNLOAD_XMB, DOWNLOAD_XMB_720P, DOWNLOAD_XMB_480P,
                                                                     DOWNLOAD_XMB_SOUND };
static const char *CHOICE_NAMES[DOWNLOAD_QUALITY_COUNT] = {
   "2160p  ·  4K  ·  VP9",
   "1440p 60 fps  ·  VP9",
   "1080p 60 fps  ·  H.264",
   "480p  ·  H.264",
   N_("Up to 1080p  ·  MP4 for the XMB"),
   N_("720p  ·  MP4 for the XMB"),
   N_("480p  ·  MP4 for the XMB"),
   N_("Sound only  ·  M4A for the XMB"),
};

static SearchResult pendingItem;
static Label        titleLabel, videoLabel, nameLabels[DOWNLOAD_QUALITY_COUNT], noteLabels[DOWNLOAD_QUALITY_COUNT];
static Icon         rowIcon;
static UiHints      hints;
static ButtonRepeat navigateRepeat;
static struct {
   int screenW, screenH;
   int selected;
   int warning;            // an XMB row was picked: its warning is up (X downloads for the XMB, O goes back)
   DownloadQuality warningQuality;   // (Test 35) ... which of them
   uint32_t plateFill;
} state;
static Label   warningLabel;
static Label   soundWarningLabel;   // (V4.0.3) the same for the sound, which goes to the Music column
static UiHints warningHints;

static void initDownloadChoice(void)
{
   state.screenW = getGfxScreenWidth();
   state.screenH = getGfxScreenHeight();
   // TEE: into the app's own gallery unless asked otherwise - the XMB is a choice for one download, never kept
   state.selected = 1;   // the 1440p row, unless the last choice was another of the gallery's forms
   for (int row = 0; row < DOWNLOAD_QUALITY_COUNT; row++)
      if (ROW_QUALITY[row] == getDownloadQuality() && !isXmbQuality(ROW_QUALITY[row])) state.selected = row;
   state.warning = 0;
   state.plateFill = interpolateColor(activeTheme->appBg, uiWithAlpha(activeTheme->hintFill, 0xFF),
                                      (float)(activeTheme->hintFill >> 24) / 255.0f);

   uiInitLabel(&titleLabel, UI_PAGE_TITLE_WEIGHT, CONTENT_X, 0, UI_SAFE_RIGHT - CONTENT_X, UI_PAGE_TITLE_SIZE,
               activeTheme->textPrimary, TEXT_NOWRAP_ELLIPSIS, tr("Download"));
   uiInitTextLabel(&videoLabel, UI_WEIGHT_SEMIBOLD, 0, 0, UI_SAFE_RIGHT - CONTENT_X, 24, activeTheme->textSecondary,
                   TEXT_NOWRAP_ELLIPSIS, pendingItem.title);
   const char *notes[DOWNLOAD_QUALITY_COUNT] = {
      tr("Plays in TEE Vanced (Downloads), with its Opus sound. A video without 2160p gets 1440p."),   // (Test 34)
      tr("Plays in TEE Vanced (Downloads), with its Opus sound. A video without 1440p gets 1080p60."),
      tr("Plays in TEE Vanced (Downloads), on the TEE Decoder."),
      tr("Plays in TEE Vanced (Downloads): 480p at up to 30 fps, the smallest file."),   // (Test 35)
      tr("Goes to the XMB's Video column: 1080p, or 720p60 for a 60-fps video."),
      tr("Goes to the XMB's Video column: 720p, or 720p60 for a 60-fps video."),   // (V4.0.3)
      tr("Goes to the XMB's Video column: 480p at up to 30 fps."),
      tr("Goes to the XMB's Music column: YouTube's AAC sound (128 kbit/s), unchanged."),
   };
   for (int i = 0; i < DOWNLOAD_QUALITY_COUNT; i++) {
      uiInitLabel(&nameLabels[i], UI_WEIGHT_EXTRABOLD, 0, 0, LIST_W - 2 * ROW_PAD - ICON_SIZE - ICON_GAP, NAME_SIZE,
                  activeTheme->textPrimary, TEXT_NOWRAP_ELLIPSIS, tr(CHOICE_NAMES[i]));
      uiInitLabel(&noteLabels[i], UI_WEIGHT_SEMIBOLD, 0, 0, LIST_W - 2 * ROW_PAD - ICON_SIZE - ICON_GAP, NOTE_SIZE,
                  activeTheme->textSecondary, TEXT_NOWRAP_ELLIPSIS, notes[i]);
   }
   initIcon(&rowIcon, ICON_DOWNLOAD, ICON_SIZE);
   uiInitLongLabel(&warningLabel, UI_BODY_WEIGHT, 0, 0, state.screenW * 2 / 3 - 88, 24, activeTheme->textPrimary, TEXT_WRAP,
                   tr("For the XMB, the video goes to its Video column, and the system takes the file: TEE Vanced will not "
                      "list or play it afterwards."));   // (Test 35) the row says the form
   uiInitLongLabel(&soundWarningLabel, UI_BODY_WEIGHT, 0, 0, state.screenW * 2 / 3 - 88, 24, activeTheme->textPrimary, TEXT_WRAP,
                   tr("For the XMB, the sound goes to its Music column, and the system takes the file: TEE Vanced will not "
                      "list or play it afterwards."));   // (V4.0.3)
   uiInitHints(&warningHints);
   uiAddHint(&warningHints, GLYPH_CROSS,  tr("Download for the XMB"));
   uiAddHint(&warningHints, GLYPH_CIRCLE, tr("Back"));
   uiInitHints(&hints);
   uiAddHint(&hints, GLYPH_CROSS,  tr("Download"));
   uiAddHint(&hints, GLYPH_CIRCLE, tr("Cancel"));
   memset(&navigateRepeat, 0, sizeof navigateRepeat);
}

static void updateDownloadChoice(void)
{
   if (state.warning) {   // modal: the XMB's warning owns the pad until it is answered
      if (isPadButtonPressed(PAD_BTN_CIRCLE)) { state.warning = 0; return; }
      if (isPadButtonPressed(PAD_BTN_CROSS)) {
         enqueueDownloadAs(&pendingItem, state.warningQuality);   // not kept as the choice: the next R3 is the gallery again
         popScreen();
      }
      return;
   }
   if (isPadButtonPressed(PAD_BTN_CIRCLE)) { popScreen(); return; }
   if      (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_DOWN))) state.selected++;
   else if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_UP)))   state.selected--;
   if (state.selected < 0) state.selected = DOWNLOAD_QUALITY_COUNT - 1;
   if (state.selected >= DOWNLOAD_QUALITY_COUNT) state.selected = 0;
   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      DownloadQuality quality = ROW_QUALITY[state.selected];
      if (isXmbQuality(quality)) { state.warning = 1; state.warningQuality = quality; return; }   // (Test 35) either
      setDownloadQuality(quality);   // the next R3 starts on it (the gallery's forms only)
      enqueueDownloadAs(&pendingItem, quality);
      popScreen();   // the rail's download entry shows it from here on
   }
}

static void drawDownloadChoice(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->appBg);
   for (int i = 0; i < DOWNLOAD_QUALITY_COUNT; i++) {
      int y = LIST_TOP + i * ROW_H;
      int picked = i == state.selected;
      if (picked) {
         uiDrawFocusGlow(CONTENT_X, y, LIST_W, PLATE_H, activeTheme->focusGlow);
         uiFillRounded(CONTENT_X, y, LIST_W, PLATE_H, UI_RADIUS_ROW, state.plateFill);
         uiDrawFocusRing(CONTENT_X, y, LIST_W, PLATE_H, UI_RING_CARD, activeTheme->focusBorder);
      }
      if (rowIcon.tex)
         drawIcon(&rowIcon, CONTENT_X + ROW_PAD, y + (PLATE_H - rowIcon.tex->h) / 2 - rowIcon.offsetY,
                  picked ? activeTheme->accent : activeTheme->textSecondary);
      int textX = CONTENT_X + ROW_PAD + ICON_SIZE + ICON_GAP;
      uiDrawLabelAt(&nameLabels[i], textX, uiLabelYForBaseline(&nameLabels[i], y + NAME_BASE));
      uiDrawLabelAt(&noteLabels[i], textX, uiLabelYForBaseline(&noteLabels[i], y + NOTE_BASE));
   }
   uiPlaceLabelCentered(&titleLabel, CONTENT_X, HEADER_Y, HEADER_H);
   drawLabel(&titleLabel);
   uiDrawLabelAt(&videoLabel, CONTENT_X, uiLabelYForBaseline(&videoLabel, SUBTITLE_BASE));
   uiDrawHints(&hints, UI_SAFE_RIGHT, UI_HINTS_BOTTOM_Y, UI_ALIGN_RIGHT);

   if (state.warning) {   // the box as the other screens draw theirs: scrim, panel, the ring of what has the pad
      Label *text = state.warningQuality == DOWNLOAD_XMB_SOUND ? &soundWarningLabel : &warningLabel;   // (V4.0.3)
      int panelW = state.screenW * 2 / 3, padX = 44;
      int textTop = 40, hintsTop = textTop + text->tt.tex.h + 26;
      int panelH = hintsTop + UI_HINT_GLYPH_H + 30;
      int x = (state.screenW - panelW) / 2, y = (state.screenH - panelH) / 2;
      fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->scrim);
      uiFillRounded(x, y, panelW, panelH, 26, activeTheme->surface);
      uiDrawFocusRing(x, y, panelW, panelH, UI_RING_ROW, activeTheme->focusBorder);
      uiDrawLabelAt(text, x + padX, y + textTop);
      uiDrawHints(&warningHints, x + padX, y + hintsTop, UI_ALIGN_LEFT);
   }
}

static void termDownloadChoice(void)
{
   uiTermHints(&hints);
   uiTermHints(&warningHints);
   freeLabel(&warningLabel);
   freeLabel(&soundWarningLabel);
   freeIcon(&rowIcon);
   freeLabel(&titleLabel);
   freeLabel(&videoLabel);
   for (int i = 0; i < DOWNLOAD_QUALITY_COUNT; i++) { freeLabel(&nameLabels[i]); freeLabel(&noteLabels[i]); }
}

// Screen vtable order: init, resume, update, draw, suspend, term, status.
static Screen downloadChoiceScreen = { initDownloadChoice, NULL, updateDownloadChoice, drawDownloadChoice,
                                       NULL, termDownloadChoice, SCREEN_TERMINATED };

void openDownloadChoice(const SearchResult *item)
{
   if (!item || !item->videoId[0]) return;
   pendingItem = *item;
   pushScreen(&downloadChoiceScreen);
}

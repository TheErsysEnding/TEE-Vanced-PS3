// download-choice - R3 on a video: in which form to download it (see download-choice.h).
//
// (V4.0.3 Test 3) The rows for the app's own Downloads page are the video's own streams now: the page asks YouTube for
// them when it opens (as the list view asks for a video's details, quietly, on a thread of its own) and lists every one
// the app plays - H.264 up to 1080p, VP9 above - by its size, frame rate and codec ("2560 × 1350 · 30 fps · VP9"), with
// what it comes to on the disk, video and sound together, where YouTube says. Asked for by TEE: what YouTube offers is
// what can be downloaded, 24, 25, 30, 50 or 60 fps and odd sizes alike. The picked stream is downloaded as it is
// (enqueueDownloadFormat). Below them the XMB's four forms stay as they were (TEE's choice): up to 1080p, 720p, 480p and
// the sound alone. X downloads, O goes back; an XMB row asks first, since the system takes the file.
// The rows scroll once there are more than fit above the hint row.

#include "screens/download-choice.h"
#include "i18n.h"   // (V3.1.0) tr: the texts in the language in use
#include "downloads.h"
#include "extractor.h"          // (Test 3) findExtractor, setExtractQuiet, StreamInfo
#include "stream-select.h"      // ... pickBestAudio / pickOpusAudio: the sound that goes with a stream
#include "video-details.h"      // ... stopVideoDetails: one quiet resolve at a time
#include "settings.h"           // getDownloadQuality / setDownloadQuality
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
#include "thread.h"             // (Test 3) spawnThread, exitThread
#include "dbg.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONTENT_X      176
#define HEADER_Y       67
#define HEADER_H       45
#define SUBTITLE_BASE  158      // the video's title, under the page title
#define LIST_TOP       210
#define ROW_H          90       // (V4.0.3) was 96
#define PLATE_H        (ROW_H - 12)
#define NAME_BASE      36       // the name's baseline in the plate
#define NOTE_BASE      64       // the note's
#define LIST_W         1152
#define LIST_BOTTOM    (UI_HINTS_BOTTOM_Y - UI_HINT_GLYPH_H - 20)   // (Test 3) no plate below this: the hint row's room
#define ROW_PAD        24
#define ICON_SIZE      26
#define ICON_GAP       16
#define NAME_SIZE      26       // "1920 × 1080 · 60 fps · H.264", 26/800
#define NOTE_SIZE      20       // what it is for, 20/600 in text-2
#define SIZE_W         170      // (Test 3) the room the file size takes at the row's right end
#define ARROW_SIZE     22       // (Test 3) the scroll marks beside the list
#define XMB_ROWS       4
#define MAX_ENTRIES    (MAX_STREAM_FORMATS + 1 + XMB_ROWS)

// the XMB's forms, below the streams, as they were
static const DownloadQuality XMB_QUALITY[XMB_ROWS] = { DOWNLOAD_XMB, DOWNLOAD_XMB_720P, DOWNLOAD_XMB_480P, DOWNLOAD_XMB_SOUND };
static const char *XMB_NAMES[XMB_ROWS] = {
   N_("Up to 1080p  ·  MP4 for the XMB"),
   N_("720p  ·  MP4 for the XMB"),
   N_("480p  ·  MP4 for the XMB"),
   N_("Sound only  ·  M4A for the XMB"),
};

typedef enum { ENTRY_STATUS, ENTRY_FORMAT, ENTRY_XMB } EntryKind;
typedef struct {
   EntryKind       kind;
   DownloadQuality quality;   // ENTRY_XMB: its form
   DownloadFormat  format;    // ENTRY_FORMAT: the stream
   Label           name, note, size;   // size: ENTRY_FORMAT only, empty when YouTube does not say
} Entry;

// the streams are asked for on a thread of its own; closing the page leaves it to finish and free its job
enum { FETCH_RUNNING, FETCH_DONE, FETCH_ABANDONED };
typedef struct {
   volatile int state;
   int          ok;
   char         videoId[16];
   StreamInfo   info;
} FetchJob;

static SearchResult pendingItem;
static Entry        entries[MAX_ENTRIES];
static int          entryCount;
static Label        titleLabel, videoLabel;
static Icon         rowIcon, upIcon, downIcon;
static UiHints      hints;
static ButtonRepeat navigateRepeat;
static FetchJob    *fetchJob;
static struct {
   int screenW, screenH;
   int selected;           // the entry in focus; -1 while the streams load and nothing was moved to yet
   int first;              // the first entry on screen
   int visible;            // how many fit
   int warning;            // an XMB row was picked: its warning is up (X downloads for the XMB, O goes back)
   DownloadQuality warningQuality;   // (Test 35) ... which of them
   uint32_t plateFill;
} state;
static Label   warningLabel;
static Label   soundWarningLabel;   // (V4.0.3) the same for the sound, which goes to the Music column
static UiHints warningHints;

// ---- the streams ----

static void fetchWorker(uint64_t arg)
{
   FetchJob *job = (FetchJob *)(uintptr_t)arg;
   setExtractQuiet(1);   // as the list view's details: no format lines, no second try, no JS for an 18+ video
   const Extractor *extractor = findExtractor(job->videoId);
   job->ok = extractor && extractor->extract(job->videoId, &job->info) == 0;
   setExtractQuiet(0);
   __sync_synchronize();
   // the page closed meanwhile: nobody takes the job, so it goes here
   if (!__sync_bool_compare_and_swap(&job->state, FETCH_RUNNING, FETCH_DONE)) free(job);
   exitThread();
}

static void dropFetch(void)
{
   if (!fetchJob) return;
   if (!__sync_bool_compare_and_swap(&fetchJob->state, FETCH_RUNNING, FETCH_ABANDONED)) free(fetchJob);   // done: ours
   fetchJob = NULL;
}

// the size YouTube gives a stream in its address (clen=), 0 where it says none
static long long streamBytes(const StreamFormat *format)
{
   if (!format) return 0;
   for (const char *at = strstr(format->url, "clen="); at; at = strstr(at + 1, "clen="))
      if (at > format->url && (at[-1] == '&' || at[-1] == '?')) return atoll(at + 5);
   return 0;
}

static int shorterSide(const DownloadFormat *format)
{
   return format->width > 0 && format->width < format->height ? format->width : format->height;
}

// ---- the rows ----

static void freeEntries(void)
{
   for (int i = 0; i < entryCount; i++) {
      freeLabel(&entries[i].name);
      freeLabel(&entries[i].note);
      if (entries[i].kind == ENTRY_FORMAT) freeLabel(&entries[i].size);
   }
   entryCount = 0;
}

static int textWidth(void) { return LIST_W - 2 * ROW_PAD - ICON_SIZE - ICON_GAP; }

static void addStatus(const char *text)
{
   Entry *e = &entries[entryCount++];
   memset(e, 0, sizeof *e);
   e->kind = ENTRY_STATUS;
   uiInitLabel(&e->name, UI_WEIGHT_SEMIBOLD, 0, 0, textWidth(), 22, activeTheme->textSecondary, TEXT_NOWRAP_ELLIPSIS, text);
   uiInitLabel(&e->note, UI_WEIGHT_SEMIBOLD, 0, 0, AUTO, NOTE_SIZE, activeTheme->textSecondary, TEXT_NOWRAP, "");
}

static void addFormat(const DownloadFormat *format, long long bytes)
{
   Entry *e = &entries[entryCount++];
   memset(e, 0, sizeof *e);
   e->kind = ENTRY_FORMAT;
   e->quality = DOWNLOAD_APP_FORMAT;
   e->format = *format;
   char name[96], size[32] = "";
   if (format->fps > 0)
      snprintf(name, sizeof name, "%d \xC3\x97 %d  \xC2\xB7  %d fps  \xC2\xB7  %s", format->width, format->height, format->fps,
               format->isVp9 ? "VP9" : "H.264");
   else snprintf(name, sizeof name, "%d \xC3\x97 %d  \xC2\xB7  %s", format->width, format->height, format->isVp9 ? "VP9" : "H.264");
   long long mb = (bytes + 512 * 1024) / (1024 * 1024);   // as the Downloads page says it: "812 MB", "1.2 GB"
   if (bytes > 0 && mb >= 1024) snprintf(size, sizeof size, "%d.%d GB", (int)(mb / 1024), (int)(mb % 1024 * 10 / 1024));
   else if (bytes > 0)          snprintf(size, sizeof size, "%d MB", mb > 0 ? (int)mb : 1);
   uiInitLabel(&e->name, UI_WEIGHT_EXTRABOLD, 0, 0, textWidth() - SIZE_W, NAME_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP_ELLIPSIS, name);
   uiInitLabel(&e->note, UI_WEIGHT_SEMIBOLD, 0, 0, textWidth() - SIZE_W, NOTE_SIZE, activeTheme->textSecondary,
               TEXT_NOWRAP_ELLIPSIS, format->isVp9 ? tr("Plays in TEE Vanced (Downloads), with its Opus sound.")
                                                   : tr("Plays in TEE Vanced (Downloads), with its AAC sound."));
   uiInitLabel(&e->size, UI_WEIGHT_BOLD, 0, 0, AUTO, NOTE_SIZE + 2, activeTheme->textSecondary, TEXT_NOWRAP, size);
}

static void addXmbRows(void)
{
   const char *notes[XMB_ROWS] = {
      tr("Goes to the XMB's Video column: 1080p, or 720p60 for a 60-fps video."),
      tr("Goes to the XMB's Video column: 720p, or 720p60 for a 60-fps video."),   // (V4.0.3)
      tr("Goes to the XMB's Video column: 480p at up to 30 fps."),
      tr("Goes to the XMB's Music column: YouTube's AAC sound (128 kbit/s), unchanged."),
   };
   for (int i = 0; i < XMB_ROWS; i++) {
      Entry *e = &entries[entryCount++];
      memset(e, 0, sizeof *e);
      e->kind = ENTRY_XMB;
      e->quality = XMB_QUALITY[i];
      uiInitLabel(&e->name, UI_WEIGHT_EXTRABOLD, 0, 0, textWidth(), NAME_SIZE, activeTheme->textPrimary,
                  TEXT_NOWRAP_ELLIPSIS, tr(XMB_NAMES[i]));
      uiInitLabel(&e->note, UI_WEIGHT_SEMIBOLD, 0, 0, textWidth(), NOTE_SIZE, activeTheme->textSecondary,
                  TEXT_NOWRAP_ELLIPSIS, notes[i]);
   }
}

static void keepSelectedVisible(void)
{
   if (state.selected < 0) { state.first = 0; return; }
   if (state.selected < state.first) state.first = state.selected;
   if (state.selected >= state.first + state.visible) state.first = state.selected - state.visible + 1;
   // a status line above the first stream stays in sight while there is room for it
   if (state.first == 1 && entries[0].kind == ENTRY_STATUS && state.selected < state.visible) state.first = 0;
   if (state.first < 0) state.first = 0;
}

// the height the last pick of a stream was at (settings.txt download-quality=): the page starts on the first stream at
// or below it - 1440p unless another was picked before
static int rememberedHeight(void)
{
   switch (getDownloadQuality()) {
      case DOWNLOAD_2160P:   return 2160;
      case DOWNLOAD_1080P60: return 1080;
      case DOWNLOAD_480P:    return 480;
      default:               return 1440;
   }
}

// the streams are in (or not): the rows anew, the focus kept on an XMB row it was moved to meanwhile
static void adoptStreams(const FetchJob *job)
{
   DownloadQuality keep = state.selected >= 0 && entries[state.selected].kind == ENTRY_XMB ? entries[state.selected].quality
                                                                                           : DOWNLOAD_QUALITY_COUNT;
   DownloadFormat found[MAX_STREAM_FORMATS];
   long long bytes[MAX_STREAM_FORMATS];
   int count = 0;
   const StreamInfo *info = &job->info;
   if (job->ok && !info->isLive) {
      const StreamFormat *aac = pickBestAudio(info), *opus = pickOpusAudio(info);
      for (int i = 0; i < info->formatCount && count < MAX_STREAM_FORMATS; i++) {
         const StreamFormat *f = &info->formats[i];
         if (f->hasVideo || f->vp9Fallback)   // what YouTube gave, one line a video stream (the resolve was quiet)
            logInfo("[dl]   itag %d %dx%d %d fps %s%s%s%s\n", f->itag, f->width, f->height, f->fps,
                    f->isVp9 ? "VP9" : f->container, f->hasAudio ? " +sound" : "", f->needsCipher ? " ciphered" : "",
                    isAppDownloadFormat(f) ? "" : " - not listed");
         if (!isAppDownloadFormat(f) || f->width <= 0 || f->height <= 0) continue;
         int twin = 0;   // each size and rate of a codec once
         for (int k = 0; k < count && !twin; k++)
            twin = found[k].width == f->width && found[k].height == f->height && found[k].fps == f->fps && found[k].isVp9 == f->isVp9;
         if (twin) continue;
         // the most pixels first, then the most frames
         int at = count;
         while (at > 0 && (found[at - 1].width * found[at - 1].height < f->width * f->height ||
                           (found[at - 1].width * found[at - 1].height == f->width * f->height && found[at - 1].fps < f->fps))) {
            found[at] = found[at - 1];
            bytes[at] = bytes[at - 1];
            at--;
         }
         found[at].itag = f->itag;
         found[at].width = f->width;
         found[at].height = f->height;
         found[at].fps = f->fps;
         found[at].isVp9 = f->isVp9;
         long long video = streamBytes(f), sound = streamBytes(f->isVp9 && opus ? opus : aac);
         bytes[at] = video > 0 ? video + sound : 0;
         count++;
      }
   }
   logInfo("[dl] %s: %d stream(s) to pick from%s\n", job->videoId, count,
           !job->ok ? " (the resolve failed)" : info->isLive ? " (live)" : "");

   freeEntries();
   if (!job->ok)            addStatus(tr("YouTube's formats for this video could not be loaded."));
   else if (info->isLive)   addStatus(tr("A live stream cannot be downloaded."));
   else if (count == 0)     addStatus(tr("YouTube offers this video in no format the PS3 plays."));
   for (int i = 0; i < count; i++) addFormat(&found[i], bytes[i]);
   addXmbRows();

   state.selected = -1;
   for (int i = 0; i < entryCount && keep != DOWNLOAD_QUALITY_COUNT; i++)
      if (entries[i].kind == ENTRY_XMB && entries[i].quality == keep) state.selected = i;
   if (state.selected < 0 && count > 0) {
      int height = rememberedHeight();
      for (int i = 0; i < entryCount && state.selected < 0; i++)
         if (entries[i].kind == ENTRY_FORMAT && shorterSide(&entries[i].format) <= height) state.selected = i;
      if (state.selected < 0) state.selected = count - 1;   // every stream is above it: the smallest
   }
   if (state.selected < 0) state.selected = entryCount - XMB_ROWS;   // no stream: the first XMB row
   keepSelectedVisible();
}

// ---- the screen ----

static void initDownloadChoice(void)
{
   state.screenW = getGfxScreenWidth();
   state.screenH = getGfxScreenHeight();
   state.warning = 0;
   state.selected = -1;
   state.first = 0;
   state.visible = (LIST_BOTTOM - LIST_TOP - PLATE_H) / ROW_H + 1;
   if (state.visible < 1) state.visible = 1;
   state.plateFill = interpolateColor(activeTheme->appBg, uiWithAlpha(activeTheme->hintFill, 0xFF),
                                      (float)(activeTheme->hintFill >> 24) / 255.0f);

   uiInitLabel(&titleLabel, UI_PAGE_TITLE_WEIGHT, CONTENT_X, 0, UI_SAFE_RIGHT - CONTENT_X, UI_PAGE_TITLE_SIZE,
               activeTheme->textPrimary, TEXT_NOWRAP_ELLIPSIS, tr("Download"));
   uiInitTextLabel(&videoLabel, UI_WEIGHT_SEMIBOLD, 0, 0, UI_SAFE_RIGHT - CONTENT_X, 24, activeTheme->textSecondary,
                   TEXT_NOWRAP_ELLIPSIS, pendingItem.title);
   initIcon(&rowIcon, ICON_DOWNLOAD, ICON_SIZE);
   initIcon(&upIcon, ICON_SORT_UP, ARROW_SIZE);
   initIcon(&downIcon, ICON_SORT_DOWN, ARROW_SIZE);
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

   entryCount = 0;
   addStatus(tr("Loading..."));
   addXmbRows();

   // (Test 3) the streams: Home's details resolve stops first (one quiet resolve at a time), then ours begins
   stopVideoDetails();
   fetchJob = (FetchJob *)calloc(1, sizeof *fetchJob);
   if (fetchJob) {
      snprintf(fetchJob->videoId, sizeof fetchJob->videoId, "%s", pendingItem.videoId);
      fetchJob->state = FETCH_RUNNING;
      sys_ppu_thread_t tid;
      if (spawnThread(&tid, fetchWorker, (uint64_t)(uintptr_t)fetchJob, THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB,
                      "dl-streams") != 0) {
         free(fetchJob);
         fetchJob = NULL;
      }
   }
   if (!fetchJob) {   // no thread: the page says so, the XMB's rows still work
      logError("[dl] %s: no thread to ask for its streams\n", pendingItem.videoId);
      freeEntries();
      addStatus(tr("YouTube's formats for this video could not be loaded."));
      addXmbRows();
      state.selected = 1;
   }
}

static int isSelectable(int index) { return index >= 0 && index < entryCount && entries[index].kind != ENTRY_STATUS; }

static void moveSelection(int step)
{
   if (state.selected < 0) {   // nothing in focus yet (the streams load): the first row there is
      for (int i = 0; i < entryCount; i++) if (isSelectable(i)) { state.selected = i; break; }
      keepSelectedVisible();
      return;
   }
   int at = state.selected;
   for (int tries = 0; tries < entryCount; tries++) {
      at = (at + step + entryCount) % entryCount;
      if (isSelectable(at)) break;
   }
   state.selected = at;
   keepSelectedVisible();
}

// the form remembered for the next R3, by the picked stream's height
static void rememberHeight(const DownloadFormat *format)
{
   int shorter = shorterSide(format);
   setDownloadQuality(shorter > 1440 ? DOWNLOAD_2160P : shorter > 1080 ? DOWNLOAD_1440P : shorter > 480 ? DOWNLOAD_1080P60
                                                                                                       : DOWNLOAD_480P);
}

static void updateDownloadChoice(void)
{
   if (fetchJob && fetchJob->state == FETCH_DONE) {   // the streams are in
      __sync_synchronize();
      adoptStreams(fetchJob);
      free(fetchJob);
      fetchJob = NULL;
   }
   if (state.warning) {   // modal: the XMB's warning owns the pad until it is answered
      if (isPadButtonPressed(PAD_BTN_CIRCLE)) { state.warning = 0; return; }
      if (isPadButtonPressed(PAD_BTN_CROSS)) {
         enqueueDownloadAs(&pendingItem, state.warningQuality);   // not kept as the choice: the next R3 is the gallery again
         popScreen();
      }
      return;
   }
   if (isPadButtonPressed(PAD_BTN_CIRCLE)) { popScreen(); return; }
   if      (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_DOWN))) moveSelection(1);
   else if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_UP)))   moveSelection(-1);
   if (isPadButtonPressed(PAD_BTN_CROSS) && isSelectable(state.selected)) {
      const Entry *e = &entries[state.selected];
      if (e->kind == ENTRY_XMB) { state.warning = 1; state.warningQuality = e->quality; return; }   // (Test 35)
      rememberHeight(&e->format);   // the next R3 starts near it
      enqueueDownloadFormat(&pendingItem, &e->format);
      popScreen();   // the rail's download entry shows it from here on
   }
}

static void drawDownloadChoice(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->appBg);
   int last = state.first + state.visible;
   if (last > entryCount) last = entryCount;
   for (int i = state.first; i < last; i++) {
      const Entry *e = &entries[i];
      int y = LIST_TOP + (i - state.first) * ROW_H;
      int textX = CONTENT_X + ROW_PAD + ICON_SIZE + ICON_GAP;
      if (e->kind == ENTRY_STATUS) {   // a line of its own, no plate: "Loading...", or why there are no streams
         uiDrawLabelAt(&e->name, textX, uiLabelYForBaseline(&e->name, y + (PLATE_H + 16) / 2));
         continue;
      }
      int picked = i == state.selected;
      if (picked) {
         uiDrawFocusGlow(CONTENT_X, y, LIST_W, PLATE_H, activeTheme->focusGlow);
         uiFillRounded(CONTENT_X, y, LIST_W, PLATE_H, UI_RADIUS_ROW, state.plateFill);
         uiDrawFocusRing(CONTENT_X, y, LIST_W, PLATE_H, UI_RING_CARD, activeTheme->focusBorder);
      }
      if (rowIcon.tex)
         drawIcon(&rowIcon, CONTENT_X + ROW_PAD, y + (PLATE_H - rowIcon.tex->h) / 2 - rowIcon.offsetY,
                  picked ? activeTheme->accent : activeTheme->textSecondary);
      uiDrawLabelAt(&e->name, textX, uiLabelYForBaseline(&e->name, y + NAME_BASE));
      uiDrawLabelAt(&e->note, textX, uiLabelYForBaseline(&e->note, y + NOTE_BASE));
      if (e->kind == ENTRY_FORMAT && e->size.text[0] && e->size.tt.tex.w > 0)   // the file size at the right end, on the name's line
         uiDrawLabelAt(&e->size, CONTENT_X + LIST_W - ROW_PAD - e->size.tt.tex.w, uiLabelYForBaseline(&e->size, y + NAME_BASE));
   }
   // (Test 3) more rows above or below: a mark beside the list's first and last row on screen
   int arrowX = CONTENT_X + LIST_W + 18;
   if (state.first > 0 && upIcon.tex)
      drawIcon(&upIcon, arrowX, LIST_TOP + (PLATE_H - upIcon.tex->h) / 2 - upIcon.offsetY, activeTheme->textSecondary);
   if (last < entryCount && downIcon.tex)
      drawIcon(&downIcon, arrowX, LIST_TOP + (state.visible - 1) * ROW_H + (PLATE_H - downIcon.tex->h) / 2 - downIcon.offsetY,
               activeTheme->textSecondary);
   uiPlaceLabelCentered(&titleLabel, CONTENT_X, HEADER_Y, HEADER_H);
   drawLabel(&titleLabel);
   uiDrawLabelAt(&videoLabel, CONTENT_X, uiLabelYForBaseline(&videoLabel, SUBTITLE_BASE));
   uiDrawHints(&hints, UI_SAFE_RIGHT, UI_HINTS_BOTTOM_Y, UI_ALIGN_RIGHT);

   if (state.warning) {   // the box as the other screens draw theirs: scrim, panel, the ring of what has the pad
      const Label *text = state.warningQuality == DOWNLOAD_XMB_SOUND ? &soundWarningLabel : &warningLabel;   // (V4.0.3)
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
   dropFetch();   // a resolve still under way finishes on its own and frees its job
   uiTermHints(&hints);
   uiTermHints(&warningHints);
   freeLabel(&warningLabel);
   freeLabel(&soundWarningLabel);
   freeIcon(&rowIcon);
   freeIcon(&upIcon);
   freeIcon(&downIcon);
   freeLabel(&titleLabel);
   freeLabel(&videoLabel);
   freeEntries();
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

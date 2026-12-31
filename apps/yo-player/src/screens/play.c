// play screen - resolve a video, then stream it with the simple-lib-av engine.
//
// Both stream urls are handed straight to the player: simple-lib-av opens each through
// openHttpStream (the http module), so each demuxer reads the moov and then each sample
// on demand by HTTP range - nothing is downloaded in full. Adaptive picks are split: a
// video-only stream plus an audio-only stream, each its own independent http stream.
//
// Follows file-manager's video overlay: the open work runs on a worker
// (createVideoPlayer does blocking network I/O and must stay off the UI thread),
// the UI thread adopts the built player and pulls frames each render frame.

#include "screens/play.h"
#include "i18n.h"   // (V3.1.0) tr: the texts in the language in use
#include "yt-text.h"   // (V3.1.0) localizeYouTubeText: the views in the app's language
#include "extractor.h"
#include "stream-select.h"   // pickBestVideo / pickBestAudio (shared with download)
#include "downloads.h"       // LOCAL_INPUT_PREFIX: a download plays from disk

#include "gfx.h"
#include "hires-output.h"       // (V4.0.4 Test 2) a video in 4K at 24 Hz or 1440p at 50 / 30 Hz, with TEE's HDMI mod
#include "app.h"                // appExitRequested: no way back to 1080p60 when the app ends anyway
#include "theme.h"              // every colour, the letterbox's included
#include "pad.h"
#include "font.h"
#include "ui/label.h"
#include "ui/volume-meter.h"
#include "button-repeat.h"     // left/right scrub auto-repeat
#include "ui-fonts.h"           // the shared Manrope weights (and FONT_POP for subtitles), text placement
#include "ui-draw.h"            // gradients, rounded boxes, rings, circles, fixed-width digits, the safe area
#include "ui-hints.h"           // the HUD's hint row and the overlays' own buttons
#include "thread.h"
#include "screen-manager.h"
#include "string-utilities.h"   // strCopy

#include "video-player.h"
#include "decode-h264.h"        // setH264DecoderPolicy / isH264TeeUsable: the TEE Decoder or cellVdec
#include "audio.h"              // setAudioPcmFeedVolume
#include "storage.h"            // resume position (get/setWatchedPosition)
#include "settings.h"           // sponsorblock-mode (which segment categories auto-skip)
#include "sponsorblock.h"       // skip segments (auto-skip + seek-bar marks)
#include "subtitles.h"          // fetch + parse a caption track; cue lookup during playback
#include "subtitle-translate.h" // (V3.0.3) a track put into the subtitle language with Google Translate
#include "chapters.h"           // description timestamp lines -> chapter list
#include "ps-button.h"          // L3 presses PS for pads the console has no PS button from
#include "ui/console-glyphs.h" // the Triangle glyph on the skip prompt
#include "dbg.h"                // logInfo/logError (bridge)
#include "bench.h"              // (V3.1.0 Test 3) a bench run's own settings, and what the bench reads of the screen
#include "http.h"               // (V3.1.1 Test 4) the streams' rings and how they keep up (updateNetwork)

#include <string.h>
#include <stdlib.h>
#include <stdio.h>              // snprintf (stats overlay)
#include <sys/sys_time.h>       // sys_time_get_system_time (fps measure)

// volume: up/down step the library's VolumeMeter (ui/volume-meter.h), which keeps the input, its repeat and
// the level. Its look - fifteen pills and a bare white number - is not drawn any more: drawVolume shows the
// level as a fill bar with an outlined percentage on a plate, for as long as the meter would have shown.
#define VOLUME_DEFAULT    12
#define VOLUME_NUMBER_WEIGHT UI_WEIGHT_BOLD   // the meter still renders its own number on a step, never drawn now
#define VOLUME_VISIBLE_US 2500000ULL          // the meter's hide delay (private to volume-meter.c), so the
                                              // plate goes exactly when the meter would have

// seek controls (bar + time) show on activity / pause, then auto-hide. left/right scrub the target
// instantly; the engine seek (a decoder flush + fragment reload each time) fires once input goes quiet.
#define SEEK_STEP_SECONDS   5.0f
#define SEEK_APPLY_IDLE_US  400000ULL
// R2/L2 scrub the same way in minute steps, for crossing a long video without holding a direction for ages
#define FAST_SEEK_STEP_SECONDS 60.0f
// L1 this far into a chapter restarts that chapter instead of stepping back one, the way music players do
#define CHAPTER_REWIND_GRACE   3.0f
// (V3.0.2) how long after a chapter jump L1/R1 go by the time since it rather than by the picture (see chapterNow):
// longer than YouTube's keyframe spacing, so the picture is where the jump meant by then
#define CHAPTER_JUMP_HOLD_US   8000000ULL
#define CONTROLS_VISIBLE_US 3000000ULL
#define TOAST_VISIBLE_US    2000000ULL   // how long a toast ("Skipped ...", "Subtitles: ...") stays up

// A live stream (V1.1 Test9) is a line of numbered sq segments (live-source.h) that grows by one every segment
// length. A rewind, a quality switch and the way back to live rebuild the player at a segment; where the picture
// is on that line is the segment its player began with plus the stream time played since its first picture.
#define LIVE_SEGMENT_SEC_DEFAULT 5       // targetDurationSec, when the reply does not say
#define LIVE_WINDOW_SEC_DEFAULT  43200   // maxDvrDurationSec: YouTube's 12 h
#define LIVE_START_BEHIND        3       // live-source.c's START_BEHIND_EDGE: a fresh open begins this far back
#define LIVE_WINDOW_MARGIN       6       // a rewind stays this many segments inside the window's old end, which
                                         // moves on while the player opens
#define LIVE_EDGE_SLACK_SEC      3.0f    // still "live" up to this (and half a segment) behind where an open at
                                         // the edge plays

// ---- the HUD: Bild 2 (2-player.html), in design px on the 1920x1080 canvas ----
// Everything the controls bring up hangs off the safe area (ui-draw.h) and sits on the design's two dark
// gradients. A gradient alone does not carry white text over a white picture. The top one has faded to mid
// grey where Bild 2 puts the meta line and the title, so those two sit on plates of the chips' fill (chips and
// panels bring their own); the text on the bottom gradient (chapter, times, legend) gets a dark outline.
#define HUD_X              UI_SAFE_X               // 96
#define HUD_RIGHT          UI_SAFE_RIGHT           // 1824
#define HUD_W              (HUD_RIGHT - HUD_X)     // 1728
#define TOP_GRADIENT_H     260                     // .78 at the top edge -> clear
#define BOTTOM_GRADIENT_Y  620                     // clear -> .70 at 45 % -> .94 at the bottom edge
#define TEXT_OUTLINE       2                       // px of dark outline round text drawn onto the video

// top left: "channel · views" from the list entry (the resolve has neither, so a typed link has no such
// line) on a chip in the row of the top-right chips, and the title on a plate of the same fill under it.
// Straight on the gradient, as Bild 2 has them, they sat on mid grey over a white picture, with the
// picture's own text running through them.
#define META_SIZE           22
#define META_CHANNEL_WEIGHT UI_WEIGHT_BOLD
#define META_VIEWS_WEIGHT   UI_WEIGHT_REGULAR
#define META_GAP            14
#define CHANNEL_MAX_W       440   // the meta chip ends left of the widest chip row the top right can hold
#define VIEWS_MAX_W         220
#define TITLE_SIZE          44
#define TITLE_WEIGHT        UI_WEIGHT_EXTRABOLD
#define TITLE_MAX_W         1100
#define TITLE_PLATE_Y       (CHIP_Y + CHIP_H + CHIP_GAP)        // 119: under the chip row, so a long title
                                                                // can never run into a chip
#define TITLE_PLATE_H       70    // the title's capitals centred, with room under them for its descenders
#define TITLE_PLATE_BOTTOM  (TITLE_PLATE_Y + TITLE_PLATE_H)     // 189
#define TITLE_PLATE_PAD_X   CHIP_PAD_X       // 16, so the title starts where the meta line does
#define TITLE_PLATE_RADIUS  UI_RADIUS_CARD   // 16

// top right: a chip for each thing that is known - quality, the audio track (several tracks only),
// subtitles (when the video has any)
#define CHIP_Y              64
#define CHIP_H              43
#define CHIP_PAD_X          16
#define CHIP_GAP            12
#define CHIP_RADIUS         10
#define CHIP_TEXT_SIZE      20
#define CHIP_TEXT_WEIGHT    UI_WEIGHT_BOLD
#define AUDIO_CHIP_RADIUS   12     // the radius of ring-r20-w3 at AUDIO_RING_SCALE, so the ring follows it
#define AUDIO_RING_SCALE    0.6f   // a 1.8-px ring: Bild 2's 2-px inset ring, as near as the texture goes
#define AUDIO_RING_ALPHA    0x99   // the ring is the accent at 60 %
#define AUDIO_NAME_MAX_W    340
#define SUBS_CHIP_MAX_W     360

// above the timeline, "row A": the chapter name and "· Chapter n of m" on the left, the time (or LIVE) on
// the right
#define ROW_A_TOP           856    // what subtitles keep clear of while the HUD is up
#define ROW_A_BASELINE      882
#define ROW_A_SIZE          24
#define CHAPTER_NAME_WEIGHT UI_WEIGHT_BOLD
#define CHAPTER_INFO_WEIGHT UI_WEIGHT_SEMIBOLD
#define CHAPTER_NAME_MAX_W  1000   // ends in "..." past this (titles are 63 bytes at most, so it rarely does)
#define ROW_A_GAP           34     // between the chapter block, a legend that moved up here, and the time
#define LIVE_BADGE_Y        (ROW_A_BASELINE - 24)   // the 30-px badge centred on row A's capitals
#define LIVE_BEHIND_GAP     14     // between how far a live stream plays behind ("-1:23") and its LIVE badge

// the timeline: a piece per chapter with 5-px gaps (one piece without chapters), the knob on top
#define TRACK_Y             916
#define TRACK_H             8
#define TRACK_RADIUS        4
#define KNOB_CY             920
#define KNOB_D              26
#define KNOB_HALO_D         38
#define KNOB_GLOW_SCALE     0.583f // schein-r23 spread to about 120 px round the 26-px knob
#define SPONSOR_MIN_W       4      // a segment shorter than this on the bar still shows as a mark

// the hint row, with the SponsorBlock legend at its right end - or above the timeline when it has no room
// there (layoutLegend)
#define HINT_ROW_Y          952    // the glyphs' top: the row is centred on y 969, as in Bild 2
#define HINT_ROW_GAP        34     // Bild 2's gap between hints
#define HINT_ROW_MIN_GAP    16     // how far it may close up before it would have to give up width
#define LEGEND_SIZE         20
#define LEGEND_WEIGHT       UI_WEIGHT_SEMIBOLD
#define LEGEND_DOT          10
#define LEGEND_DOT_GAP      8
#define LEGEND_ITEM_GAP     18
#define LEGEND_GAP          34     // the last hint -> the legend
#define LEGEND_LINE_TOP     826    // the legend's own line above row A, when neither row has room for it
#define LEGEND_LINE_BASELINE 846

// the times on row A, in fixed-width digits (ui-draw.h) so they do not twitch as they count: the position
// 24/700, " / total" 24/600 as in Bild 2. The percentage on the volume plate uses the position's digits.
#define TIME_TEXT_SIZE     24
#define TIME_TEXT_WEIGHT   UI_WEIGHT_BOLD
#define TOTAL_TEXT_WEIGHT  UI_WEIGHT_SEMIBOLD   // also the start times in the chapter list

// toasts: a pill under the chips at the top right, level with the title plate - or under the plate, when it
// would reach the plate
#define TOAST_TEXT_SIZE    22
#define TOAST_TEXT_WEIGHT  UI_WEIGHT_BOLD
#define TOAST_H            56
#define TOAST_PAD_X        24
#define TOAST_RADIUS       UI_RADIUS_PANEL                   // 28: a pill at this height
#define TOAST_Y            TITLE_PLATE_Y                     // 119
#define TOAST_Y_LOW        (TITLE_PLATE_BOTTOM + CHIP_GAP)   // 201
#define TOAST_TITLE_GAP    32
#define TOAST_MAX_WIDTH    1000   // ends in "..." past this: a long audio-track name used to be cut off bare

// the volume plate on the left, between the stats panel and the bottom block
#define VOLUME_PLATE_Y      392
#define VOLUME_PLATE_W      96
#define VOLUME_PLATE_H      376
#define VOLUME_NUMBER_BOX_Y (VOLUME_PLATE_Y + 22)   // the percentage's capitals centred in this 36-px box
#define VOLUME_NUMBER_BOX_H 36
#define VOLUME_BAR_W        12
#define VOLUME_BAR_TOP      (VOLUME_PLATE_Y + 76)
#define VOLUME_BAR_BOTTOM   (VOLUME_PLATE_Y + VOLUME_PLATE_H - 76)
#define VOLUME_ICON_CY      (VOLUME_PLATE_Y + VOLUME_PLATE_H - 40)

// "Loading..." and the failure reason, centred on the black screen
#define STATUS_TEXT_SIZE   24
#define STATUS_TEXT_WEIGHT UI_WEIGHT_BOLD
#define FAIL_TEXT_W        1400   // (V4.0.2) a failure reason wraps here, its lines centred under each other

// subtitles: triangle cycles off -> track 1 -> track 2 -> ... -> off; the active cue draws low on the
// picture, above the bottom block while the HUD is up (and above the skip offer while that stands too), and
// the chip at the top right names the chosen track. (V3.0.0, GitHub issue #1) The cue is in Manrope Bold where
// Manrope has its letters - Czech, Polish, Hungarian, Romanian, Turkish, Greek, Cyrillic, Vietnamese - and in
// FONT_POP otherwise (Japanese): FONT_POP's Latin is Latin-1 only, and left the gaps the issue showed (" e icha").
#define SUBTITLE_TEXT_SIZE 30
#define SUBTITLE_WEIGHT    UI_WEIGHT_BOLD
#define SUBTITLE_MAX_W     1480   // wraps short of the volume plate on the left (and its mirror on the right)
#define SUBTITLE_BOTTOM    975    // the cue's bottom while the HUD is hidden
#define SUBTITLE_HUD_GAP   20     // clear of the HUD block (or the skip offer) above which it moves
#define SUBTITLE_PAD_X     16
#define SUBTITLE_PAD_Y     6
#define SUBTITLE_RADIUS    12

// the "Skip by choice" offer panel (Bild 2): the Triangle on a disc, "Skip <category>", and under it the
// category's colour and the time left in the segment
#define SKIP_PROMPT_TEXT    24
#define SKIP_PROMPT_WEIGHT  UI_WEIGHT_EXTRABOLD   // "Skip sponsor" in Bild 2: 24/800
#define SKIP_Y              760
#define SKIP_H              90
#define SKIP_PAD_L          16
#define SKIP_PAD_R          22
#define SKIP_RADIUS         UI_RADIUS_ROW         // 18
#define SKIP_RING_SCALE     0.9f                  // ring-r20-w3 at radius 18: Bild 2's inset ring, 2.7 px
#define SKIP_DISC_D         40
#define SKIP_GLYPH_H        30                    // the console's Triangle inside the 40-px disc
#define SKIP_TEXT_DX        (SKIP_PAD_L + SKIP_DISC_D + 16)   // 72: the panel's left -> its text
#define SKIP_TITLE_BASELINE 40                    // from the panel's top
#define SKIP_SUB_BASELINE   70
#define SKIP_SUB_SIZE       20
#define SKIP_SUB_WEIGHT     UI_WEIGHT_SEMIBOLD
#define SKIP_SUB_DOT        10
#define SKIP_SUB_DOT_GAP    8

// the stats (R3), description (SELECT) and chapter (START) panels: Ember panels in Manrope
#define PANEL_PAD_X        48
#define PANEL_HEADER_H     104    // the heading and that panel's own buttons, centred on y 52
#define PANEL_TITLE_SIZE   UI_SHELF_TITLE_SIZE
#define PANEL_TITLE_WEIGHT UI_SHELF_TITLE_WEIGHT
#define SCROLLBAR_W        6

// description overlay: SELECT toggles the description on a panel over the video; up/down scroll it. Body
// text (Ember 22-24/400) at the larger end, as a whole page of it is read from the sofa.
#define DESCRIPTION_PANEL_X     192
#define DESCRIPTION_PANEL_Y     96
#define DESCRIPTION_PANEL_W     (UI_SCREEN_W - 2 * DESCRIPTION_PANEL_X)                   // 1536
#define DESCRIPTION_PANEL_H     (UI_SCREEN_H - 2 * DESCRIPTION_PANEL_Y)                   // 888
#define DESCRIPTION_VIEW_X      (DESCRIPTION_PANEL_X + PANEL_PAD_X)
#define DESCRIPTION_VIEW_Y      (DESCRIPTION_PANEL_Y + PANEL_HEADER_H + 24)               // 224
#define DESCRIPTION_VIEW_H      (DESCRIPTION_PANEL_Y + DESCRIPTION_PANEL_H - 40 - DESCRIPTION_VIEW_Y)   // 720
#define DESCRIPTION_TEXT_W      (DESCRIPTION_PANEL_W - 2 * PANEL_PAD_X - 32)             // 1408, room for the bar
#define DESCRIPTION_FADE_H      32
#define DESCRIPTION_TEXT_SIZE   24
#define DESCRIPTION_TEXT_WEIGHT UI_BODY_WEIGHT
#define DESCRIPTION_SCROLL_STEP 40
#define DESCRIPTION_MAX_CUTS    8    // shortening steps for a text too long to render (renderDescription)
#define DESCRIPTION_CUT_REACH   48   // how far back from the resolve's cut the last whole word is looked for

// chapter picker: START toggles a centred list of the video's chapters on a panel; up/down select
// (the window follows the selection), cross jumps there, circle/START close without jumping.
#define CHAPTER_TEXT_SIZE    24
#define CHAPTER_TITLE_WEIGHT UI_WEIGHT_BOLD       // a row title (Ember 22-24/700); the time beside it 600
#define CHAPTER_TITLE_MAX_W  990
#define CHAPTER_ROW_HEIGHT   60
#define CHAPTER_VISIBLE_ROWS 12
#define CHAPTER_TIME_GAP     24   // between the right-aligned time column and the title column
#define CHAPTER_ROW_INSET    24   // the selected row's plate reaches this far past the text on either side
#define CHAPTER_LIST_PAD_TOP 12
#define CHAPTER_LIST_PAD_BOTTOM 28
#define CHAPTER_PANEL_MIN_W  840  // the heading and the panel's own buttons need this much
#define CHAPTER_PANEL_MAX_W  1536

// the HUD's hint row, in Bild 2's order plus Back (UEBERGABE 6); the indices are uiAddHint's, in this order
#define HINT_CROSS    0
#define HINT_L1       1
#define HINT_R1       2
#define HINT_L2       3
#define HINT_R2       4
#define HINT_SQUARE   5
#define HINT_TRIANGLE 6
#define HINT_START    7
#define HINT_SELECT   8
#define HINT_CIRCLE   9

// where the SponsorBlock legend sits this frame (layoutLegend)
typedef enum { LEGEND_NONE, LEGEND_IN_HINT_ROW, LEGEND_IN_ROW_A, LEGEND_OWN_LINE } LegendPlace;

// the video to play, set by playVideo() before the screen is pushed. defaults to
// a short public clip so pushing the screen directly still does something.
static char requestedInput[256] = "jNQXAC9IVRw";   // "Me at the zoo"

typedef enum { STAGE_LOADING, STAGE_FAILED, STAGE_PLAYING } Stage;

// the options menu (START with the controls up): one page of rows, Quality opening a second with the qualities
#define MAX_QUALITY_CHOICES 6
#define OPTION_ROWS         4
#define OPTION_TEXT_MAX_W   720
enum { OPTION_QUALITY, OPTION_CHAPTERS, OPTION_AUTOPLAY, OPTION_SUBTITLES };
// (V3.0.3, asked for on PSX-Place) the subtitle style page: a preview of a subtitle in the style set, over a stand-in
// for the picture, and a row per field (settings.h SubtitleStyleField) whose value LEFT/RIGHT change
#define STYLE_PANEL_W          900
#define STYLE_PREVIEW_H        150
#define STYLE_PREVIEW_GAP      16
#define STYLE_PREVIEW_BACKDROP 0xFF3C4A5Au
#define STYLE_PREVIEW_TEXT     "Sample subtitle"
typedef struct { int itag, width, height, fps, isVp9; char url[MAX_STREAM_URL]; } QualityChoice;

static struct {
   volatile Stage   stage;
   char             message[768];     // failure reason (worker writes, UI reads); (V4.0.2) a translated one
                                      // runs to a few hundred bytes (what an age-restricted video needs)
   int              failShown;        // (V4.0.2) the reason is in statusLabel's texture (showFailText)
   VideoPlayer     *pendingPlayer;    // built by the worker, adopted by the UI thread
   volatile int     workerDone;
   volatile int     leaving;          // (V4.0.2) termPlay: the worker's waits end, its resolve stops
   volatile int     adWaitLeft;       // (V4.0.2) seconds until YouTube's ads before the video have had their time
   int              threadActive;
   sys_ppu_thread_t workerTid;
   VideoPlayer     *player;
   int              screenW, screenH;
   int              firstFrameSeen;   // a real frame has been presented (loading status ends, save is safe)
   uint64_t         firstFrameUs;     // (V3.1.1 Test 7) ... when (the network check's grace after it)
   // (V3.1.1 Test 4) the network (updateNetwork): paused while a stream catches up - since when, and whether the
   // viewer had paused (X while it waits changes that) - the last two stalls, Auto's last step, and since when the
   // download has been too slow for the quality playing / fast enough for the next one up (0: it is not)
   int              netBuffering, netUserPaused;
   uint64_t         netBufferingSinceUs;
   uint64_t         netStallUs[2];
   uint64_t         netLastStepUs, netSlowSinceUs, netFastSinceUs;
   uint64_t         netLoadingSinceUs;   // the player has been up this long without its first picture
   int              showStats;        // R3 toggles a debug overlay
   char             title[256];        // resolved video title (worker sets, UI reads after adoption)
   char             description[2048]; // resolved video description (worker sets, UI reads after adoption)
   int              descriptionCut;    // the resolve cut it to fit (it filled StreamInfo.description)

   // description overlay: the text is rasterised once, on first open, into one tall texture that
   // up/down scroll. playback carries on untouched underneath.
   int              descriptionVisible;
   int              descriptionRendered;
   int              descriptionScroll;   // pixels scrolled down into the text

   // chapter picker: chapters come out of the description at resolve time; when that finds none, a
   // side worker asks the /next endpoint (YouTube's own chapter list). the row labels are rasterised
   // on first open, and the widest row sizes the panel.
   ChapterList      chapters;            // parsed by the worker (UI reads after adoption)
   ChapterList      fetchedChapters;     // /next result (worker writes, copied over on reap)
   volatile int     chWorkerDone;
   int              chThreadActive, chFetchTried;
   sys_ppu_thread_t chWorkerTid;
   int              chaptersVisible;
   int              chaptersRendered;
   int              chapterSelected;
   int              chapterTimeWidth;    // widest time label (the right-aligned time column)
   int              chapterPanelWidth;
   int              chapterJump;         // (V3.0.2) the chapter the last L1/R1 or picker jump went to (-1 none)...
   uint64_t         chapterJumpUs;       // ...and when: see chapterNow

   // the options menu: Quality, Chapters, Autoplay. Quality opens the list of the qualities this video offers
   // that the player can play (the worker fills it at resolve); a pick rebuilds the player at the position.
   int              optionsVisible;
   int              optionsLevel;         // 0 the menu, 1 the quality list, 2 (V3.0.3) the subtitle style
   // (V3.0.1) the audio track list (Square): every track by name, the one playing marked; X changes to the one picked
   int              audioPickerVisible;
   int              audioPickerSelected;
   int              audioLabelsRendered;
   int              audioPanelWidth;
   int              optionsSelected;
   QualityChoice    qualities[MAX_QUALITY_CHOICES];   // the best first
   int              qualityCount;
   int              qualityPick;          // the one playing, -1 = none of them (a muxed or fallback pick)
   int              controlsHidden;       // O put the controls away (even while paused) until the next activity

   int              vidItag, vidW, vidH, vidFps, audItag;   // picked formats (worker sets, UI reads)
   // (V4.0.4 Test 2) TEE's HDMI mod (hires-output.h): the mode it has ready, whether this video plays in it, and - set last
   // by whoever decides, the worker or a change of quality - that the UI thread has to see to it (updatePlay)
   int              hiresOffered;
   HiresMode        hiresMode;
   int              hiresWanted;
   volatile int     hiresDue;
   int              isLive;           // a live stream: no duration, no resume/save; a rewind only with its DVR

   // a live stream's segment line (see LIVE_SEGMENT_SEC_DEFAULT): the worker sets the stream's part, the UI the
   // player's. The edge is the one the resolve saw, moved on one segment per segment length since.
   int              liveEnded;         // a live stream that is over (YouTube's post-live recording): its last
                                       // segment is the end, it plays from its start and has a video's timeline
   int              liveDvr;           // the streamer left the rewind on (YouTube's DVR); always on an ended one
   int              liveSegmentSec;    // seconds per segment: 5, or 2 for low latency
   int              liveWindowSegs;    // how many segments back the rewind reaches
   long             liveFloorSq;       // the earliest segment there is: the manifest's first, else 0
   long             liveEdgeSq;        // the newest segment at the resolve...
   uint64_t         liveEdgeUs;        // ...and when the resolve saw it
   long             liveFirstSq;       // the segment the current player began with
   uint64_t         liveFirstPtsNs;    // the pts of its first picture
   int              liveAnchored;      // that picture has been presented
   int              liveOpenedAtEdge;  // the current player was opened at the live edge (not at a segment)...
   float            liveLatencySec;    // ...and played this far behind the newest moment then: what counts as live
   char             liveVideoOpen[MAX_STREAM_URL + 48];   // reopenWorker's input on a live stream: the descriptors
   char             liveAudioOpen[MAX_STREAM_URL + 48];   // with the edge now and the segment to begin at

   // audio tracks (Square): a video YouTube serves in several languages - the uploader's own, or its AI
   // auto-dubs - keeps every track's url from the resolve, so Square can reopen the player on another one at
   // the current position without resolving again. The extractor sorts the original first, and that is the
   // track that starts playing.
   AudioTrack       audioTracks[MAX_AUDIO_TRACKS];   // copied from the resolve (worker sets)
   int              audioTrackCount;   // 0 unless there are at least two to choose between
   int              audioTrackPick;    // index of the track playing now
   int              videoIsVp9;        // (V3.0.1) the picture is VP9: a track plays its Opus stream, else its AAC one
   char             videoUrl[MAX_STREAM_URL];   // the video stream (every track pairs with it); kept for a reopen too
   char             audioUrl[MAX_STREAM_URL];   // the separate audio stream it opened with ("" = muxed)
   char             aacUrl[MAX_STREAM_URL];     // (V3.0.0) the AAC stream (H.264's sound) ...
   char             opusUrl[MAX_STREAM_URL];    // ... and the Opus one (VP9's): a quality switch takes the right one
   // (Test 14) the 1080p VP9 stream beside each 1440p one of the video (303 beside 308, 248 beside 271): a player on
   // the 1440p one gets it beside, and changes over to it where 1440p is too heavy (createVideoPlayerVp9)
   struct { char mainUrl[MAX_STREAM_URL], lowUrl[MAX_STREAM_URL]; int lowItag, lowW, lowH; } vp9Pairs[3];   // (V3.1.0) 4K's too
   int              vp9PairCount;
   int              vp9LowItag, vp9LowW, vp9LowH;   // the pair of the player built last (the stats panel's 1080p line)
   int              reopenPending;     // the player is being rebuilt after the end (reopenAt)
   float            reopenAtSec;       // where the rebuilt player starts
   int              switchTarget;      // switchWorker input: the track it is building
   int              switchPending;     // an audio switch is building (the old player is already freed)
   int              switchReverting;   // this build is the fallback to the track we came from
   int              switchWasPaused;   // carry the paused state across the rebuild
   float            switchStartSec;    // position to resume the rebuilt player at
   char             audioNotice[256];   // "Audio 2/5: German (auto-dubbed)", shown once the picture is back
   int              audioNoticePending;
   const uint8_t   *lastFrame;        // fps measure: a changed pointer means a newly presented frame
   int              framesThisSecond, measuredFps;
   uint64_t         fpsTickUs;

   // seek: the UI owns the scrub target so the bar moves instantly; the engine seek is deferred until
   // the input goes quiet (each apply costs a decoder flush + fragment reload)
   int              seeking;
   float            seekTarget;
   float            seekFrom;          // the playhead when this scrub began: a target past it is a step forward
   uint64_t         lastSeekInputUs;
   uint64_t         controlsShownUs;   // last activity, for the bar/time auto-hide

   // sponsorblock: fetched on a side thread (in parallel with resolve/open), then auto-skipped during
   // playback and drawn on the seek bar. sbReady goes up once the thread is reaped and segments are safe.
   SponsorSegments  sb;
   volatile int     sbWorkerDone;
   int              sbThreadActive, sbReady;
   int              skipPrompt;        // index of the segment offering a manual skip, -1 when none
   int              skipPromptShown;   // which segment the prompt label was last rasterised for
   sys_ppu_thread_t sbWorkerTid;
   uint64_t         toastShownUs;      // brief toast timer (0 = hidden)

   // subtitles: triangle picks a track (-1 = off, the default); a worker fetches it in the background
   // (updatePlay respawns the fetch whenever the pick and the fetched track disagree), and once ready
   // the cue for the current position drives subtitleLabel each frame.
   CaptionTrack     captionTracks[MAX_CAPTION_TRACKS];   // copied from the resolve (worker sets)
   int              captionCount;
   int              subtitlePick;        // chosen track index, -1 = off
   int              subtitleFetched;     // track index the fetch (in flight or done) belongs to, -1 = none
   int              subtitlesReady;      // fetched track is safe to read
   int              subtitleScanFrom;    // cue lookup cache (getSubtitleCueText)
   int              subtitleFetchRc;     // (V3.0.0) what fetchSubtitles answered (V3.0.3: or the translation)
   SubtitleTrack   *subtitleTrack;       // heap; ~800 KB, allocated on first enable, freed on exit
   // (V3.0.3) a translated track: the worker stays on after the fetch, translating, and the cues are read while it
   // does once it has published them; stoppedShown is the toast for a translation Google broke off, said once
   SubtitleTranslation subtitleTranslation;
   int              subtitleStoppedShown;
   volatile int     subWorkerDone;
   int              subThreadActive;
   sys_ppu_thread_t subWorkerTid;

   // the HUD (Bild 2): what its labels were last set for, so they rasterise only when that changes
   int              hudChapter;          // chapter row A names, -1 = none (no chapters, or live)
   int              hudChapterCount;     // ...out of how many
   int              skipTimeReserveW;    // the offer's countdown at its widest (the segment's length)
   int              crossCaptionMaxW;    // the widest the Cross / Triangle captions get: the legend's
   int              triangleCaptionMaxW; // place is judged by these, so it does not hop on pause or offer
   int              chapterReserveFor;   // chapter count the row-A reserve below was measured for
   int              chapterReserveW;     // the widest chapter block row A can show for this chapter list

   // the SponsorBlock legend: the categories that occur in this video, in the order they first come along
   // the timeline, and where it fits this frame
   int              legendBuilt;
   int              legendCount;
   int              legendWidth;
   SponsorCategory  legendCategories[SPONSOR_CATEGORY_COUNT];
   LegendPlace      legendPlace;
} state;

#define STAT_LINES 7   // video, frame rate and decoder, audio, time, (V3.1.1 Test 4) the network, (V4.0.4 Test 2) the
                       // screen - and how to put it away
// R3's stats panel: in body text, on a panel under the title block and clear of the volume plate below it
#define STATS_TEXT_SIZE    UI_BODY_SIZE
#define STATS_TEXT_WEIGHT  UI_BODY_WEIGHT
#define STATS_Y            (TITLE_PLATE_BOTTOM + CHIP_GAP)   // 201
#define STATS_PANEL_W      660    // (Test 14) room for "VP9 (1440p too heavy)" on the video line
#define STATS_PAD_X        24
#define STATS_PAD_Y        20
#define STATS_LINE_H       32

// The fonts are the app's shared ones (ui-fonts.h), opened once in main.c: none is opened or closed here.
static Label statusLabel;
static Label statLabels[STAT_LINES];
static UiDigits timeDigits;                   // row A's position (24/700) and the volume percentage
static UiDigits totalDigits;                  // row A's " / total" (24/600) and the chapter list's start times
static UiDigits skipDigits;                   // the skip offer's countdown (20/600)
static Label toastLabel;                      // brief toast ("Skipped ...", "Autoplay on", ...)
static Label skipPromptLabel;                 // "Skip Intro" on the offer panel
static Label skipSuffixLabel;                 // " · SponsorBlock" after the offer's countdown
static Label titleLabel;                      // video title, top-left while the HUD is up
static Label channelLabel;                    // the list entry's channel, above the title
static Label metaDotLabel;                    // the dot between channel and views
static Label viewsLabel;                      // the list entry's view count
static Label qualityLabel;                    // quality chip ("1080p")
static Label audioNameLabel;                  // audio chip: the track playing...
static Label audioCountLabel;                 // ...and " · n/m"
static Label subtitleLabel;                   // active subtitle cue
static Label subsHudLabel;                    // subtitle chip: "Subtitles off" / "Subtitles: <track>"
static Label chapterNameLabel;                // row A: the chapter the playhead is in
static Label chapterInfoLabel;                // row A: " · Chapter n of m"
static Label liveLabel;                       // row A on a live stream, where the time would be
static Label legendLabels[SPONSOR_CATEGORY_COUNT];   // the legend's category names
static Label chapterLabels[MAX_CHAPTERS];     // chapter titles (picker overlay rows)
static Label descriptionHeading, chaptersHeading;    // the two overlay panels' headings
static Label optionsHeading, qualityHeading;          // the options menu's two pages
static Label optionLabels[OPTION_ROWS];               // "Quality: ...", "Chapters", "Autoplay: On"
static Label qualityLabels[MAX_QUALITY_CHOICES + 1];  // "Auto (1080p60)", then one per quality
static Label audioTracksHeading;                      // (V3.0.1) the audio track list: its heading...
static Label audioTrackLabels[MAX_AUDIO_TRACKS];      // ...and the tracks' names, as YouTube gives them
static Label audioOnLabel;                            // ..."Playing", beside the track that plays
static UiHints audioPickerHints;
static UiHints optionHints;
static Label styleHeading;                            // (V3.0.3) the subtitle style page: its heading,
static Label styleLabels[SUBTITLE_STYLE_FIELDS];      // "Text color: White", ...
static Label stylePreviewLabel;                       // the sample subtitle, white like subtitleLabel
static UiHints styleHints;
static int subtitleLabelSize;                         // the size subtitleLabel and the sample were made at
static UiHints hudHints;                      // the HUD's hint row
static UiHints descriptionHints, chapterHints;       // each overlay's own buttons, in its heading
static TextTexture descriptionTexture;        // whole description as one tall texture (scrolled by draw)

// the library meter (input, repeat, level; drawn by drawVolume); its level is kept in `volumeLevel` outside
// `state` so it survives across videos.
static VolumeMeter volumeMeter;
static int volumeLevel = VOLUME_DEFAULT;

// (V3.1.0 Test 3) the sound's volume: the meter's, or none in a bench run with mute=1 (bench.h) - the feed runs on all
// the same, so the clock the picture keeps to is the one it always is
static float feedVolume(void)
{
   BenchPlay bench;
   return getBenchPlay(&bench) && bench.mute ? 0.0f : getVolumeMeterFraction(&volumeMeter);
}

static void fail(const char *reason)
{
   logError("[yt] play failed: %s\n", reason);
   strCopy(state.message, sizeof state.message, reason);
   __sync_synchronize();   // publish message before the UI thread sees STAGE_FAILED
   state.stage = STAGE_FAILED;
}

static void writeLiveDescriptor(char *out, int cap, const char *descriptor, long edgeSq, long playSq);   // below

// (V3.0.0, GitHub issue #4) YouTube translates most videos' subtitles - its "auto-translated" tracks, which other
// players offer and this one did not. When the video has no track in the language set for subtitles
// (getSubtitleLanguage: the region's by default), one is made from a translatable track - one a person wrote before
// speech recognition - and put first, so one press of Triangle shows it. (V3.0.3) YouTube refuses its own
// translations (&tlang=) to this player, so the track's url stays the source's and the subtitle worker translates
// what it fetches (subtitle-translate.h); `translated` and the language code mark it.
static void addTranslatedSubtitles(const StreamInfo *info)
{
   const char *code = info->translateCode;
   if (!code[0] || !isSubtitleLanguageShown(code)) return;
   size_t codeLength = strlen(code);
   const CaptionTrack *source = NULL;
   for (int i = 0; i < info->captionCount; i++) {
      const CaptionTrack *track = &info->captions[i];
      if (strncmp(track->languageCode, code, codeLength) == 0 &&
          (track->languageCode[codeLength] == 0 || track->languageCode[codeLength] == '-')) return;   // it has one
      if (track->translatable && (!source || (source->autoGenerated && !track->autoGenerated))) source = track;
   }
   if (!source) return;
   CaptionTrack translated = *source;
   strCopy(translated.languageCode, sizeof translated.languageCode, code);
   snprintf(translated.name, sizeof translated.name, tr("%s (auto-translated)"), info->translateName);
   translated.translatable = translated.autoGenerated = 0;
   translated.translated = 1;
   int keep = state.captionCount < MAX_CAPTION_TRACKS ? state.captionCount : MAX_CAPTION_TRACKS - 1;
   for (int i = keep; i > 0; i--) state.captionTracks[i] = state.captionTracks[i - 1];
   state.captionTracks[0] = translated;
   state.captionCount = keep + 1;
   logInfo("[yt] subtitles: %s, from the %s track\n", translated.name, source->languageCode);
}

// builds the player for a video and its audio; for an ended live stream picked up where it was left (playSq >= 0)
// both descriptors begin at that segment
// (Test 14) the 1440p VP9 streams of the video with the 1080p VP9 stream of the same frame rate beside each.
// (V3.1.0) A 4K stream gets the video's 1440p VP9 stream of its frame rate beside it (313 with 271)
static void pairVp9Streams(const StreamInfo *info)
{
   state.vp9PairCount = 0;
   for (int i = 0; i < info->formatCount && state.vp9PairCount < 3; i++) {
      const StreamFormat *high = &info->formats[i];
      if (!high->hasVideo || !high->isVp9 || high->height <= 1080 || !high->url[0]) continue;
      for (int j = 0; j < info->formatCount; j++) {
         const StreamFormat *low = &info->formats[j];
         int lowFits = high->height > 1440 ? low->hasVideo && low->isVp9 && !low->vp9Fallback && low->height > 1080 &&
                                             low->height <= 1440
                                           : low->vp9Fallback;
         if (!lowFits || !low->url[0] || low->needsCipher || (low->fps >= 50) != (high->fps >= 50)) continue;
         strCopy(state.vp9Pairs[state.vp9PairCount].mainUrl, MAX_STREAM_URL, high->url);
         strCopy(state.vp9Pairs[state.vp9PairCount].lowUrl, MAX_STREAM_URL, low->url);
         state.vp9Pairs[state.vp9PairCount].lowItag = low->itag;
         state.vp9Pairs[state.vp9PairCount].lowW = low->width;
         state.vp9Pairs[state.vp9PairCount].lowH = low->height;
         logInfo("[yt] VP9 itag %d has itag %d %dx%d beside it for the busy stretches\n", high->itag, low->itag, low->width,
                 low->height);
         state.vp9PairCount++;
         break;
      }
   }
}

// (V3.0.1) the stream of audio track i that goes with the picture: Opus beside VP9 (decoded on the PPU, as every SPE
// is on the picture), AAC beside H.264 - the other one where YouTube serves the track without it, as a quality
// switch does for a single track (chooseQuality)
static const AudioTrack *trackStream(int i, int vp9, const char **url)
{
   const AudioTrack *track = &state.audioTracks[i];
   *url = (vp9 && track->opusUrl[0]) || !track->url[0] ? track->opusUrl : track->url;
   return track;
}

static const char *trackAudioUrl(int i, int vp9)
{
   const char *url;
   trackStream(i, vp9, &url);
   return url;
}

static int trackAudioItag(int i, int vp9)
{
   const char *url;
   const AudioTrack *track = trackStream(i, vp9, &url);
   return url == track->opusUrl ? track->opusItag : track->itag;
}

// (Test 14) a player for these streams: with the 1080p VP9 stream beside a 1440p one that has it
// (V3.1.1 Test 4) the most Auto plays for the rest of the session, since the network was too slow for more (0: no
// such limit) - kept across videos, so the next one does not start where this one could not keep up (updateNetwork)
static int netCapHeight;

// (V3.1.1 Test 4) the most an H.264 stream's ring may take (http.h setHttpStreamRingMax): 20 s of a 1080p60 stream ahead
// of the picture instead of 2.7. With the TEE Decoder open at 1080p some 44 MB stay free; VP9 and 4K, whose memory is
// spoken for, keep their 4 MB rings.
#define PLAY_H264_RING_MAX (16ull * 1024 * 1024)

static VideoPlayer *openPlayer(const char *videoUrl, const char *audioUrl)
{
   const char *low = NULL;
   for (int i = 0; i < state.vp9PairCount && !low; i++)
      if (strcmp(state.vp9Pairs[i].mainUrl, videoUrl) == 0) {
         low = state.vp9Pairs[i].lowUrl;
         state.vp9LowItag = state.vp9Pairs[i].lowItag;
         state.vp9LowW = state.vp9Pairs[i].lowW;
         state.vp9LowH = state.vp9Pairs[i].lowH;
      }
   // (V3.1.1 Test 4) googlevideo names the container: H.264 comes as mp4, VP9 as webm
   setHttpStreamRingMax(!low && strstr(videoUrl, "mime=video%2Fmp4") ? PLAY_H264_RING_MAX : 0);
   VideoPlayer *player = createVideoPlayerVp9(videoUrl, low, audioUrl, allocGfxVideoBuffer, freeGfxVideoBuffer);
   setHttpStreamRingMax(0);
   return player;
}

// (V3.1.1 Test 4) whether the viewer has the video paused - not the player, which also stands while the network catches
// up (updateNetwork): the hints, the controls and an audio switch go by this
static int viewerPaused(void) { return state.netBuffering ? state.netUserPaused : isVideoPaused(state.player); }

static VideoPlayer *createPlayerFor(const StreamFormat *video, const StreamFormat *audio, long playSq)
{
   char videoPath[MAX_STREAM_URL + 48], audioPath[MAX_STREAM_URL + 48];
   const char *openVideo = video->url, *openAudio = audio ? audio->url : NULL;
   if (playSq >= 0) {
      writeLiveDescriptor(videoPath, sizeof videoPath, video->url, state.liveEdgeSq, playSq);
      if (videoPath[0]) openVideo = videoPath;
      if (audio) {
         writeLiveDescriptor(audioPath, sizeof audioPath, audio->url, state.liveEdgeSq, playSq);
         if (audioPath[0]) openAudio = audioPath;
      }
   }
   return openPlayer(openVideo, openAudio);   // (Test 14) a live descriptor pairs with nothing
}

// ---- (V4.0.4 Test 2) TEE's HDMI mod: which videos play in its mode ----

static int hiresKept;   // autoplay goes on to the next video: the mode stays until that one is known (advanceAutoplay)

// the mode's rate shows every picture of such a video for one or two vertical blanks. Not a picture standing up (Shorts go
// by in seconds, and the TV would be black between any two)
static int hiresTakes(int width, int height, int fps)
{
   return state.hiresOffered && width >= height && isHiresFit(&state.hiresMode, fps);
}

// worker or UI thread: what is to play is known, the UI thread sees to the screen (updatePlay)
static void decideHires(int width, int height, int fps)
{
   state.hiresWanted = hiresTakes(width, height, fps);
   if (state.hiresOffered)
      logInfo("[hires] a video of %d x %d at %d fps %s %d x %d at %d mHz\n", width, height, fps,
              state.hiresWanted ? "plays in" : "is not for", state.hiresMode.width, state.hiresMode.height, state.hiresMode.milliHz);
   __sync_synchronize();
   state.hiresDue = 1;
}

static void worker(uint64_t arg)
{
   (void)arg;
   StreamInfo *info = malloc(sizeof *info);   // ~140 KB, too big for the stack
   const Extractor *extractor = findExtractor(requestedInput);
   // (V3.1.0 Test 3) a bench run (bench.h) plays from its own start, with its own quality cap, VP9 SPEs and lower stream
   BenchPlay bench;
   int benchRun = getBenchPlay(&bench);
   if (!info || !extractor) { fail(tr("unrecognised link or id")); goto done; }

   // resolve (stage stays STAGE_LOADING, set by initPlay's memset, until we adopt or fail)
   if (extractor->extract(requestedInput, info) != 0 || info->formatCount == 0) {
      // (V4.0.2) a video YouTube plays only to a signed-in adult says why it does not play
      if (state.leaving) goto done;
      if (info->ageGate == AGE_GATE_SIGN_IN)
         fail(tr("This video is age-restricted: sign in with an adult account to watch it."));
      else if (info->ageGate == AGE_GATE_REFUSED)
         fail(tr("YouTube does not unlock this age-restricted video for your account."));
      else if (info->ageGate == AGE_GATE_CHANNEL)
         fail(tr("This PS3 is signed in as a channel, and YouTube confirms the age only for a Google account. Sign out "
                 "under Account and sign in again choosing your Google account, not the channel - you can switch to "
                 "the channel under Account afterwards."));
      else if (info->ageGate == AGE_GATE_SCRIPT)
         fail(tr("The age-restricted video could not be unlocked: YouTube's player script did not work out."));
      else
         fail(tr("resolve failed"));
      goto done;
   }
   strCopy(state.title, sizeof state.title, info->title);
   strCopy(state.description, sizeof state.description, info->description);
   // the resolve keeps the first 2047 bytes of a description, so one that fills them was cut there (one of
   // exactly that length reads as cut too, which costs it no more than a "..."): renderDescription says so
   state.descriptionCut = (int)strlen(info->description) >= (int)sizeof info->description - 1;
   parseChapters(state.description, &state.chapters);
   for (int i = 0; i < info->captionCount; i++)   // keep only tracks the fonts can render (V3.0.3: the extractor does)
      if (isSubtitleLanguageShown(info->captions[i].languageCode))
         state.captionTracks[state.captionCount++] = info->captions[i];
   addTranslatedSubtitles(info);   // (V3.0.0, issue #4)
   pairVp9Streams(info);           // (Test 14) 1440p's 1080p stream, for the busy stretches
   if (benchRun && !bench.hybrid && state.vp9PairCount) {   // (V3.1.0 Test 3) a bench run's nohybrid
      logInfo("[bench] nohybrid: VP9 plays without the lower stream beside it\n");
      state.vp9PairCount = 0;
   }

   // which H.264 decoder this video may use: the TEE Decoder (TEE's own, on the SPEs) unless settings.txt says
   // video-decoder=sony or it failed earlier in this run; it also opens 1080p60, which cellVdec cannot keep up
   // with - live streams' too since V1.1 Test9. Process-wide, so every player this video builds (a reopen, an
   // audio-track switch) follows the same choice.
   setH264DecoderPolicy(getVideoDecoderSetting() == VIDEO_DECODER_SONY ? H264_POLICY_SONY : H264_POLICY_AUTO,
                        getTeeDecoderSpes());
   setVideoVp9Spes(benchRun ? bench.vp9Spes : getVp9Spes());   // (V3.1.0 Test 3) a bench run's spes=
   int teeUsable = isH264TeeUsable();
   // the best playable format, up to the viewer's quality cap (settings quality=, START > Quality)
   // (V3.0.0) a download (extractors/local.c) holds exactly the stream it was downloaded as - VP9 too, whatever
   // the quality cap says
   const StreamFormat *video = NULL;
   if (strncmp(requestedInput, LOCAL_INPUT_PREFIX, strlen(LOCAL_INPUT_PREFIX)) == 0) {
      for (int i = 0; i < info->formatCount && !video; i++) if (info->formats[i].hasVideo) video = &info->formats[i];
   } else {
      // (V3.1.1 Test 4) with Auto, not above what the network kept up with earlier in the session (netCapHeight)
      int cap = benchRun ? bench.qualityCap : getQualityCap();
      if (!benchRun && !cap && netCapHeight) {
         cap = netCapHeight;
         logInfo("[net] Auto starts at most at %dp: the connection was too slow for more earlier\n", cap);
      }
      video = pickVideoForPlayback(info, teeUsable, cap);   // (V3.1.0 Test 3)
      // (V4.0.4 Test 2) a big HDMI mode is ready and the video's frame rate fits it: Auto plays up to the mode's own size -
      // 2160p in 4K, 1440p in 1440p -, VP9 and all, which it leaves to the viewer on a 1080p screen
      state.hiresOffered = probeHires(&state.hiresMode);
      if (state.hiresOffered && !cap && video && !video->isLiveSegmented) {
         const StreamFormat *big = pickVideoForPlayback(info, teeUsable, state.hiresMode.height);
         if (big && hiresTakes(big->width, big->height, big->fps)) video = big;
      }
   }
   if (!video) { fail(tr("no playable mp4 video")); goto done; }
   if (!state.hiresOffered) state.hiresOffered = probeHires(&state.hiresMode);   // (a download)
   decideHires(video->width, video->height, video->fps);   // the UI thread changes over while the streams open

   // a live stream's segment line: the edge the resolve just saw (every format has the same numbers), the
   // segment length, and how far the rewind reaches when the streamer left it on. A stream that has ended plays
   // its recording from the start - or from where it was left, kept like a video's - and its edge stays put.
   long liveResumeSq = -1;
   if (video->isLiveSegmented) {
      state.liveEnded      = info->isPostLive;
      state.liveDvr        = info->liveDvr || state.liveEnded;
      state.liveSegmentSec = info->liveSegmentSec > 0 ? info->liveSegmentSec : LIVE_SEGMENT_SEC_DEFAULT;
      state.liveWindowSegs = (info->liveWindowSec > 0 ? info->liveWindowSec : LIVE_WINDOW_SEC_DEFAULT) / state.liveSegmentSec;
      state.liveFloorSq    = video->liveStartSq > 0 ? video->liveStartSq : 0;
      state.liveEdgeSq     = video->liveEdgeSq;
      state.liveEdgeUs     = sys_time_get_system_time();
      state.liveFirstSq    = state.liveEnded ? state.liveFloorSq : video->liveEdgeSq - LIVE_START_BEHIND;   // until the player says
      state.liveOpenedAtEdge = !state.liveEnded;
      state.liveLatencySec = state.liveEnded ? 0.0f : (float)((LIVE_START_BEHIND + 1) * state.liveSegmentSec);   // until its first picture
      if (state.liveEnded) {
         int resumeAt = benchRun ? bench.startSec : getWatchedPosition(requestedInput);   // (V3.1.0 Test 3)
         long sq = state.liveFloorSq + resumeAt / state.liveSegmentSec;
         if (resumeAt > 3 && sq < state.liveEdgeSq - 1) liveResumeSq = state.liveFirstSq = sq;
         logInfo("[yt] ended live stream: sq %ld..%ld, %d s segments, from sq %ld\n", state.liveFloorSq, state.liveEdgeSq,
                 state.liveSegmentSec, state.liveFirstSq);
      }
   }

   // the quality menu's choices: the video-only formats the player can play, the best first. On a live stream a
   // pick rebuilds the player at the segment playing (chooseQuality).
   {
      const StreamFormat *choices[MAX_QUALITY_CHOICES];
      int count = listPlayableVideos(info, teeUsable, choices, MAX_QUALITY_CHOICES);
      state.qualityCount = 0;
      state.qualityPick = -1;
      for (int i = 0; i < count; i++) {
         QualityChoice *choice = &state.qualities[state.qualityCount++];
         choice->itag = choices[i]->itag; choice->width = choices[i]->width;
         choice->height = choices[i]->height; choice->fps = choices[i]->fps; choice->isVp9 = choices[i]->isVp9;
         strCopy(choice->url, sizeof choice->url, choices[i]->url);
         if (choices[i] == video) state.qualityPick = i;
      }
   }
   // a muxed pick (itag 18) already carries audio; a video-only pick needs a separate audio track. (V3.0.0) VP9 takes
   // the Opus stream - decoded on the PPU, as every SPE is on the picture - and H.264 the AAC one; a download has the
   // one it was saved with.
   const StreamFormat *aacAudio = video->hasAudio ? NULL : pickBestAudio(info);
   const StreamFormat *opusAudio = video->hasAudio ? NULL : pickOpusAudio(info);
   const StreamFormat *audio = video->isVp9 && opusAudio ? opusAudio : aacAudio;
   if (strncmp(requestedInput, LOCAL_INPUT_PREFIX, strlen(LOCAL_INPUT_PREFIX)) == 0) {
      audio = NULL;
      for (int i = 0; i < info->formatCount && !audio; i++) if (info->formats[i].hasAudio && !info->formats[i].hasVideo) audio = &info->formats[i];
   }
   strCopy(state.aacUrl, sizeof state.aacUrl, aacAudio ? aacAudio->url : "");
   strCopy(state.opusUrl, sizeof state.opusUrl, opusAudio ? opusAudio->url : "");
   logInfo("[yt] play video itag %d %dx%d %s, audio itag %d\n", video->itag, video->width, video->height,
           video->hasAudio ? "muxed" : "video-only", audio ? audio->itag : (video->hasAudio ? video->itag : 0));

   state.vidItag = video->itag; state.vidW = video->width; state.vidH = video->height; state.vidFps = video->fps;
   state.audItag = audio ? audio->itag : (video->hasAudio ? video->itag : 0);
   state.isLive = video->isLiveSegmented;
   state.videoIsVp9 = video->isVp9;

   // several audio tracks: keep them for Square. Only behind a video-only stream - a muxed one (itag 18)
   // carries its own sound - and not live, whose rolling segment window a rebuild would have to rejoin.
   // (V3.0.1) the AAC stream or the Opus one: 1440p plays a track's Opus stream
   if (audio && !video->hasAudio && !state.isLive && info->audioTrackCount > 1) {
      int playing = -1;
      for (int i = 0; i < info->audioTrackCount; i++)
         if (strcmp(info->audioTracks[i].url, audio->url) == 0 ||
             (info->audioTracks[i].opusUrl[0] && strcmp(info->audioTracks[i].opusUrl, audio->url) == 0)) { playing = i; break; }
      if (playing >= 0) {
         memcpy(state.audioTracks, info->audioTracks, info->audioTrackCount * sizeof *info->audioTracks);
         strCopy(state.videoUrl, sizeof state.videoUrl, video->url);
         state.audioTrackPick = playing;
         state.audioTrackCount = info->audioTrackCount;
         logInfo("[yt] %d audio tracks, playing %s\n", state.audioTrackCount, state.audioTracks[playing].name);
      }
   }

   // the streams, kept: a video played to its end is reopened from them (reopenAt), not resolved again
   strCopy(state.videoUrl, sizeof state.videoUrl, video->url);
   strCopy(state.audioUrl, sizeof state.audioUrl, audio ? audio->url : "");

   // (V4.0.2) through YouTube's TV client: googlevideo answers the urls only once the ads YouTube put in front of
   // the video have had their time (403 before) - the line under the spinner counts the seconds down
   while (info->streamsFromUs && !state.leaving) {
      uint64_t now = sys_time_get_system_time();
      if (now >= info->streamsFromUs) break;
      state.adWaitLeft = (int)((info->streamsFromUs - now + 999999) / 1000000);
      sleepMs(100);
   }
   state.adWaitLeft = 0;
   if (state.leaving) goto done;

   // open the decoder: both streams ride the http module by range request. an audio open
   // failure inside the player just means silent playback. NULL if it can't be demuxed/decoded.
   state.pendingPlayer = createPlayerFor(video, audio, liveResumeSq);

   // (V3.0.0) 1440p VP9 the TEE VP9 building block did not open (memory, an SPE): the best H.264 instead
   if (!state.pendingPlayer && video->isVp9) {
      const StreamFormat *fallback = pickVideoForPlayback(info, teeUsable, 1080);
      if (fallback) {
         logWarn("[yt] TEE VP9 did not take itag %d: playing itag %d %dx%d instead\n", video->itag, fallback->itag,
                 fallback->width, fallback->height);
         video = fallback;
         audio = video->hasAudio ? NULL : aacAudio;   // H.264's sound
         state.videoIsVp9 = 0;
         state.vidItag = video->itag; state.vidW = video->width; state.vidH = video->height; state.vidFps = video->fps;
         state.audItag = audio ? audio->itag : (video->hasAudio ? video->itag : 0);
         strCopy(state.videoUrl, sizeof state.videoUrl, video->url);
         strCopy(state.audioUrl, sizeof state.audioUrl, audio ? audio->url : "");
         state.qualityPick = -1;
         for (int i = 0; i < state.qualityCount; i++) if (state.qualities[i].itag == video->itag) state.qualityPick = i;
         state.pendingPlayer = createPlayerFor(video, audio, liveResumeSq);
      }
   }

   // a format only the TEE Decoder keeps up with (1080p60) that ended up on cellVdec - the TEE Decoder did not
   // open, for want of memory or because of the stream's own SPS - plays what cellVdec can instead, as before
   // the TEE Decoder: 720p60 for a 60 fps video. cellVdec on 1080p60 manages about 35 fps (Test4, 2026-11-07).
   if (state.pendingPlayer && needsTeeDecoder(video) && !isVideoOnTeeDecoder(state.pendingPlayer)) {
      const StreamFormat *fallback = pickBestVideo(info);
      if (fallback && fallback != video) {
         logWarn("[yt] the TEE Decoder did not take itag %d: playing itag %d %dx%d on cellVdec\n", video->itag,
                 fallback->itag, fallback->width, fallback->height);
         destroyVideoPlayer(state.pendingPlayer);
         video = fallback;
         if (video->hasAudio) audio = NULL;   // a muxed pick carries its own sound
         state.videoIsVp9 = video->isVp9;
         state.vidItag = video->itag; state.vidW = video->width; state.vidH = video->height; state.vidFps = video->fps;
         state.audItag = audio ? audio->itag : (video->hasAudio ? video->itag : 0);
         strCopy(state.videoUrl, sizeof state.videoUrl, video->url);
         strCopy(state.audioUrl, sizeof state.audioUrl, audio ? audio->url : "");
         state.qualityPick = -1;
         for (int i = 0; i < state.qualityCount; i++) if (state.qualities[i].itag == video->itag) state.qualityPick = i;
         state.pendingPlayer = createPlayerFor(video, audio, liveResumeSq);
      }
   }
   if (!state.pendingPlayer) { fail(tr("couldn't open stream")); goto done; }

   // resume where we left off. seekVideoPlayer only posts the target; the decode thread does the
   // reconnect + fragment reload. drawPlay keeps the "Loading..." status up until the first frame is
   // presented, so that reload is covered rather than showing a black screen. storage returns 0 for a
   // typed url (never a history key), so this no-ops for anything but a bare videoId.
   // (V3.1.0 Test 3) a bench run starts where its job says, whatever was saved: its startSec, 0 = the start
   {
      int resumeAt = state.isLive ? 0 : benchRun ? bench.startSec : getWatchedPosition(requestedInput);
      float duration = getVideoDurationSeconds(state.pendingPlayer);
      if (benchRun ? resumeAt > 0 : (resumeAt > 3 && (duration <= 0 || resumeAt < duration - 10)))
         seekVideoPlayer(state.pendingPlayer, (float)resumeAt);
   }

done:
   free(info);
   __sync_synchronize();
   state.workerDone = 1;
   exitThread();
}

// a bare 11-char videoId (not a typed url) is what SponsorBlock and history key on; typed urls no-op.
static int isBareVideoId(const char *input)
{
   return input[0] && !strchr(input, '/') && !strchr(input, ':');
}

// fetch skip segments in parallel with resolve/open, so they cost no startup latency.
static void sponsorWorker(uint64_t arg)
{
   (void)arg;
   fetchSponsorSegments(requestedInput, &state.sb);
   __sync_synchronize();
   state.sbWorkerDone = 1;
   exitThread();
}

// asks /next for youtube's own chapter list; spawned only when the description parse found none.
static void chapterWorker(uint64_t arg)
{
   (void)arg;
   fetchChapters(requestedInput, &state.fetchedChapters);
   __sync_synchronize();
   state.chWorkerDone = 1;
   exitThread();
}

// ---- autoplay queue ----
//
// The whole entries are kept, not just the ids. Ids alone were cheaper (~8 kB against ~160 kB), but they
// left an autoplayed video with no title, channel or duration to record - so it could be marked watched but
// never entered in the history, and "Continue watching" could not list the one thing it exists for: the
// video you walked away from. 160 kB is nothing next to the category caches this app already holds.
// playQueueIndex is where the video now playing sits in that list.
static SearchResult playQueue[MAX_SEARCH_RESULTS];
static int  playQueueCount, playQueueIndex;

static void beginPlayback(const char *input)
{
   strCopy(requestedInput, sizeof requestedInput, input);
   pushScreen(&playScreen);
}

void playVideo(const char *input)
{
   playQueueCount = playQueueIndex = 0;   // a one-off play has nothing queued behind it
   beginPlayback(input);
}

void playVideoFromList(const SearchResults *results, int index)
{
   if (!results || index < 0 || index >= results->count) return;
   playQueueCount = 0;
   for (int i = 0; i < results->count && playQueueCount < MAX_SEARCH_RESULTS; i++)
      playQueue[playQueueCount++] = results->items[i];
   playQueueIndex = index;
   beginPlayback(results->items[index].videoId);
}

// A finished video hands over to the next entry by restarting the screen rather than reloading in place:
// the ordinary teardown already saves the resume position, joins four workers and destroys the player, and
// duplicating that as a second path is exactly how one of them ends up forgotten. 1 if it took over.
static int advanceAutoplay(void)
{
   if (!getAutoplay() || (state.isLive && !state.liveEnded)) return 0;   // an ended stream ends like a video
   if (playQueueIndex + 1 >= playQueueCount) return 0;

   const SearchResult *next = &playQueue[++playQueueIndex];
   markWatchedItem(next);   // the full entry, so History and "Continue watching" can list it later
   hiresKept = 1;           // (V4.0.4 Test 2) the TV's picture stays in the mode it is in until the next video is known
   popScreen();             // terminates this screen (saving the finished video's position)
   beginPlayback(next->videoId);   // ...and starts the next one; the queue lives outside the screen state
   return 1;
}

// the width a hint caption will have, without rendering it (the captions are Manrope, ui-hints.c)
static int measureHintCaption(const char *text)
{
   return (int)(measureFontText(uiGetFont(UI_HINT_WEIGHT), UI_HINT_SIZE, text) + 0.999f);
}

static int maxInt(int a, int b) { return a > b ? a : b; }

// The HUD's hint row (Bild 2's order, plus Back), and each overlay's own buttons for its heading. The
// captions that change with the state start as one of their forms; updateHintCaptions keeps them true.
static void initHints(void)
{
   uiInitHints(&hudHints);
   uiSetHintsFill(&hudHints, activeTheme->hintFillOnVideo);   // its chips lie on the video
   uiAddHint(&hudHints, GLYPH_CROSS,    tr("Pause"));         // HINT_CROSS: Play while paused, Replay once ended
   uiAddHint(&hudHints, GLYPH_L1,       "");              // HINT_L1, paired with
   uiAddHint(&hudHints, GLYPH_R1,       tr("Chapter"));       // HINT_R1
   uiAddHint(&hudHints, GLYPH_L2,       "");              // HINT_L2, paired with
   uiAddHint(&hudHints, GLYPH_R2,       tr("\xC2\xB1" "1 min"));   // HINT_R2: "±1 min"
   uiAddHint(&hudHints, GLYPH_SQUARE,   tr("Audio track"));   // HINT_SQUARE: Autoplay with a single track
   uiAddHint(&hudHints, GLYPH_TRIANGLE, tr("Subtitles"));     // HINT_TRIANGLE: Skip while the offer stands (on a
                                                          // live stream it shows only then)
   uiAddHint(&hudHints, GLYPH_START,    tr("Options"));       // HINT_START: the options menu (quality, chapters, autoplay)
   uiAddHint(&hudHints, GLYPH_SELECT,   tr("Description"));   // HINT_SELECT
   uiAddHint(&hudHints, GLYPH_CIRCLE,   tr("Back"));          // HINT_CIRCLE
   uiSetHintsGap(&hudHints, HINT_ROW_GAP);
   state.crossCaptionMaxW    = maxInt(measureHintCaption(tr("Pause")), maxInt(measureHintCaption(tr("Play")),
                                                                          measureHintCaption(tr("Replay"))));
   state.triangleCaptionMaxW = maxInt(measureHintCaption(tr("Subtitles")), measureHintCaption(tr("Skip")));

   // the overlays own the pad while they are up (handleDescriptionInput / handleChaptersInput)
   uiInitHints(&descriptionHints);
   uiAddHint(&descriptionHints, GLYPH_SELECT,    "");
   uiAddHint(&descriptionHints, GLYPH_CIRCLE,    tr("Close"));
   uiAddHint(&descriptionHints, GLYPH_DPAD_UP,   "");
   uiAddHint(&descriptionHints, GLYPH_DPAD_DOWN, tr("Scroll"));

   uiInitHints(&chapterHints);
   uiAddHint(&chapterHints, GLYPH_CROSS,     tr("Jump"));
   uiAddHint(&chapterHints, GLYPH_CIRCLE,    "");
   uiAddHint(&chapterHints, GLYPH_START,     tr("Close"));
   uiAddHint(&chapterHints, GLYPH_DPAD_UP,   "");
   uiAddHint(&chapterHints, GLYPH_DPAD_DOWN, tr("Move"));
   uiInitHints(&audioPickerHints);
   uiAddHint(&audioPickerHints, GLYPH_CROSS,     tr("Play"));
   uiAddHint(&audioPickerHints, GLYPH_CIRCLE,    tr("Close"));
   uiAddHint(&audioPickerHints, GLYPH_DPAD_UP,   "");
   uiAddHint(&audioPickerHints, GLYPH_DPAD_DOWN, tr("Move"));
   uiInitHints(&optionHints);
   uiAddHint(&optionHints, GLYPH_CROSS,     tr("Select"));
   uiAddHint(&optionHints, GLYPH_CIRCLE,    tr("Back"));
   uiAddHint(&optionHints, GLYPH_DPAD_UP,   "");
   uiAddHint(&optionHints, GLYPH_DPAD_DOWN, tr("Move"));
   uiInitHints(&styleHints);   // (V3.0.3)
   uiAddHint(&styleHints, GLYPH_DPAD_LEFT,  "");
   uiAddHint(&styleHints, GLYPH_DPAD_RIGHT, tr("Change"));
   uiAddHint(&styleHints, GLYPH_CIRCLE,     tr("Back"));
   uiAddHint(&styleHints, GLYPH_DPAD_UP,    "");
   uiAddHint(&styleHints, GLYPH_DPAD_DOWN,  tr("Move"));
}

// (V3.0.3) subtitleLabel and the style page's sample at the size the subtitle style sets, rasterised white:
// drawStyledSubtitle tints them to the text colour (and black for an edge). A new size makes them again; the cue
// comes back with the next frame's uiSetTextLabel.
static void makeSubtitleLabels(int force)
{
   int size = getSubtitleTextSize();
   if (!force && size == subtitleLabelSize) return;
   subtitleLabelSize = size;
   freeLabel(&subtitleLabel);
   uiInitTextLabel(&subtitleLabel, SUBTITLE_WEIGHT, 0, 0, SUBTITLE_MAX_W, size, 0xFFFFFFFFu, TEXT_WRAP, "");
   freeLabel(&stylePreviewLabel);
   uiInitLabel(&stylePreviewLabel, SUBTITLE_WEIGHT, 0, 0, AUTO, size, 0xFFFFFFFFu, TEXT_NOWRAP, STYLE_PREVIEW_TEXT);
}

// (V3.0.3) A cue into subtitleLabel's texture with its wrapped lines centred under each other. A Label lays wrapped
// lines out left-aligned and has no centred mode; the renderer has one (renderFontAligned), but reads markup, so
// every '{' and '[' of the cue is doubled - its escapes - and stays plain text. Cleaned and font-picked as
// uiSetTextLabel does (Manrope, or FONT_POP for a cue Manrope cannot draw), and rendered only when it changes;
// subtitleLabel keeps the font, size and the text it shows.
static void setSubtitleText(const char *text)
{
   char clean[LABEL_MAX_TEXT];
   uiCleanText(clean, sizeof clean, text ? text : "");
   if (strcmp(clean, subtitleLabel.text) == 0) return;
   strCopy(subtitleLabel.text, sizeof subtitleLabel.text, clean);
   subtitleLabel.font = uiPickFont(SUBTITLE_WEIGHT, clean);
   subtitleLabel.raw  = 1;
   char escaped[2 * LABEL_MAX_TEXT];
   int length = 0;
   for (const char *c = clean; *c && length < (int)sizeof escaped - 3; c++) {
      if (*c == '{' || *c == '[') escaped[length++] = *c;
      escaped[length++] = *c;
   }
   escaped[length] = 0;
   renderFontAligned(&subtitleLabel.tt, subtitleLabel.font, subtitleLabel.size, escaped, 0xFFFFFFFFu, SUBTITLE_MAX_W,
                     TEXT_WRAP, NULL, NULL, TEXT_ALIGN_CENTER);
}

// (V4.0.2) The failure reason into statusLabel's texture, wrapped at FAIL_TEXT_W with its lines centred - as a cue
// is (setSubtitleText): what an age-restricted video needs (which account to sign in with) takes two lines, and in
// Russian or Arabic more bytes than a Label holds. Called once: after a failure the screen shows nothing else.
static void showFailText(const char *text)
{
   static char clean[sizeof state.message], escaped[2 * sizeof state.message];
   uiCleanText(clean, sizeof clean, text);
   int length = 0;
   for (const char *c = clean; *c && length < (int)sizeof escaped - 3; c++) {
      if (*c == '{' || *c == '[') escaped[length++] = *c;
      escaped[length++] = *c;
   }
   escaped[length] = 0;
   strCopy(statusLabel.text, sizeof statusLabel.text, clean);   // its start: nothing compares it after a failure
   statusLabel.font = uiPickFont(STATUS_TEXT_WEIGHT, clean);
   statusLabel.raw  = 1;
   renderFontAligned(&statusLabel.tt, statusLabel.font, statusLabel.size, escaped, activeTheme->textPrimary, FAIL_TEXT_W,
                     TEXT_WRAP, NULL, NULL, TEXT_ALIGN_CENTER);
}

static void initPlay(void)
{
   memset(&state, 0, sizeof state);
   state.skipPrompt = state.skipPromptShown = -1;   // 0 is a real segment index; "none" has to be -1
   state.hudChapter = -1;
   state.chapterJump = -1;
   state.screenW = getGfxScreenWidth();
   state.screenH = getGfxScreenHeight();

   // fixed text - the app's own English and numbers - is Manrope
   uiInitLabel(&statusLabel, STATUS_TEXT_WEIGHT, 0, 0, 1400, STATUS_TEXT_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP_ELLIPSIS, "");
   for (int i = 0; i < STAT_LINES; i++)
      uiInitLabel(&statLabels[i], STATS_TEXT_WEIGHT, 0, 0, STATS_PANEL_W - 2 * STATS_PAD_X, STATS_TEXT_SIZE,
                  activeTheme->textPrimary, TEXT_NOWRAP, "");
   uiInitDigits(&timeDigits, TIME_TEXT_WEIGHT, TIME_TEXT_SIZE);
   uiInitDigits(&totalDigits, TOTAL_TEXT_WEIGHT, TIME_TEXT_SIZE);
   uiInitDigits(&skipDigits, SKIP_SUB_WEIGHT, SKIP_SUB_SIZE);
   uiInitLabel(&skipPromptLabel, SKIP_PROMPT_WEIGHT, 0, 0, AUTO, SKIP_PROMPT_TEXT, activeTheme->textPrimary, TEXT_NOWRAP, "");
   uiInitLabel(&skipSuffixLabel, SKIP_SUB_WEIGHT, 0, 0, AUTO, SKIP_SUB_SIZE, activeTheme->textSecondary, TEXT_NOWRAP,
               " \xC2\xB7 SponsorBlock");
   uiInitLabel(&metaDotLabel, META_VIEWS_WEIGHT, 0, 0, AUTO, META_SIZE, activeTheme->textSecondary, TEXT_NOWRAP, "\xC2\xB7");
   uiInitLabel(&qualityLabel, CHIP_TEXT_WEIGHT, 0, 0, AUTO, CHIP_TEXT_SIZE, activeTheme->textPrimary, TEXT_NOWRAP, "");
   uiInitLabel(&audioCountLabel, CHIP_TEXT_WEIGHT, 0, 0, AUTO, CHIP_TEXT_SIZE, activeTheme->accentText, TEXT_NOWRAP, "");
   uiInitLabel(&chapterInfoLabel, CHAPTER_INFO_WEIGHT, 0, 0, AUTO, ROW_A_SIZE, activeTheme->textSecondary, TEXT_NOWRAP, "");
   uiInitLabel(&liveLabel, UI_BADGE_WEIGHT, 0, 0, AUTO, UI_BADGE_SIZE, activeTheme->textPrimary, TEXT_NOWRAP, tr("LIVE"));
   uiInitLabel(&descriptionHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Description"));
   uiInitLabel(&chaptersHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Chapters"));
   uiInitLabel(&optionsHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Options"));
   uiInitLabel(&qualityHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Quality"));
   uiInitLabel(&styleHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Subtitle style"));
   for (int i = 0; i < SUBTITLE_STYLE_FIELDS; i++)
      uiInitLabel(&styleLabels[i], CHAPTER_TITLE_WEIGHT, 0, 0, OPTION_TEXT_MAX_W, CHAPTER_TEXT_SIZE,
                  activeTheme->textPrimary, TEXT_NOWRAP, "");
   uiInitLabel(&audioTracksHeading, PANEL_TITLE_WEIGHT, 0, 0, AUTO, PANEL_TITLE_SIZE, activeTheme->textPrimary,
               TEXT_NOWRAP, tr("Audio track"));
   uiInitLabel(&audioOnLabel, CHAPTER_TITLE_WEIGHT, 0, 0, AUTO, CHAPTER_TEXT_SIZE, activeTheme->textSecondary,
               TEXT_NOWRAP, tr("Playing"));
   for (int i = 0; i < OPTION_ROWS; i++)
      uiInitLabel(&optionLabels[i], CHAPTER_TITLE_WEIGHT, 0, 0, OPTION_TEXT_MAX_W, CHAPTER_TEXT_SIZE,
                  activeTheme->textPrimary, TEXT_NOWRAP, "");
   for (int i = 0; i < MAX_QUALITY_CHOICES + 1; i++)
      uiInitLabel(&qualityLabels[i], CHAPTER_TITLE_WEIGHT, 0, 0, OPTION_TEXT_MAX_W, CHAPTER_TEXT_SIZE,
                  activeTheme->textPrimary, TEXT_NOWRAP, "");
   state.qualityPick = -1;
   initHints();
   // text from YouTube - the title, the channel and views, track names (in the toasts and the chips), chapter
   // titles - is raw, and the whole of it is FONT_POP whenever Manrope lacks one of its characters
   // (uiSetTextLabel)
   uiInitTextLabel(&toastLabel, TOAST_TEXT_WEIGHT, 0, 0, TOAST_MAX_WIDTH, TOAST_TEXT_SIZE, activeTheme->textPrimary,
                   TEXT_NOWRAP_ELLIPSIS, "");
   uiInitTextLabel(&titleLabel, TITLE_WEIGHT, 0, 0, TITLE_MAX_W, TITLE_SIZE, activeTheme->textPrimary,
                   TEXT_NOWRAP_ELLIPSIS, "");
   uiInitTextLabel(&subsHudLabel, CHIP_TEXT_WEIGHT, 0, 0, SUBS_CHIP_MAX_W, CHIP_TEXT_SIZE, activeTheme->textPrimary,
                   TEXT_NOWRAP_ELLIPSIS, "");
   uiInitTextLabel(&audioNameLabel, CHIP_TEXT_WEIGHT, 0, 0, AUDIO_NAME_MAX_W, CHIP_TEXT_SIZE, activeTheme->accentText,
                   TEXT_NOWRAP_ELLIPSIS, "");
   uiInitTextLabel(&chapterNameLabel, CHAPTER_NAME_WEIGHT, 0, 0, CHAPTER_NAME_MAX_W, ROW_A_SIZE, activeTheme->textPrimary,
                   TEXT_NOWRAP_ELLIPSIS, "");
   // channel and views are known only for a video started from a list: the queue entry it came from
   {
      const SearchResult *entry = playQueueCount > 0 ? &playQueue[playQueueIndex] : NULL;
      uiInitTextLabel(&channelLabel, META_CHANNEL_WEIGHT, 0, 0, CHANNEL_MAX_W, META_SIZE, activeTheme->textPrimary,
                      TEXT_NOWRAP_ELLIPSIS, entry ? entry->author : "");
      char views[64];   // (V3.1.0) YouTube's "199K views" in the app's language
      localizeYouTubeText(entry ? entry->views : "", views, sizeof views);
      uiInitTextLabel(&viewsLabel, META_VIEWS_WEIGHT, 0, 0, VIEWS_MAX_W, META_SIZE, activeTheme->textSecondary,
                      TEXT_NOWRAP_ELLIPSIS, views);
   }
   for (int i = 0; i < MAX_CHAPTERS; i++)
      uiInitTextLabel(&chapterLabels[i], CHAPTER_TITLE_WEIGHT, 0, 0, CHAPTER_TITLE_MAX_W, CHAPTER_TEXT_SIZE,
                      activeTheme->textPrimary, TEXT_NOWRAP_ELLIPSIS, "");
   for (int i = 0; i < MAX_AUDIO_TRACKS; i++)
      uiInitTextLabel(&audioTrackLabels[i], CHAPTER_TITLE_WEIGHT, 0, 0, OPTION_TEXT_MAX_W, CHAPTER_TEXT_SIZE,
                      activeTheme->textPrimary, TEXT_NOWRAP_ELLIPSIS, "");
   makeSubtitleLabels(1);   // (V3.0.3) at the style's size, white: drawStyledSubtitle colours it
   state.subtitlePick = state.subtitleFetched = -1;   // default off (memset left them 0)

   initVolumeMeter(&volumeMeter, uiGetFont(VOLUME_NUMBER_WEIGHT), activeTheme->accent, volumeLevel);
   layoutVolumeMeter(&volumeMeter, state.screenW, state.screenH);

   state.threadActive = (spawnJoinableThread(&state.workerTid, worker, 0,
                         THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-play") == 0);
   if (!state.threadActive) fail(tr("couldn't start worker"));

   // fetch whenever ANY category is set to skip or to ask - an "ask" category needs the segments just as
   // much as an automatic one, and forgetting the second mask here would have made the new option silently
   // do nothing on a video whose other categories were all set to Keep. (V3.1.0 Test 3) Not in a bench run: a request
   // beside the stream's, and a skip, would change what it measures
   if (!isBenchPlay() && (getSkipCategories() | getAskCategories()) != 0 && isBareVideoId(requestedInput))
      state.sbThreadActive = (spawnJoinableThread(&state.sbWorkerTid, sponsorWorker, 0,
                              THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-sponsor") == 0);
}

static void showControls(void) { state.controlsShownUs = sys_time_get_system_time(); state.controlsHidden = 0; }

// O with the controls up: away with them, paused or not - O used to leave the video even then
static void hideControls(void) { state.controlsHidden = 1; state.controlsShownUs = 0; }

static void formatTime(char *buffer, int cap, int seconds)
{
   if (seconds < 0) seconds = 0;
   if (seconds >= 3600) snprintf(buffer, cap, "%d:%02d:%02d", seconds / 3600, (seconds % 3600) / 60, seconds % 60);
   else                 snprintf(buffer, cap, "%d:%02d", seconds / 60, seconds % 60);
}

static void showToast(const char *text)
{
   uiSetTextLabel(&toastLabel, TOAST_TEXT_WEIGHT, text);   // may carry a track name or a chapter title
   state.toastShownUs = sys_time_get_system_time();
   showControls();
}

// fetches the picked caption track in the background; updatePlay reaps it and respawns on a new pick.
// (V3.0.3) a translated track is then translated here as well: the worker publishes the cues once the part the
// video is at is in (updatePlay shows them from then on) and goes on with the rest until it is done or cancelled.
static void subtitleWorker(uint64_t arg)
{
   (void)arg;
   const CaptionTrack *track = &state.captionTracks[state.subtitleFetched];
   state.subtitleFetchRc = fetchSubtitles(track->url, state.subtitleTrack);   // a failure leaves count 0
   if (state.subtitleFetchRc == 0 && track->translated && state.subtitleTrack->count > 0 && !state.subtitleTranslation.cancel)
      state.subtitleFetchRc = translateSubtitles(state.subtitleTrack, track->languageCode, &state.subtitleTranslation);
   __sync_synchronize();
   state.subWorkerDone = 1;
   exitThread();
}

// triangle: cycle off -> track 1 -> ... -> off; the pick shows in the subtitle chip at the top right. the
// fetch itself is driven by updatePlay, so a mid-fetch switch just supersedes the old pick.
static void cycleSubtitles(void)
{
   // live captions use a rolling delivery our fetcher can't parse, so live streams count as none
   if (state.captionCount == 0 || state.isLive) { showToast(tr("No subtitles")); return; }
   state.subtitlePick = state.subtitlePick + 1 < state.captionCount ? state.subtitlePick + 1 : -1;

   setSubtitleText("");   // clear the old track's cue; the new one repopulates once fetched

   char hud[192];
   if (state.subtitlePick < 0) strCopy(hud, sizeof hud, tr("Subtitles off"));
   else snprintf(hud, sizeof hud, tr("Subtitles: %s"), state.captionTracks[state.subtitlePick].name);
   uiSetTextLabel(&subsHudLabel, CHIP_TEXT_WEIGHT, hud);
   showControls();
}

// build the player for the switchTarget audio track at switchStartSec. Runs on a worker thread because
// createVideoPlayerSplit blocks on network i/o; the old player is already gone (switchAudioTrack frees it
// before spawning this), so two sets of video frame buffers never have to fit at once.
static void switchWorker(uint64_t arg)
{
   (void)arg;
   VideoPlayer *player = openPlayer(state.videoUrl, trackAudioUrl(state.switchTarget, state.videoIsVp9));
   if (player && state.switchStartSec > 1.0f) seekVideoPlayer(player, state.switchStartSec);
   state.pendingPlayer = player;
   __sync_synchronize();
   state.workerDone = 1;
   exitThread();
}

static void startSwitchWorker(void)
{
   state.workerDone = 0;
   state.threadActive = (spawnJoinableThread(&state.workerTid, switchWorker, 0,
                         THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-audio") == 0);
   if (!state.threadActive) { state.switchPending = 0; fail(tr("couldn't switch audio track")); }
}

// A track from the list (Square), from where the video is now. The player cannot swap its audio stream in
// place, so this is mohasi's resolution switch (upstream, b263bf9) applied to audio: the current player is torn
// down, a worker builds the new one and seeks it to the same position, and the screen says "Loading..."
// meanwhile. updatePlay adopts it - or, when the track will not open, rebuilds the one we came from, so a bad
// track costs a second's reload rather than the video. (V3.0.1) Square used to step to the next track; with two
// dozen AI dubs that was two dozen reloads to get back, so it opens the list instead (openAudioPicker).
static void switchAudioTrack(int target)
{
   if (state.stage != STAGE_PLAYING || !state.player || state.threadActive) { showToast(tr("Busy - try again")); return; }
   if (target == state.audioTrackPick) { showControls(); return; }

   state.switchTarget = target;
   state.switchPending = 1;
   state.switchReverting = 0;
   state.switchWasPaused = viewerPaused();
   state.switchStartSec = state.seeking ? state.seekTarget : getVideoPositionSeconds(state.player);
   state.seeking = 0;   // the rebuilt player starts at the scrub target; there is nothing left to apply

   // save the position now, under termPlay's rule (a frame has played, not live): leaving during the
   // rebuild, or a rebuild that fails, would otherwise lose it - termPlay only saves with a player up
   if (state.firstFrameSeen && !state.isLive && !isBenchPlay()) setWatchedPosition(requestedInput, (int)state.switchStartSec);

   finishGfx();   // the RSX may still be sampling the current frame buffer
   destroyVideoPlayer(state.player);
   state.player = NULL;
   state.firstFrameSeen = 0;
   state.stage = STAGE_LOADING;
   startSwitchWorker();
}

// (V3.0.1) Square opens the list of the video's audio tracks - the original first, then its other languages and
// YouTube's AI dubs - on the one playing. The names rasterise once per video, on the first open.
static void openAudioPicker(void)
{
   if (!state.audioLabelsRendered) {
      int widest = 0;
      for (int i = 0; i < state.audioTrackCount; i++) {
         uiSetTextLabel(&audioTrackLabels[i], CHAPTER_TITLE_WEIGHT, state.audioTracks[i].name[0] ? state.audioTracks[i].name : tr("Audio"));
         if (audioTrackLabels[i].tt.tex.w > widest) widest = audioTrackLabels[i].tt.tex.w;
      }
      state.audioPanelWidth = widest + CHAPTER_TIME_GAP + audioOnLabel.tt.tex.w;
      state.audioLabelsRendered = 1;
   }
   state.audioPickerSelected = state.audioTrackPick;
   state.audioPickerVisible = 1;
}

// while the list is up it owns the pad: up/down move, X changes to the track, O or Square close it
static void handleAudioPickerInput(void)
{
   if (isPadButtonPressed(PAD_BTN_CIRCLE) || isPadButtonPressed(PAD_BTN_SQUARE)) { state.audioPickerVisible = 0; return; }
   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      state.audioPickerVisible = 0;
      switchAudioTrack(state.audioPickerSelected);
      return;
   }
   static ButtonRepeat navigateRepeat;
   if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_DOWN)))    state.audioPickerSelected++;
   else if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_UP))) state.audioPickerSelected--;
   if (state.audioPickerSelected < 0) state.audioPickerSelected = 0;
   if (state.audioPickerSelected >= state.audioTrackCount) state.audioPickerSelected = state.audioTrackCount - 1;
}

// Rebuilds the player from the streams it was opened with and starts it at reopenAtSec - the same rebuild an
// audio-track switch does, on whatever track is playing. Runs on a worker: createVideoPlayerSplit blocks on the
// network.
static void reopenWorker(uint64_t arg)
{
   (void)arg;
   const char *video = state.videoUrl;
   const char *audio = state.audioTrackCount > 1 ? trackAudioUrl(state.audioTrackPick, state.videoIsVp9)
                                                 : (state.audioUrl[0] ? state.audioUrl : NULL);
   if (state.isLive) {   // the descriptors with the segment to begin at (reopenLiveAt)
      video = state.liveVideoOpen;
      audio = state.liveAudioOpen[0] ? state.liveAudioOpen : NULL;
   }
   VideoPlayer *player = openPlayer(video, audio);
   if (player && state.reopenAtSec > 1.0f) seekVideoPlayer(player, state.reopenAtSec);
   state.pendingPlayer = player;
   __sync_synchronize();
   state.workerDone = 1;
   exitThread();
}

// A video that has played to its end has spent its streams: a seek on them only starves - "reader starved"
// every 3 s and the HUD frozen on 0:00, found in RPCS3 on X (Replay) at the end, after which O froze the app.
// So once the video has ended, Replay and every later seek rebuild the player instead, at the target, and the
// screen shows "Loading..." meanwhile, as for an audio switch.
static void reopenAt(float seconds)
{
   if (state.threadActive || !state.videoUrl[0]) return;   // a worker is still busy; or nothing to reopen from
   state.chapterJump = -1;   // (V3.0.2) a chapter jump sets it again after this (jumpChapter)
   state.reopenAtSec = seconds;
   state.reopenPending = 1;
   state.seeking = 0;   // the rebuilt player starts at the target; there is nothing left to apply

   logInfo("[yt] reopening at %d s: the RSX finishes first\n", (int)seconds);
   finishGfx();   // the RSX may still be sampling the current frame buffer
   logInfo("[yt] ... finished; the player goes\n");
   destroyVideoPlayer(state.player);
   logInfo("[yt] ... the player is gone\n");
   state.player = NULL;
   state.firstFrameSeen = 0;
   state.stage = STAGE_LOADING;
   state.workerDone = 0;
   state.threadActive = (spawnJoinableThread(&state.workerTid, reopenWorker, 0,
                         THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-reopen") == 0);
   if (!state.threadActive) { state.reopenPending = 0; fail(tr("couldn't reopen the video")); }
}

// ---- a live stream's segment line ----

// the newest segment now (fractional): the one the resolve saw, moved on one per segment length since - an ended
// stream's last one, which stays put
static double liveEdgeNow(void)
{
   if (state.liveEnded) return (double)state.liveEdgeSq;
   double elapsed = (double)(sys_time_get_system_time() - state.liveEdgeUs) / 1.0e6;
   return (double)state.liveEdgeSq + elapsed / state.liveSegmentSec;
}

// where the picture is (fractional): the segment its player began with, plus the stream time played since its
// first picture - exact nanoseconds, as a stream months on air has pts a float cannot step through
static double livePositionSq(void)
{
   if (!state.player || !state.liveAnchored) return (double)state.liveFirstSq;
   uint64_t pts = getVideoPositionNs(state.player);
   double played = pts > state.liveFirstPtsNs ? (double)(pts - state.liveFirstPtsNs) / 1.0e9 : 0.0;
   return (double)state.liveFirstSq + played / state.liveSegmentSec;
}

// the oldest segment a rewind goes to: 12 h back, a few segments inside as that end moves on, never before the
// stream's first
static double liveWindowStartSq(void)
{
   double start = liveEdgeNow() - state.liveWindowSegs + (state.liveEnded ? 0 : LIVE_WINDOW_MARGIN);
   return start > (double)state.liveFloorSq ? start : (double)state.liveFloorSq;
}

// the live timeline, in seconds: the window from its old end to live - the newest moment (the end of the newest
// segment) less the latency an open at the edge plays with (LIVE_START_BEHIND segments and its own start) - and
// the picture on it. Behind live = length - position.
static float liveTimelineLength(void)
{
   float length = (float)((liveEdgeNow() + 1.0 - liveWindowStartSq()) * state.liveSegmentSec) - state.liveLatencySec;
   return length > 0.0f ? length : 0.0f;
}
static float liveTimelinePosition(void) { return (float)((livePositionSq() - liveWindowStartSq()) * state.liveSegmentSec); }

// still live: within a few seconds (and half a segment) of where an open at the edge plays - a pause or a rewind
// of 5 s is not
static int isLiveBehindAtEdge(float behindSeconds)
{
   return behindSeconds <= LIVE_EDGE_SLACK_SEC + 0.5f * state.liveSegmentSec;
}

// a descriptor the resolve made ("dashseg|<firstSq>|<edgeSq>|[<playSq>|]<base>", or "dashvod|..." for an ended
// stream - video-source.c) with the edge now and the segment to begin at (-1 = the default: near the edge, or an
// ended stream's start); "" for an empty or unknown one
static void writeLiveDescriptor(char *out, int cap, const char *descriptor, long edgeSq, long playSq)
{
   out[0] = 0;
   if (strncmp(descriptor, "dashseg|", 8) != 0 && strncmp(descriptor, "dashvod|", 8) != 0) return;
   long firstSq = atol(descriptor + 8);
   const char *base = strchr(descriptor + 8, '|');   // before the edge
   if (base) base = strchr(base + 1, '|');           // before the segment to begin at, or the base
   if (!base) return;
   base++;
   if ((*base >= '0' && *base <= '9') || *base == '-') {   // an earlier start: replaced
      base = strchr(base, '|');
      if (!base) return;
      base++;
   }
   snprintf(out, cap, "%.7s|%ld|%ld|%ld|%s", descriptor, firstSq, edgeSq, playSq, base);   // its own kind
}

// rebuilds a live stream's player at a segment (-1, or one that close to the edge: at the edge) - a rewind, a
// quality switch, the way back to live - the same rebuild as reopenAt, "Loading..." meanwhile. 1 if it started.
static int reopenLiveAt(long playSq)
{
   if (state.threadActive) return 0;   // a worker is still busy
   long edge = (long)liveEdgeNow();
   if (state.liveEnded) {   // an ended stream: anywhere in its recording, never "at the edge"
      if (playSq < state.liveFloorSq) playSq = state.liveFloorSq;
      if (playSq > edge) playSq = edge;
   } else if (playSq > edge - LIVE_START_BEHIND) {
      playSq = -1;
   }
   writeLiveDescriptor(state.liveVideoOpen, sizeof state.liveVideoOpen, state.videoUrl, edge, playSq);
   writeLiveDescriptor(state.liveAudioOpen, sizeof state.liveAudioOpen, state.audioUrl, edge, playSq);
   if (!state.liveVideoOpen[0]) { showToast(tr("Couldn't rebuild the stream")); return 0; }
   logInfo("[yt] live: rebuilding at sq %ld (edge about %ld)%s\n", playSq < 0 ? edge - LIVE_START_BEHIND : playSq,
           edge, playSq < 0 ? ", live" : "");
   state.liveFirstSq = playSq < 0 ? edge - LIVE_START_BEHIND : playSq;   // until the new player says
   state.liveAnchored = 0;
   state.liveOpenedAtEdge = playSq < 0;   // an open at the edge measures the latency anew (drawPlay)
   reopenAt(0.0f);
   return 1;
}

// Every seek the viewer asks for goes through here. atOrAfter lands on the first keyframe at or after the target
// (forward steps, chapter starts), otherwise on the last one before it. After the end it is a reopen (above).
static void seekTo(float seconds, int atOrAfter)
{
   if (!state.player) return;
   state.chapterJump = -1;   // (V3.0.2) a chapter jump sets it again after this (jumpChapter)
   if (state.isLive) {   // no seek index: an ended stream is rebuilt at the segment (Replay at its end, too)
      if (state.liveEnded) reopenLiveAt((long)(liveWindowStartSq() + seconds / state.liveSegmentSec));
      return;
   }
   if (isVideoEnded(state.player)) { reopenAt(seconds); return; }
   if (atOrAfter) seekVideoPlayerPast(state.player, seconds);
   else           seekVideoPlayer(state.player, seconds);
}

// the timeline's length and where the picture is on it: the video's, or a live stream's window (see above)
static float timelineLength(void)   { return state.isLive ? liveTimelineLength() : getVideoDurationSeconds(state.player); }
static float timelinePosition(void) { return state.isLive ? liveTimelinePosition() : getVideoPositionSeconds(state.player); }

// accumulates a scrub target while left/right is held; the engine seek fires once input goes quiet
static void nudgeSeek(float deltaSeconds, uint64_t nowUs)
{
   if (!state.seeking) {
      state.seeking = 1;
      state.seekFrom = state.seekTarget = timelinePosition();
   }
   state.chapterJump = -1;   // (V3.0.2) L1/R1 after a scrub step from where it went
   state.seekTarget += deltaSeconds;
   float duration = timelineLength();
   if (state.seekTarget < 0.0f) state.seekTarget = 0.0f;
   if (duration > 0.0f && state.seekTarget > duration) state.seekTarget = duration;
   state.lastSeekInputUs = nowUs;
   showControls();
}

// the position the HUD shows and L1/R1 step from: the scrub target while scrubbing, so the time, the chapter row
// and the knob never disagree during left/right or L2/R2
static float hudPosition(void)
{
   return state.seeking ? state.seekTarget : timelinePosition();
}

// the chapter at a position: the last one starting at or before it
static int chapterAt(float position)
{
   int current = 0;
   for (int i = 0; i < state.chapters.count; i++)
      if (state.chapters.chapters[i].start <= position) current = i;
   return current;
}

// (V3.0.2) The chapter the playhead counts as in, and where in it, for L1/R1 and the HUD's chapter row. A chapter
// jump lands on a keyframe near the chapter's start, not on it - seconds before it on some videos, seconds after
// it on others (GitHub issue #6, the BD remote): landed before, the picture was still in the chapter before, and a
// second NEXT went to the start of the same chapter again; landed more than CHAPTER_REWIND_GRACE after, a second
// PREV only restarted the chapter it had gone to. So for CHAPTER_JUMP_HOLD_US after a jump, while the picture is
// in that chapter or before it, the position counts as the chapter's start plus the time since the jump - what
// the viewer pressed for. A later chapter, a scrub, a skip or any other seek (they clear chapterJump) is taken as
// it is.
static int chapterNow(float *position)
{
   int current = chapterAt(*position);
   uint64_t since = sys_time_get_system_time() - state.chapterJumpUs;
   if (state.chapterJump >= 0 && state.chapterJump < state.chapters.count && current <= state.chapterJump &&
       since < CHAPTER_JUMP_HOLD_US) {
      current = state.chapterJump;
      *position = state.chapters.chapters[current].start + (float)since / 1.0e6f;
   }
   return current;
}

// left/right scrub, cross toggles pause (restarts if the video ended). only once playing.
// L1/R1 step chapter to chapter without opening the picker. The jump is immediate (no scrub deferral), and a
// toast names the chapter it went to.
static void jumpChapter(int direction)
{
   if (state.chapters.count == 0) { showToast(tr("No chapters")); return; }

   float position = hudPosition();
   int current = chapterNow(&position);   // (V3.0.2) right after a jump: the chapter it went to

   int target = current + direction;
   // stepping back from the middle of a chapter restarts it rather than skipping to the previous one
   if (direction < 0 && position - state.chapters.chapters[current].start > CHAPTER_REWIND_GRACE) target = current;
   if (target < 0) target = 0;
   if (target >= state.chapters.count) target = state.chapters.count - 1;

   state.seeking = 0;   // a pending scrub must not overwrite the jump
   // on the first keyframe at or after the chapter's start: the one before it lies in the previous chapter, so
   // R1 used to land up to a few seconds early, with the previous chapter's name on screen
   seekTo(state.chapters.chapters[target].start, 1);
   state.chapterJump = target;
   state.chapterJumpUs = sys_time_get_system_time();
   showControls();

   char notice[96];
   snprintf(notice, sizeof notice, "%d/%d  %s", target + 1, state.chapters.count, state.chapters.chapters[target].title);
   showToast(notice);
}

// defined below with the rest of the sponsor handling; used here because Triangle is answered in this
// function while the offer panel is up
static void skipSegment(SponsorSegment *segment);

// A live stream: R1 goes back to live, from a rewind or a pause. With the streamer's rewind (DVR) on, left/right
// and L2/R2 scrub along its window as along a video's timeline, and once input goes quiet the player is rebuilt at
// the segment the target lies in - its start, up to a segment length (5 s, 2 s) before the target. A scrub up to
// the edge is the way back to live too. With the rewind off a press says so.
static void handleLiveInput(uint64_t nowUs)
{
   if (isPadButtonPressed(PAD_BTN_R1) && !state.liveEnded) {   // an ended stream has no live to go back to
      state.seeking = 0;
      if (isLiveBehindAtEdge(liveTimelineLength() - liveTimelinePosition())) showToast(tr("Live"));
      else if (reopenLiveAt(-1)) showToast(tr("Back to live"));
      return;
   }
   if (!state.liveDvr) {
      if (isPadButtonPressed(PAD_BTN_LEFT) || isPadButtonPressed(PAD_BTN_RIGHT) || isPadButtonPressed(PAD_BTN_L2) ||
          isPadButtonPressed(PAD_BTN_R2))
         showToast(tr("This live stream has its rewind turned off"));
      return;
   }

   static ButtonRepeat seekRepeat, fastSeekRepeat;
   if (isRepeatDue(&seekRepeat, getPadButtonState(PAD_BTN_RIGHT)))     nudgeSeek(+SEEK_STEP_SECONDS, nowUs);
   else if (isRepeatDue(&seekRepeat, getPadButtonState(PAD_BTN_LEFT))) nudgeSeek(-SEEK_STEP_SECONDS, nowUs);
   if      (isRepeatDue(&fastSeekRepeat, getPadButtonState(PAD_BTN_R2))) nudgeSeek(+FAST_SEEK_STEP_SECONDS, nowUs);
   else if (isRepeatDue(&fastSeekRepeat, getPadButtonState(PAD_BTN_L2))) nudgeSeek(-FAST_SEEK_STEP_SECONDS, nowUs);

   if (state.seeking && nowUs - state.lastSeekInputUs >= SEEK_APPLY_IDLE_US) {
      state.seeking = 0;
      long target = (long)(liveWindowStartSq() + state.seekTarget / state.liveSegmentSec);
      // forward up to live: back to live (when not there already); otherwise to the segment the target lies in,
      // unless that is the one playing. An ended stream only knows the latter.
      if (!state.liveEnded && state.seekTarget > state.seekFrom && isLiveBehindAtEdge(liveTimelineLength() - state.seekTarget)) {
         if (!isLiveBehindAtEdge(liveTimelineLength() - liveTimelinePosition())) reopenLiveAt(-1);
      } else if (target != (long)livePositionSq()) {
         reopenLiveAt(target);
      }
   }
}

static void handlePlaybackInput(void)
{
   uint64_t nowUs = sys_time_get_system_time();

   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      showControls();
      // Replay rebuilds the player (seekTo): there is no player left for the rest of this frame's input
      if (isVideoEnded(state.player)) { seekTo(0.0f, 0); return; }
      // (V3.1.1 Test 4) while the network catches up the player stands either way: X says what happens after
      if (state.netBuffering) state.netUserPaused = !state.netUserPaused;
      else setVideoPaused(state.player, !isVideoPaused(state.player));
   }

   // Triangle belongs to the skip offer while that panel is up (see findSkipOffer); subtitles get it back
   // the moment the segment is behind us. Suspending one rarely-used binding for a few seconds is the price
   // of a contextual button, and the panel says on screen what the button does right now.
   if (isPadButtonPressed(PAD_BTN_TRIANGLE)) {
      if (state.skipPrompt >= 0) { skipSegment(&state.sb.segments[state.skipPrompt]); state.skipPrompt = -1; }
      else                       cycleSubtitles();
   }

   // volume: the widget steps itself on up/down; apply + persist the new level (works on live streams too)
   if (handleVolumeMeterInput(&volumeMeter)) {
      volumeLevel = volumeMeter.level;
      setAudioPcmFeedVolume(feedVolume());
   }

   // a live stream has no seek index: a rewind rebuilds the player at a segment instead
   if (state.isLive) { handleLiveInput(nowUs); return; }

   if      (isPadButtonPressed(PAD_BTN_R1)) { jumpChapter(1);  return; }
   else if (isPadButtonPressed(PAD_BTN_L1)) { jumpChapter(-1); return; }

   static ButtonRepeat seekRepeat, fastSeekRepeat;
   if (isRepeatDue(&seekRepeat, getPadButtonState(PAD_BTN_RIGHT)))     nudgeSeek(+SEEK_STEP_SECONDS, nowUs);
   else if (isRepeatDue(&seekRepeat, getPadButtonState(PAD_BTN_LEFT))) nudgeSeek(-SEEK_STEP_SECONDS, nowUs);
   if      (isRepeatDue(&fastSeekRepeat, getPadButtonState(PAD_BTN_R2))) nudgeSeek(+FAST_SEEK_STEP_SECONDS, nowUs);
   else if (isRepeatDue(&fastSeekRepeat, getPadButtonState(PAD_BTN_L2))) nudgeSeek(-FAST_SEEK_STEP_SECONDS, nowUs);

   if (state.seeking && nowUs - state.lastSeekInputUs >= SEEK_APPLY_IDLE_US) {
      // A step forward lands on the first keyframe at or after the target, a step back on the one before it.
      // Rounding forward steps down as well left RIGHT (+5 s) stuck wherever a fragment ran longer than the
      // step: every press landed on the keyframe the playhead had just come from, some a second behind it
      // (seen on a 1080p30 video whose fragment ran from 174 s past 180 s). The DASH streams the player
      // normally gets honour this; a plain mp4 or mkv still lands at or before the target.
      seekTo(state.seekTarget, state.seekTarget > state.seekFrom);
      state.seeking = 0;
   }
}

// which categories are auto-skipped, straight from the settings screen - one bit per category, so "skip the
// intro but keep the outro" is a thing the user can actually say. (Every fetched segment is still marked on
// the seek bar whatever is switched on, so nothing is hidden, only jumped.)
static int shouldAutoSkipSponsor(SponsorCategory category)
{
   return getSponsorAction(category) == SPONSOR_ACTION_SKIP;
}

// Jump past a segment and say so - shared by the automatic skip and the manual one, so the two can never
// drift apart on the details that matter (the one-shot guard, and landing on a keyframe AFTER the segment).
static void skipSegment(SponsorSegment *segment)
{
   segment->skipped = 1;
   state.chapterJump = -1;   // (V3.0.2) L1/R1 after a skip step from where it went
   seekVideoPlayerPast(state.player, segment->end);
   char notice[160];
   snprintf(notice, sizeof notice, tr("Skipped %s"), getSponsorCategoryName(segment->category));
   showToast(notice);
}

// The offer for a category set to "Skip by choice": while the playhead is inside such a segment, a panel
// appears and Triangle takes it. Returns the segment index, or -1.
//
// Triangle normally cycles subtitles; while the panel is up that is suspended. Be honest about the cost:
// the panel stands for the WHOLE segment, which for a sponsor is commonly 30-90 seconds, not the couple of
// seconds a prompt suggests. It is still the least costly of the sixteen - every other button either moves
// the playhead, opens a panel, or is the PS button - and the panel names it on screen while it is borrowed.
static int findSkipOffer(void)
{
   if (!state.sbReady || !state.player) return -1;
   float pos = getVideoPositionSeconds(state.player);
   for (int i = 0; i < state.sb.count; i++) {
      const SponsorSegment *segment = &state.sb.segments[i];
      if (segment->skipped) continue;
      if (getSponsorAction(segment->category) != SPONSOR_ACTION_ASK) continue;
      if (pos >= segment->start && pos < segment->end - 0.2f) return i;
   }
   return -1;
}

// jump past the first not-yet-skipped sponsor segment the playhead has entered. one-shot per segment so a
// manual rewind into it doesn't fight the user.
static void autoSkipSponsor(void)
{
   float pos = getVideoPositionSeconds(state.player);
   for (int i = 0; i < state.sb.count; i++) {
      SponsorSegment *segment = &state.sb.segments[i];
      if (!shouldAutoSkipSponsor(segment->category)) continue;
      if (segment->skipped || pos < segment->start || pos >= segment->end - 0.2f) continue;
      skipSegment(segment);
      return;
   }
}

// The resolve keeps the first 2047 bytes of a description (StreamInfo), so one that filled them was cut there:
// inside a word, maybe inside a character - and a broken character would send the whole text to FONT_POP. Such
// a text ends on its last whole word instead (on a whole character where no space is near, as in a long link)
// and in "...", like any text that does not fit - on a line of its own where the cut fell at a line's start.
// text has room for the 4 bytes this may add.
static void endCutText(char *text)
{
   int end = (int)strlen(text);
   int word = end;
   while (word > 0 && end - word < DESCRIPTION_CUT_REACH && text[word - 1] != ' ' && text[word - 1] != '\n') word--;
   if (word > 0 && end - word < DESCRIPTION_CUT_REACH) {
      end = word;
   } else {
      while (end > 0 && ((unsigned char)text[end - 1] & 0xC0) == 0x80) end--;   // back over a character's tail
      if (end > 0 && (unsigned char)text[end - 1] >= 0xC0) end--;                // and its first byte
   }
   int lineBreak = 0;
   while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\n')) {
      if (text[end - 1] == '\n') lineBreak = 1;
      end--;
   }
   strCopy(text + end, 5, lineBreak ? "\n..." : "...");
}

// Rasterises the description into descriptionTexture. It is text from YouTube like a title, so it is cleaned the
// same way first (uiCleanText, which keeps its line breaks): what no font draws - emoji, and decoration such as
// the pointer triangle (U+25BA) before each line of a list of links - is left out and has no say in the font.
// Each such triangle used to leave a blank em at the start of its line and to send the whole description to
// FONT_POP. Then the whole text in Manrope, or the whole text in FONT_POP when Manrope lacks a character still
// in it (Japanese, say).
//
// The renderer refuses a text whose wrapped surface would pass its 16 MB scratch limit (font.c) and leaves
// the texture empty. At the panel's text width that is about 86 lines of Manrope at 24 px - fewer than
// FONT_POP fits at the same size, as Manrope's line pitch is taller. So a text Manrope cannot fit is first
// tried whole in FONT_POP, which shows everything a description showed before v1.0. Only a text too long
// for FONT_POP as well - which used to leave the overlay blank - loses its last quarter (back to a line
// break where there is one), ends in "...", and is tried again; a refused attempt costs only the layout pass.
static void renderDescription(void)
{
   static char text[sizeof state.description + 8];   // + room for the "\n..." a shortened text ends in
   text[0] = '\0';
   if (state.description[0]) {
      strCopy(text, (int)sizeof text, state.description);
      if (state.descriptionCut) endCutText(text);
      uiCleanText(text, (int)sizeof text, text);
   }
   if (!text[0]) strCopy(text, (int)sizeof text, tr("No description."));   // none, or nothing a font can draw
   int width = DESCRIPTION_TEXT_W;
   Font *font = uiPickFont(DESCRIPTION_TEXT_WEIGHT, text);

   for (int cuts = 0; ; ) {
      renderFontRaw(&descriptionTexture, font, DESCRIPTION_TEXT_SIZE, text, activeTheme->textPrimary, width, TEXT_WRAP);
      int length = (int)strlen(text);
      if (descriptionTexture.tex.w > 0) {
         if (cuts > 0) logInfo("[yt] description shortened to %d bytes to fit the text renderer\n", length);
         return;
      }
      if (font != uiGetFallbackFont()) {   // too tall in Manrope: the whole of it in FONT_POP before any cut
         logInfo("[yt] description too long for Manrope (%d bytes), trying FONT_POP\n", length);
         font = uiGetFallbackFont();
         continue;
      }
      if (cuts >= DESCRIPTION_MAX_CUTS || length <= 64) {   // not the length, then (out of VRAM?): give up
         logError("[yt] description did not render (%d bytes)\n", length);
         return;
      }
      int cut = length * 3 / 4;
      int lineBreak = cut;
      while (lineBreak > 0 && text[lineBreak] != '\n') lineBreak--;
      if (lineBreak > 0) cut = lineBreak;
      else while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80) cut--;   // never inside a character
      strCopy(text + cut, (int)sizeof text - cut, lineBreak > 0 ? "\n..." : "...");
      cuts++;
   }
}

// SELECT opens the description: rasterise the text once, off the draw path, as one tall wrapped
// texture the draw scrolls through. playback carries on untouched underneath.
static void openDescription(void)
{
   if (!state.descriptionRendered) {
      renderDescription();
      state.descriptionRendered = 1;
   }
   state.descriptionScroll = 0;
   state.descriptionVisible = 1;
}

// while the description is up it owns the pad: SELECT/circle close it, up/down scroll. playback
// input (seek, pause, back-out) is blocked underneath.
static void handleDescriptionInput(void)
{
   if (isPadButtonPressed(PAD_BTN_SELECT) || isPadButtonPressed(PAD_BTN_CIRCLE)) {
      state.descriptionVisible = 0;
      return;
   }

   static ButtonRepeat scrollRepeat;
   if (isRepeatDue(&scrollRepeat, getPadButtonState(PAD_BTN_DOWN)))    state.descriptionScroll += DESCRIPTION_SCROLL_STEP;
   else if (isRepeatDue(&scrollRepeat, getPadButtonState(PAD_BTN_UP))) state.descriptionScroll -= DESCRIPTION_SCROLL_STEP;

   int viewHeight = DESCRIPTION_VIEW_H;   // the panel's text window (drawDescription)
   int maxScroll = descriptionTexture.tex.h > viewHeight ? descriptionTexture.tex.h - viewHeight : 0;
   if (state.descriptionScroll > maxScroll) state.descriptionScroll = maxScroll;
   if (state.descriptionScroll < 0) state.descriptionScroll = 0;
}

// START opens the chapter picker: the row titles are rasterised once (off the draw path), the widest time
// and title size the two columns, and the selection starts on the chapter the playhead is in. The times are
// drawn in fixed-width digits (totalDigits), so they need no labels and line up as a column.
static void openChapters(void)
{
   // live streams can't seek, so a chapter jump has nowhere to go even if the description lists times
   if (state.chapters.count == 0 || state.isLive) { showToast(tr("No chapters")); return; }

   if (!state.chaptersRendered) {
      int widestTitle = 0;
      for (int i = 0; i < state.chapters.count; i++) {
         char timeText[16];
         formatTime(timeText, sizeof timeText, (int)state.chapters.chapters[i].start);
         int timeWidth = uiGetDigitsWidth(&totalDigits, timeText);
         uiSetTextLabel(&chapterLabels[i], CHAPTER_TITLE_WEIGHT, state.chapters.chapters[i].title);
         if (timeWidth > state.chapterTimeWidth) state.chapterTimeWidth = timeWidth;
         if (chapterLabels[i].tt.tex.w > widestTitle) widestTitle = chapterLabels[i].tt.tex.w;
      }
      state.chapterPanelWidth = state.chapterTimeWidth + CHAPTER_TIME_GAP + widestTitle;
      state.chaptersRendered = 1;
   }

   state.chapterSelected = chapterAt(getVideoPositionSeconds(state.player));
   state.chaptersVisible = 1;
}

// while the picker is up it owns the pad: up/down move the selection, cross jumps to the chapter
// (playback carries on paused or playing, only the position moves), circle/START close without
// jumping. playback input is blocked underneath.
static void handleChaptersInput(void)
{
   if (isPadButtonPressed(PAD_BTN_CIRCLE) || isPadButtonPressed(PAD_BTN_START)) { state.chaptersVisible = 0; return; }

   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      state.chaptersVisible = 0;
      state.seeking = 0;   // a pending scrub must not overwrite the jump
      seekTo(state.chapters.chapters[state.chapterSelected].start, 1);   // in the chapter, as L1/R1 (jumpChapter)
      state.chapterJump = state.chapterSelected;   // (V3.0.2) L1/R1 right after it step from there (jumpChapter)
      state.chapterJumpUs = sys_time_get_system_time();
      showControls();
      return;
   }

   static ButtonRepeat navigateRepeat;
   if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_DOWN)))    state.chapterSelected++;
   else if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_UP))) state.chapterSelected--;
   if (state.chapterSelected < 0) state.chapterSelected = 0;
   if (state.chapterSelected >= state.chapters.count) state.chapterSelected = state.chapters.count - 1;
}

// ---- the options menu (START with the controls up) ----
// Quality, Chapters and Autoplay on one page, like the gear in YouTube's own player; Quality opens a second page
// with the qualities this video offers that the player can play. X picks, O goes back a page or closes, START
// closes. Playback carries on underneath.

static void setQualityChip(void);   // the HUD's quality chip (below)
static int  controlsVisible(void);  // whether the HUD is up (below)

static void qualityName(char *out, int cap, int height, int fps)
{
   if (fps > 30) snprintf(out, cap, "%dp%d", height, fps);
   else          snprintf(out, cap, "%dp", height);
}

// (V3.0.0) the row Auto plays: the best quality that is not VP9 - 1440p VP9 plays only when picked (no sound with
// all 6 SPEs on the picture)
// (V4.0.4 Test 2) in a big HDMI mode: the best up to the mode's size, VP9 too (the worker's rule)
static int autoQualityIndex(void)
{
   for (int i = 0; i < state.qualityCount; i++) {
      const QualityChoice *q = &state.qualities[i];
      if (!q->isVp9 || (!state.isLive && q->height <= state.hiresMode.height && hiresTakes(q->width, q->height, q->fps))) return i;
   }
   return 0;
}

static void setOptionLabels(void)
{
   char text[192], name[24], value[96];
   if (state.qualityCount == 0) strCopy(text, sizeof text, tr("Quality: no other"));
   else {
      qualityName(name, sizeof name, state.vidH, state.vidFps);
      if (getQualityCap()) strCopy(value, sizeof value, name);
      else snprintf(value, sizeof value, tr("Auto - %s"), name);
      snprintf(text, sizeof text, tr("Quality: %s"), value);
   }
   setLabelText(&optionLabels[OPTION_QUALITY], text);
   setLabelText(&optionLabels[OPTION_CHAPTERS], state.chapters.count && !state.isLive ? tr("Chapters") : tr("Chapters: none"));
   setLabelText(&optionLabels[OPTION_AUTOPLAY], getAutoplay() ? tr("Autoplay: On") : tr("Autoplay: Off"));
   setLabelText(&optionLabels[OPTION_SUBTITLES], tr("Subtitle style"));
}

// (V3.0.3) the subtitle style page's rows, each with the value in use
static void setStyleLabels(void)
{
   static const char *ROW_NAMES[SUBTITLE_STYLE_FIELDS] = { N_("Text color"), N_("Background"), N_("Background opacity"),
                                                           N_("Text edge"), N_("Size") };
   char text[192];
   for (int field = 0; field < SUBTITLE_STYLE_FIELDS; field++) {
      snprintf(text, sizeof text, "%s: %s", tr(ROW_NAMES[field]),
               getSubtitleStyleChoiceName((SubtitleStyleField)field, getSubtitleStyleChoice((SubtitleStyleField)field)));
      setLabelText(&styleLabels[field], text);
   }
}

// row 0 is Auto (the best that plays, no cap), then one row per quality; the one in use says so
static void setQualityLabels(void)
{
   char text[192], name[24], codec[64];
   int autoIndex = autoQualityIndex();
   qualityName(name, sizeof name, state.qualities[autoIndex].height, state.qualities[autoIndex].fps);
   snprintf(text, sizeof text, tr("Auto (%s)"), name);
   if (!getQualityCap()) { size_t n = strlen(text); snprintf(text + n, sizeof text - n, "  - %s", tr("in use")); }
   setLabelText(&qualityLabels[0], text);
   for (int i = 0; i < state.qualityCount; i++) {
      qualityName(name, sizeof name, state.qualities[i].height, state.qualities[i].fps);
      codec[0] = 0;
      if (state.qualities[i].isVp9) {
         if (state.opusUrl[0] || getVp9Spes() != 6) strCopy(codec, sizeof codec, " VP9");
         else snprintf(codec, sizeof codec, " VP9 (%s)", tr("no sound"));
      }
      snprintf(text, sizeof text, "%s%s", name, codec);
      if (getQualityCap() && i == state.qualityPick) { size_t n = strlen(text); snprintf(text + n, sizeof text - n, "  - %s", tr("in use")); }
      setLabelText(&qualityLabels[i + 1], text);
   }
}

// quality `index` (state.qualities) as the stream to build the player on: its url, the sound that goes with it (Opus
// for VP9, on the PPU; AAC for H.264), the chip
static void setPlayingQuality(int index)
{
   const QualityChoice *quality = &state.qualities[index];
   strCopy(state.videoUrl, sizeof state.videoUrl, quality->url);
   if (state.audioTrackCount > 1)   // (V3.0.1) the track playing, in the codec that goes with the new picture
      strCopy(state.audioUrl, sizeof state.audioUrl, trackAudioUrl(state.audioTrackPick, quality->isVp9));
   else if (state.aacUrl[0] || state.opusUrl[0])
      strCopy(state.audioUrl, sizeof state.audioUrl, quality->isVp9 && state.opusUrl[0] ? state.opusUrl : state.aacUrl);
   state.videoIsVp9 = quality->isVp9;
   state.vidItag = quality->itag; state.vidW = quality->width; state.vidH = quality->height; state.vidFps = quality->fps;
   state.qualityPick = index;
   decideHires(quality->width, quality->height, quality->fps);   // (V4.0.4 Test 2) 60 -> 30 fps may fit a mode, or no more
   setQualityChip();
}

// (V3.0.4) TEE VP9 stopped and the player could not go on in 1080p VP9 by itself (video-player.c: a 1440p key frame
// too big for it goes in 1080p before it is fed, a stop in 1440p all the same opens it anew in 1080p): a stop in 1080p,
// a 1440p stream without the 1080p one beside it, or one stop too many. Then the player is built anew at the
// picture's position in the best quality that is not VP9 - 1080p60 on the TEE Decoder - for the rest of the video.
// No word on screen (TEE: R3's panel says what plays); the quality saved for the next videos stays as it is.
static void fallBackFromVp9(void)
{
   noteBenchVp9Fallback();   // (V3.1.0 Test 3) a bench run ends here, as "fallback"; nothing otherwise
   int index = -1;
   for (int i = 0; i < state.qualityCount && index < 0; i++) if (!state.qualities[i].isVp9) index = i;   // best first
   float at = getVideoPositionSeconds(state.player);
   if (index < 0) {
      logError("[yt] TEE VP9 stopped at %d s and the video has no quality besides VP9\n", (int)at);
      state.videoIsVp9 = 0;   // looked at once
      return;
   }
   const QualityChoice *quality = &state.qualities[index];
   logWarn("[yt] TEE VP9 stopped at %d s: going on in itag %d %dx%d %dfps\n", (int)at, quality->itag, quality->width,
           quality->height, quality->fps);
   setPlayingQuality(index);
   reopenAt(at);
}

// a quality from the list (choice -1 = Auto): saved as the cap for the videos after this one too, and the player
// rebuilt on it at the position - the way an audio-track switch does, "Loading..." meanwhile
static void chooseQuality(int choice)
{
   if (state.qualityCount == 0) return;
   int index = choice < 0 ? autoQualityIndex() : choice;   // Auto plays the best one that is not VP9 (sorted best first)
   setQualityCap(choice < 0 ? 0 : state.qualities[index].height);
   if (choice < 0) netCapHeight = 0;   // (V3.1.1 Test 4) Auto picked again: from the top, the network decides anew
   if (index == state.qualityPick) { showControls(); return; }
   if (state.threadActive || !state.player || state.stage != STAGE_PLAYING) { showToast(tr("Busy - try again")); return; }

   const QualityChoice *quality = &state.qualities[index];
   // a live stream rebuilds at the segment playing (or the one a scrub was on) - at live, at the edge again - the
   // others at the position
   long liveAt = 0;
   if (state.isLive) {
      float position = state.seeking ? state.seekTarget : liveTimelinePosition();
      liveAt = !state.liveEnded && isLiveBehindAtEdge(liveTimelineLength() - position) ? -1
             : (long)(liveWindowStartSq() + position / state.liveSegmentSec);
   }
   float at = state.seeking ? state.seekTarget : getVideoPositionSeconds(state.player);
   if (state.firstFrameSeen && !state.isLive && !isBenchPlay()) setWatchedPosition(requestedInput, (int)at);
   setPlayingQuality(index);   // (V3.0.0) with the sound that goes with it: Opus for VP9 (on the PPU), AAC for H.264
   if (state.isLive) {
      state.seeking = 0;
      logInfo("[yt] quality: itag %d %dx%d %dfps, live from sq %ld\n", quality->itag, quality->width, quality->height,
              quality->fps, liveAt);
      reopenLiveAt(liveAt);
      return;
   }
   logInfo("[yt] quality: itag %d %dx%d %dfps from %ds\n", quality->itag, quality->width, quality->height, quality->fps, (int)at);
   reopenAt(at);
}

static void openOptions(void)
{
   setOptionLabels();
   state.optionsLevel = 0;
   state.optionsSelected = OPTION_QUALITY;
   state.optionsVisible = 1;
}

static void handleOptionsInput(void)
{
   // (V3.0.3) the subtitle style is saved when its page is left, not at every press
   if (isPadButtonPressed(PAD_BTN_START)) {
      if (state.optionsLevel == 2) saveSubtitleStyle();
      state.optionsVisible = 0;
      return;
   }
   if (isPadButtonPressed(PAD_BTN_CIRCLE)) {
      if (state.optionsLevel == 1) { state.optionsLevel = 0; state.optionsSelected = OPTION_QUALITY; }
      else if (state.optionsLevel == 2) { saveSubtitleStyle(); state.optionsLevel = 0; state.optionsSelected = OPTION_SUBTITLES; }
      else state.optionsVisible = 0;
      return;
   }

   int rows = state.optionsLevel == 0 ? OPTION_ROWS : state.optionsLevel == 1 ? state.qualityCount + 1 : SUBTITLE_STYLE_FIELDS;
   if (state.optionsLevel == 2) {   // (V3.0.3) RIGHT and X step a row's value on, LEFT back; the preview follows
      int step = (isPadButtonPressed(PAD_BTN_RIGHT) || isPadButtonPressed(PAD_BTN_CROSS)) ? 1
               : isPadButtonPressed(PAD_BTN_LEFT) ? -1 : 0;
      if (step) {
         SubtitleStyleField field = (SubtitleStyleField)state.optionsSelected;
         int count = getSubtitleStyleChoiceCount(field);
         setSubtitleStyleChoice(field, (getSubtitleStyleChoice(field) + step + count) % count);
         if (field == SUBTITLE_STYLE_SIZE) makeSubtitleLabels(0);
         setStyleLabels();
         return;
      }
   }
   if (isPadButtonPressed(PAD_BTN_CROSS)) {
      if (state.optionsLevel == 1) {
         state.optionsVisible = 0;
         chooseQuality(state.optionsSelected - 1);   // row 0 is Auto
      } else if (state.optionsSelected == OPTION_QUALITY) {
         if (state.qualityCount == 0) { showToast(tr("No other quality")); return; }
         setQualityLabels();
         state.optionsLevel = 1;
         state.optionsSelected = getQualityCap() && state.qualityPick >= 0 ? state.qualityPick + 1 : 0;
      } else if (state.optionsSelected == OPTION_CHAPTERS) {
         state.optionsVisible = 0;
         openChapters();
      } else if (state.optionsSelected == OPTION_SUBTITLES) {   // (V3.0.3)
         setStyleLabels();
         state.optionsLevel = 2;
         state.optionsSelected = 0;
      } else {
         setAutoplay(!getAutoplay());
         setOptionLabels();
      }
      return;
   }

   static ButtonRepeat navigateRepeat;
   if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_DOWN)))    state.optionsSelected++;
   else if (isRepeatDue(&navigateRepeat, getPadButtonState(PAD_BTN_UP))) state.optionsSelected--;
   if (state.optionsSelected < 0) state.optionsSelected = 0;
   if (state.optionsSelected >= rows) state.optionsSelected = rows - 1;
}

// ---- the HUD's text and layout (Bild 2) ----
// Labels are set here, in the update, and only rasterise when what they say changes; the draw only places
// them. Nothing here reads the pad.

// whole seconds still to go, rounded up: a countdown showing 0:00 while there is time left would read wrong
static int secondsUp(float seconds)
{
   if (seconds <= 0.0f) return 0;
   int whole = (int)seconds;
   return (float)whole < seconds ? whole + 1 : whole;
}

// the quality chip: the picked stream's short side, as YouTube names it ("1080p"; a portrait video by its
// width), with the frame rate above 30. Known once the worker picked a format; no chip without a height.
static void setQualityChip(void)
{
   int shortSide = (state.vidW > 0 && state.vidW < state.vidH) ? state.vidW : state.vidH;
   char text[16] = "";
   if (shortSide > 0) {
      if (state.vidFps > 30) snprintf(text, sizeof text, "%dp%d", shortSide, state.vidFps);
      else                   snprintf(text, sizeof text, "%dp", shortSide);
   }
   setLabelText(&qualityLabel, text);
}

// the audio chip, only on a video with several tracks: the track playing and its place in the list. The
// name is cut with "..." on its own label, so " · n/m" is never what gets cut.
static void setAudioChip(void)
{
   if (state.audioTrackCount <= 1) {
      uiSetTextLabel(&audioNameLabel, CHIP_TEXT_WEIGHT, "");
      setLabelText(&audioCountLabel, "");
      return;
   }
   const char *name = state.audioTracks[state.audioTrackPick].name;
   char count[24];
   if (name[0]) snprintf(count, sizeof count, " \xC2\xB7 %d/%d", state.audioTrackPick + 1, state.audioTrackCount);
   else         snprintf(count, sizeof count, "%d/%d", state.audioTrackPick + 1, state.audioTrackCount);
   uiSetTextLabel(&audioNameLabel, CHIP_TEXT_WEIGHT, name);
   setLabelText(&audioCountLabel, count);
}

// row A's chapter block: the chapter the playhead (or the scrub target) is in, and "· Chapter n of m" - by the
// position the time, the knob and L1/R1 go by (hudPosition), so the row names the chapter L1/R1 step from. A
// chapter jump lands on the keyframe at or before the chapter's start; until the playhead reaches that start the
// row names the chapter the jump went to (V3.0.2, chapterNow), as L1/R1 then step from it. Re-set only when the
// chapter or the list changes - a scrub across chapters re-renders once per chapter.
static void updateChapterRow(void)
{
   int count = state.isLive ? 0 : state.chapters.count;   // live never shows chapters (openChapters refuses)
   float position = hudPosition();
   int current = count > 0 ? chapterNow(&position) : -1;
   if (current == state.hudChapter && count == state.hudChapterCount) return;
   state.hudChapter = current;
   state.hudChapterCount = count;
   if (current < 0) return;
   char info[128], words[112];
   snprintf(words, sizeof words, tr("Chapter %d of %d"), current + 1, count);
   snprintf(info, sizeof info, " \xC2\xB7 %s", words);
   uiSetTextLabel(&chapterNameLabel, CHAPTER_NAME_WEIGHT, state.chapters.chapters[current].title);
   setLabelText(&chapterInfoLabel, info);
}

// The legend: every category among the fetched segments (all of them are marked on the timeline, whatever
// each is set to), in the order their colours first come along the timeline. Built once, when the
// segments arrive.
static void buildLegend(void)
{
   float firstStart[SPONSOR_CATEGORY_COUNT];
   int   seen[SPONSOR_CATEGORY_COUNT];
   for (int category = 0; category < SPONSOR_CATEGORY_COUNT; category++) { firstStart[category] = 0.0f; seen[category] = 0; }
   for (int i = 0; i < state.sb.count; i++) {
      const SponsorSegment *segment = &state.sb.segments[i];
      int category = (int)segment->category;
      if (category < 0 || category >= SPONSOR_CATEGORY_COUNT) continue;
      if (!seen[category] || segment->start < firstStart[category]) firstStart[category] = segment->start;
      seen[category] = 1;
   }

   state.legendCount = 0;
   for (int category = 0; category < SPONSOR_CATEGORY_COUNT; category++) {
      if (!seen[category]) continue;
      int at = state.legendCount++;
      while (at > 0 && firstStart[state.legendCategories[at - 1]] > firstStart[category]) {
         state.legendCategories[at] = state.legendCategories[at - 1];
         at--;
      }
      state.legendCategories[at] = (SponsorCategory)category;
   }

   state.legendWidth = 0;
   for (int i = 0; i < state.legendCount; i++) {
      uiInitLabel(&legendLabels[i], LEGEND_WEIGHT, 0, 0, AUTO, LEGEND_SIZE, activeTheme->textTertiary, TEXT_NOWRAP,
                  getSponsorCategoryName(state.legendCategories[i]));
      state.legendWidth += (i > 0 ? LEGEND_ITEM_GAP : 0) + LEGEND_DOT + LEGEND_DOT_GAP + legendLabels[i].tt.tex.w;
   }
   state.legendBuilt = 1;
}

// The hint row's width with the captions that change with the state at their widest ("Replay", "Subtitles"),
// and with Triangle counted even while a live stream hides it (a skip offer brings it back), so a pause or an
// offer never moves the legend between rows.
static int hintRowReserve(void)
{
   int triangleShown = !hudHints.hints[HINT_TRIANGLE].hidden;
   uiSetHintShown(&hudHints, HINT_TRIANGLE, 1);
   int width = uiGetHintsWidth(&hudHints);
   uiSetHintShown(&hudHints, HINT_TRIANGLE, triangleShown);
   width += state.crossCaptionMaxW - hudHints.hints[HINT_CROSS].caption.tt.tex.w;
   width += state.triangleCaptionMaxW - hudHints.hints[HINT_TRIANGLE].caption.tt.tex.w;
   return width;
}

// what row A's right end takes: the LIVE badge (behind live: after "-h:mm:ss" at its widest), or the time at its
// widest - the position as long as the duration
static int timeReserve(void)
{
   if (state.isLive && !state.liveEnded)
      return uiGetBadgeWidth(&liveLabel) + LIVE_BEHIND_GAP + uiGetDigitsWidth(&timeDigits, "-00:00:00");
   char duration[16], total[24];
   formatTime(duration, sizeof duration, (int)(timelineLength() + 0.5f));
   snprintf(total, sizeof total, " / %s", duration);
   return uiGetDigitsWidth(&timeDigits, duration) + uiGetDigitsWidth(&totalDigits, total);
}

// what row A's chapter block can take for this chapter list: its longest name (as far as the label lets it
// run) and "· Chapter m of m". Measured without rendering, once per chapter list.
static int chapterBlockReserve(void)
{
   if (state.isLive || state.chapters.count == 0) return 0;
   if (state.chapterReserveFor != state.chapters.count) {
      int widest = 0;
      for (int i = 0; i < state.chapters.count; i++) {
         // as chapterNameLabel shows it: cleaned (uiCleanText), which may take an emoji out and the title back
         // to Manrope with it
         char title[CHAPTER_TITLE_MAX];
         uiCleanText(title, (int)sizeof title, state.chapters.chapters[i].title);
         int width = (int)(measureFontText(uiPickFont(CHAPTER_NAME_WEIGHT, title), ROW_A_SIZE, title) + 0.999f);
         if (width > widest) widest = width;
      }
      if (widest > CHAPTER_NAME_MAX_W) widest = CHAPTER_NAME_MAX_W;
      char info[128], words[112];
      snprintf(words, sizeof words, tr("Chapter %d of %d"), state.chapters.count, state.chapters.count);
      snprintf(info, sizeof info, " \xC2\xB7 %s", words);
      state.chapterReserveW = widest + (int)(measureFontText(uiGetFont(CHAPTER_INFO_WEIGHT), ROW_A_SIZE, info) + 0.999f);
      state.chapterReserveFor = state.chapters.count;
   }
   return state.chapterReserveW;
}

// Fits the hint row into the safe width (Bild 2's gap first, closer only if the console's glyphs need it -
// RPCS3's are wider than the PS3's), then finds the legend a place: at the row's right end as in Bild 2; else
// on row A between the chapter block and the time; else on a line of its own above row A. Integer work
// only, so it runs every frame; it settles once the segments and chapters are in.
static void layoutLegend(void)
{
   int gap = HINT_ROW_GAP;
   uiSetHintsGap(&hudHints, gap);
   while (hintRowReserve() > HUD_W && gap > HINT_ROW_MIN_GAP) {
      gap -= 2;
      uiSetHintsGap(&hudHints, gap);
   }

   if (state.legendCount == 0) { state.legendPlace = LEGEND_NONE; return; }
   if (hintRowReserve() + LEGEND_GAP + state.legendWidth <= HUD_W) { state.legendPlace = LEGEND_IN_HINT_ROW; return; }
   int chapterW = chapterBlockReserve();
   if (chapterW + (chapterW > 0 ? ROW_A_GAP : 0) + state.legendWidth + ROW_A_GAP + timeReserve() <= HUD_W)
      state.legendPlace = LEGEND_IN_ROW_A;
   else
      state.legendPlace = LEGEND_OWN_LINE;
}

// The captions follow the state the input reads in the same update: Cross by pause and end, Square by the
// number of audio tracks, Triangle by the skip offer. On a live stream R1 goes back to live and L1 does nothing;
// L2/R2 rewind only where the streamer left the rewind on; Triangle can only answer "No subtitles" (live counts
// as having none), so it stays only as Skip, while an offer stands, the one thing it does there.
static void updateHintCaptions(void)
{
   const char *cross = isVideoEnded(state.player) ? tr("Replay") : viewerPaused() ? tr("Play") : tr("Pause");
   uiSetHintCaption(&hudHints, HINT_CROSS, cross);
   uiSetHintCaption(&hudHints, HINT_SQUARE, tr("Audio track"));
   uiSetHintShown(&hudHints, HINT_SQUARE, state.audioTrackCount > 1);   // autoplay is in the options menu now
   uiSetHintCaption(&hudHints, HINT_CIRCLE, tr("Hide"));                   // with the controls up, O puts them away
   uiSetHintCaption(&hudHints, HINT_TRIANGLE, state.skipPrompt >= 0 ? tr("Skip") : tr("Subtitles"));
   uiSetHintCaption(&hudHints, HINT_R1, state.isLive ? tr("Live") : tr("Chapter"));
   int scrubbable = !state.isLive || state.liveDvr;
   uiSetHintShown(&hudHints, HINT_L1, !state.isLive);
   uiSetHintShown(&hudHints, HINT_R1, !state.liveEnded);   // an ended stream has neither chapters nor a live
   uiSetHintShown(&hudHints, HINT_L2, scrubbable);
   uiSetHintShown(&hudHints, HINT_R2, scrubbable);
   uiSetHintShown(&hudHints, HINT_START, 1);   // the options menu, live streams included (autoplay)
   uiSetHintShown(&hudHints, HINT_TRIANGLE, !state.isLive || state.skipPrompt >= 0);
}

static void updateHud(void)
{
   if (state.stage != STAGE_PLAYING || !state.player) return;
   updateChapterRow();
   if (state.sbReady && !state.legendBuilt) buildLegend();
   updateHintCaptions();
   layoutLegend();
}

// ---- (V3.1.1 Test 4) the network: a pause while it catches up, and Auto's step when it is too slow ----
//
// TEE on WLAN (2026-11-22): 700 - 800 KB/s came in, at times 377, for a 1080p60 stream that needs more, and the player
// went on - the sound played, the picture showed 8 - 40 of its 60 pictures a second - so it looked like the app's
// fault, not the connection's, and Auto never left 1080p. Now, the way YouTube does it:
//   - a stream's reader that has waited NET_STALL_MS for bytes pauses picture and sound together, a spinner on the
//     picture, until NET_RESUME_MS of every stream is in (or what its full buffer holds, or all of it) - then it plays
//     on as the viewer had it: X meanwhile says pause or play for afterwards;
//   - with Auto (quality=auto) a stall of NET_STEP_STALL_MS, a second stall within NET_STALL_WINDOW_US, or a download
//     below NET_SLOW_PERCENT of the media's rate for NET_SLOW_US with less than NET_SLOW_AHEAD_MS in, steps down to the
//     next quality at the position, with a word on screen. The step holds for the session (netCapHeight: the next
//     video starts there too), until the download is NET_UP_PERCENT of the next quality up's rate for NET_UP_US
//     without a stall for NET_UP_QUIET_US. A quality picked by hand is never changed: only the pause applies to it.
// A live stream comes in segments (live-source.c), not through these streams: none of this applies to it.
#define NET_STALL_MS        350
#define NET_DRY_MS          250   // ... or this little media left in a stream: on a line slower than the media the reader
                                  // waits only 30 - 90 ms for each access unit, never NET_STALL_MS, and the picture
                                  // stuttered on (RPCS3 at 1.5 Mbit/s for 4.8)
#define NET_RESUME_MS       3000
#define NET_RESEEK_MS       1500  // a pause this long ends with a seek to where it stood: the TEE Decoder, its pictures
                                  // not taken meanwhile, says "no SPE answered" after 2 s and goes on from the NEXT key
                                  // frame - ahead of the sound, so the player waits, takes none of its pictures, and it
                                  // stops again: RPCS3 stood on one picture for good, and TEE's console did on WLAN
#define NET_STEP_STALL_MS   1500
// (V3.1.1 Test 7) ... and no pause for a dry stream this soon after the first picture, as long as no reader waits: an
// H.264 start on TEE's console paused for 50 - 400 ms right after its first picture (0 ms in, the ring just begun)
#define NET_START_GRACE_US  (1000ull * 1000ull)
#define NET_STALL_WINDOW_US (60ull * 1000000ull)
#define NET_SLOW_PERCENT    95
#define NET_SLOW_US         (8ull * 1000000ull)
#define NET_SLOW_AHEAD_MS   6000
#define NET_STEP_GAP_US     (15ull * 1000000ull)
#define NET_UP_PERCENT      160
#define NET_UP_US           (30ull * 1000000ull)
#define NET_UP_QUIET_US     (90ull * 1000000ull)

// a numeric parameter of a googlevideo url ("clen", "dur" - its whole seconds), 0 when it has none
static unsigned long long urlNumber(const char *url, const char *name)
{
   size_t length = strlen(name);
   for (const char *at = strchr(url, '?'); at; at = strchr(at + 1, '&'))
      if (strncmp(at + 1, name, length) == 0 && at[1 + length] == '=') return strtoull(at + 2 + length, NULL, 10);
   return 0;
}

// the media rate of quality `index`'s stream, kbit/s, from its url (0: not known)
static int qualityKbps(int index)
{
   unsigned long long bytes = urlNumber(state.qualities[index].url, "clen"), seconds = urlNumber(state.qualities[index].url, "dur");
   return bytes && seconds ? (int)(bytes * 8ull / seconds / 1000ull) : 0;
}

// the next quality below the one playing that Auto may take (no VP9: it would bring a second stream), -1 for none
static int lowerQualityIndex(void)
{
   if (state.qualityPick < 0) return -1;
   const QualityChoice *now = &state.qualities[state.qualityPick];
   for (int i = state.qualityPick + 1; i < state.qualityCount; i++) {
      const QualityChoice *q = &state.qualities[i];
      if (!q->isVp9 && (q->height < now->height || (q->height == now->height && q->fps < now->fps))) return i;
   }
   return -1;
}

// the nearest quality above the one playing, up to what Auto plays (autoQualityIndex), -1 for none
static int higherQualityIndex(void)
{
   if (state.qualityPick < 0) return -1;
   const QualityChoice *now = &state.qualities[state.qualityPick];
   int top = autoQualityIndex();
   for (int i = state.qualityPick - 1; i >= top; i--) {
      const QualityChoice *q = &state.qualities[i];
      if ((!q->isVp9 || i == top) &&   // (V4.0.4 Test 2) Auto's own may be VP9, in a big HDMI mode
          (q->height > now->height || (q->height == now->height && q->fps > now->fps))) return i;
   }
   return -1;
}

// the word for a step down - said once the new quality's picture is there, as an audio switch's is: the rebuild's
// "Loading..." outlasts a toast
static void netSayStep(int height)
{
   snprintf(state.audioNotice, sizeof state.audioNotice, tr("Slow connection: %dp"), height);
   state.audioNoticePending = 1;
}

// quality `index` at the position, as a pick in the list does - but not saved: Auto stays Auto
static void netSwitchQuality(int index, const HttpStreamHealth *health, const char *why)
{
   const QualityChoice *quality = &state.qualities[index];
   float at = state.seeking ? state.seekTarget : getVideoPositionSeconds(state.player);
   if (!state.firstFrameSeen && !state.isLive) {   // no picture yet: where the start went to, the saved position
      int saved = getWatchedPosition(requestedInput);
      if (saved > 3 && (float)saved > at) at = (float)saved;
   }
   if (state.firstFrameSeen && !state.isLive && !isBenchPlay()) setWatchedPosition(requestedInput, (int)at);
   logInfo("[net] Auto: %dp%d -> %dp%d at %d s (%s; the download %d kbit/s for %d kbit/s of media, %d ms in)\n",
           state.vidH, state.vidFps, quality->height, quality->fps, (int)at, why, health->linkKbps, health->mediaKbps,
           health->aheadMs);
   state.netLastStepUs = sys_time_get_system_time();
   state.netSlowSinceUs = state.netFastSinceUs = 0;
   state.netStallUs[0] = state.netStallUs[1] = 0;   // the stalls were the old quality's
   state.netBuffering = 0;
   setPlayingQuality(index);
   reopenAt(at);
}

// a step down for a start the network cannot carry: with Auto, a player without its first picture after NET_START_US
// whose download is slower than its media (or after twice that whatever the speed). The TEE Decoder needs its input
// faster than it plays to begin: in RPCS3 at 3.5 Mbit/s for a 4.8 Mbit/s 1080p60 stream it never did - "no SPE
// answered for 2000 ms (0 pictures done)", flushed, again, the screen on "Loading..." for good - and TEE's console
// stopped it the same way on WLAN.
#define NET_START_US (8ull * 1000000ull)

static void freeCopySurfaces(void);   // below

static void updateNetwork(void)
{
   if (state.stage != STAGE_PLAYING || !state.player || state.isLive || state.threadActive) return;
   uint64_t nowUs = sys_time_get_system_time();
   int automatic = getQualityCap() == 0 && !isBenchPlay();
   if (!state.firstFrameSeen) {   // a pre-roll is loading: Auto's step for a start that does not come
      if (state.netBuffering) { state.netBuffering = 0; setVideoPaused(state.player, state.netUserPaused); }
      if (!state.netLoadingSinceUs) state.netLoadingSinceUs = nowUs;
      uint64_t loadingUs = nowUs - state.netLoadingSinceUs;
      int lower = automatic ? lowerQualityIndex() : -1;
      if (lower < 0 || loadingUs < NET_START_US || nowUs - state.netLastStepUs < NET_STEP_GAP_US) return;
      HttpStreamHealth health;
      getHttpStreamHealth(&health);
      int slow = health.speedPercent > 0 && health.speedPercent < 100;
      if (!slow && loadingUs < 2 * NET_START_US) return;
      netCapHeight = state.qualities[lower].height;
      netSayStep(state.qualities[lower].height);
      state.netLoadingSinceUs = 0;
      netSwitchQuality(lower, &health, slow ? "no first picture, the download slower than the media"
                                            : "no first picture for long");
      return;
   }
   state.netLoadingSinceUs = 0;
   if (state.seeking || isVideoEnded(state.player)) {   // a seek's pre-roll is loading anyway
      if (state.netBuffering) { state.netBuffering = 0; setVideoPaused(state.player, state.netUserPaused); }
      return;
   }
   HttpStreamHealth health;
   getHttpStreamHealth(&health);
   if (health.streams == 0) return;
   // (V3.1.1 Test 5) VP9's cushion is the decoder's input, not the http ring: the feeder empties the ring into it as the
   // bytes come (a 4K ring of 4 MB holds 1 s), so a dry ring or a feeder waiting for bytes there is no stall. In RPCS3 every
   // 4K start paused for it, and each long pause's seek threw the decoder's input away - paused again, for good. VP9 waits
   // for bytes when what the decoder has in hand ahead of the clock runs low, and plays on with NET_RESUME_MS of it, or
   // with its input full (52 Mbit/s fireworks: 10 MB is 1.6 s). While its seek is under way (or before its clock runs) there
   // is nothing to go by - not the ring either: on TEE's console that paused again at once, for good
   int vp9 = isVideoVp9(state.player), vp9Full = 0, vp9AheadMs = vp9 ? getVideoInputAheadMs(state.player, &vp9Full) : -1;
   if (vp9 && vp9AheadMs < 0) return;
   int inMs = vp9 ? vp9AheadMs : health.aheadMs;
   // (V4.0.3) the video's last block is in the decoder: no byte more can come, so none is waited for - its last pictures
   // play out. At a VP9 video's end the decoder's lead runs down to nothing, and the lower stream beside it (read at the
   // start, never to its end) kept the streams from counting as complete: it paused about 250 ms before the end and
   // stayed so (V4.0.0, PSX-Place: "the player stops 1s before the end"; a step back started it again)
   int inputEnded = isVideoInputEnded(state.player);

   // the pause while the network catches up
   if (!state.netBuffering) {
      int dry = inMs >= 0 && inMs < NET_DRY_MS;
      if (dry && !vp9 && health.waitingMs < NET_STALL_MS && nowUs - state.firstFrameUs < NET_START_GRACE_US) dry = 0;
      if ((dry || (!vp9 && health.waitingMs >= NET_STALL_MS)) && !health.complete && !inputEnded) {
         state.netBuffering = 1;
         state.netUserPaused = isVideoPaused(state.player);
         state.netBufferingSinceUs = nowUs;
         state.netStallUs[1] = state.netStallUs[0];
         state.netStallUs[0] = nowUs;
         setVideoPaused(state.player, 1);
         logInfo("[net] a stream waits for bytes: paused (%d ms in%s, the download %d kbit/s for %d kbit/s of media)\n",
                 inMs, vp9 ? " the decoder" : "", health.linkKbps, health.mediaKbps);
      }
   } else {
      int target = health.aheadFullMs > 0 && health.aheadFullMs < NET_RESUME_MS ? health.aheadFullMs : NET_RESUME_MS;
      int stalledMs = (int)((nowUs - state.netBufferingSinceUs) / 1000);
      int ready = vp9 ? inMs >= NET_RESUME_MS || vp9Full : health.waitingMs == 0 && health.aheadMs >= target;
      if (health.complete || ready || inputEnded) {
         state.netBuffering = 0;
         // after a long pause from where it stood, the TEE Decoder from the key frame before it (NET_RESEEK_MS). TEE VP9
         // waits for its pictures to be taken without a stop, and the seek would throw its input away (isVideoOnTeeDecoder
         // is true for VP9 too: the H.264 one only)
         int reseek = stalledMs >= NET_RESEEK_MS && !vp9 && isVideoOnTeeDecoder(state.player);
         if (reseek) seekVideoPlayer(state.player, getVideoPositionSeconds(state.player));
         setVideoPaused(state.player, state.netUserPaused);
         logInfo("[net] %d ms in%s after %d ms: plays on%s\n", inMs, vp9 ? " the decoder" : "", stalledMs,
                 reseek ? ", from where it stood" : "");
      } else if (automatic && stalledMs >= NET_STEP_STALL_MS && lowerQualityIndex() >= 0 &&
                 nowUs - state.netLastStepUs >= NET_STEP_GAP_US) {
         int lower = lowerQualityIndex();
         netCapHeight = state.qualities[lower].height;
         netSayStep(state.qualities[lower].height);
         netSwitchQuality(lower, &health, "a stall that went on");
         return;
      }
      return;
   }

   if (!automatic) return;

   // a second stall within the minute, or a download slower than the media with little in: one step down
   int lower = lowerQualityIndex();
   int slow = health.speedPercent > 0 && health.speedPercent < NET_SLOW_PERCENT && inMs >= 0 && inMs < NET_SLOW_AHEAD_MS;
   if (slow) { if (!state.netSlowSinceUs) state.netSlowSinceUs = nowUs; } else state.netSlowSinceUs = 0;
   int twice = state.netStallUs[1] && nowUs - state.netStallUs[1] < NET_STALL_WINDOW_US;
   if (lower >= 0 && nowUs - state.netLastStepUs >= NET_STEP_GAP_US &&
       (twice || (state.netSlowSinceUs && nowUs - state.netSlowSinceUs >= NET_SLOW_US))) {
      netCapHeight = state.qualities[lower].height;
      netSayStep(state.qualities[lower].height);
      state.netStallUs[0] = state.netStallUs[1] = 0;
      netSwitchQuality(lower, &health, twice ? "two stalls within a minute" : "a download slower than the media");
      return;
   }

   // fast enough again for the quality above, long enough and without a stall: one step up
   int higher = netCapHeight ? higherQualityIndex() : -1;
   int upKbps = higher >= 0 ? qualityKbps(higher) : 0;
   int fast = upKbps > 0 && health.linkKbps * 100 >= upKbps * NET_UP_PERCENT &&
              (!state.netStallUs[0] || nowUs - state.netStallUs[0] >= NET_UP_QUIET_US);
   if (fast) { if (!state.netFastSinceUs) state.netFastSinceUs = nowUs; } else state.netFastSinceUs = 0;
   if (fast && nowUs - state.netFastSinceUs >= NET_UP_US && nowUs - state.netLastStepUs >= NET_UP_QUIET_US) {
      netCapHeight = higher == autoQualityIndex() ? 0 : state.qualities[higher].height;   // at the top: no cap any more
      netSwitchQuality(higher, &health, "the download is fast enough again");
   }
}

static void updatePlay(void)
{
   // (V4.0.4 Test 2) what is to play is known and the worker opens its streams: the screen changes over meanwhile - to the
   // HDMI mod's mode, or back from it where autoplay came along with a video that does not fit. The surfaces for the
   // picture's copies have the old screen's size: made anew
   if (state.hiresDue) {
      state.hiresDue = 0;
      __sync_synchronize();
      int before = getGfxOutputWidth();
      if (state.hiresWanted) enterHires(&state.hiresMode);
      else leaveHires();
      if (getGfxOutputWidth() != before && !state.player) { finishGfx(); freeCopySurfaces(); }
   }
   updateHires();
   // (V3.0.4) a VP9 stream whose decoder stopped for good goes on in 1080p60 H.264 (fallBackFromVp9) - before the
   // autoplay below takes the stopped player for a finished video
   if (state.stage == STAGE_PLAYING && state.player && state.videoIsVp9 && !state.threadActive &&
       hasVideoPlayerFailed(state.player)) {
      fallBackFromVp9();
      return;
   }
   // autoplay gets first refusal: a finished video hands the screen over before anything else runs
   if (state.stage == STAGE_PLAYING && state.player && !state.descriptionVisible && !state.chaptersVisible &&
       !state.optionsVisible && !state.audioPickerVisible && isVideoEnded(state.player) && advanceAutoplay()) return;

   // an overlay owns the pad for the whole frame it was (or just became) visible, so the button that
   // closed or opened it can't leak into playback input below (e.g. cross toggling pause on the way out)
   int overlayHadPad = state.descriptionVisible || state.chaptersVisible || state.optionsVisible || state.audioPickerVisible;
   if (state.descriptionVisible) handleDescriptionInput();
   else if (state.chaptersVisible) handleChaptersInput();
   else if (state.optionsVisible) handleOptionsInput();
   else if (state.audioPickerVisible) handleAudioPickerInput();
   else {
      // O puts the controls away first, paused or not; only with nothing on the picture does it leave the video
      // (it used to leave at once, controls up or not)
      if (isPadButtonPressed(PAD_BTN_CIRCLE)) {
         if (state.stage == STAGE_PLAYING && state.player && controlsVisible()) hideControls();
         else { popScreen(); return; }   // back to the results list
      }
      if (isPadButtonPressed(PAD_BTN_R3)) state.showStats = !state.showStats;
      // Square picks the audio track on a video that has several - its original language and YouTube's AI
      // dubs of it, say - from a list (V3.0.1). Autoplay moved to the options menu (START).
      if (isPadButtonPressed(PAD_BTN_SQUARE) && state.audioTrackCount > 1 && state.stage == STAGE_PLAYING && state.player)
         openAudioPicker();
      if (isPadButtonPressed(PAD_BTN_SELECT) && state.stage == STAGE_PLAYING && state.player) openDescription();
      // START brings the controls up; with them up, it opens the options menu (quality, chapters, autoplay)
      if (isPadButtonPressed(PAD_BTN_START) && state.stage == STAGE_PLAYING && state.player) {
         if (controlsVisible()) openOptions();
         else showControls();
      }
      // L3 is the only button still free in the player, and mid-video is exactly where you want the XMB on
      // a pad whose PS button the console never sees (DualShock 4 / DualSense). See ps-button.h.
      if (isPadButtonPressed(PAD_BTN_L3) && pressPsButton() != 0) showToast(tr("PS button not available"));
   }

   // An overlay that closed this frame hands UP/DOWN back to the volume, whose repeat timer still dates from
   // the meter's last step (or from never). isRepeatDue fires a HELD button at once on a stale timer, so a
   // direction still held from scrolling the description or walking the chapter list ran the volume down - or
   // up - the moment the overlay was gone. Stamped now, a direction held across the close waits out the
   // normal first-repeat delay as though it had just been pressed; a fresh press still steps at once.
   if (overlayHadPad && !state.descriptionVisible && !state.chaptersVisible && !state.optionsVisible && !state.audioPickerVisible) {
      volumeMeter.repeat.timer   = sys_time_get_system_time();
      volumeMeter.repeat.repeats = 0;
   }

   // reap the worker once it's done; adopt the player it built. (V4.0.4 Test 2) Not while a TV still looks for the signal of
   // a big HDMI mode: the video's first second would go by unseen
   if (state.workerDone && state.threadActive && !isHiresSettling()) {
      joinThread(state.workerTid);
      state.threadActive = 0;
      if (state.pendingPlayer) {
         state.player = state.pendingPlayer;
         state.pendingPlayer = NULL;
         updateVideoDisplayRate(state.player);   // (V4.0.4 Test 2) it was built while the screen changed over
         state.netBuffering = 0;                // (V3.1.1 Test 4) a new player has not waited for anything yet
         state.netLoadingSinceUs = 0;
         setAudioPcmFeedVolume(feedVolume());   // (V3.1.0 Test 3) none in a bench run with mute=1
         BenchPlay benchPlay;                   // ... and R3's panel on in one with r3
         if (getBenchPlay(&benchPlay) && benchPlay.showStats) state.showStats = 1;
         uiSetTextLabel(&titleLabel, TITLE_WEIGHT, state.title);   // rasterise once, off the draw path
         state.stage = STAGE_PLAYING;
         // a live player: the segment its picture began with - a rewind past the server's window began at the
         // edge instead (live-source.c); the pts that goes with it waits for its first picture (drawPlay)
         if (state.isLive) {
            long first = getVideoLiveFirstSq(state.player);
            if (first >= 0) state.liveFirstSq = first;
            state.liveAnchored = 0;
         }
         if (state.switchPending) {   // an audio switch landed: keep the paused state, and name the track
            setVideoPaused(state.player, state.switchWasPaused);
            if (state.switchReverting)
               snprintf(state.audioNotice, sizeof state.audioNotice, tr("Track unavailable - %s"),
                        state.audioTracks[state.switchTarget].name);
            else
               snprintf(state.audioNotice, sizeof state.audioNotice, tr("Audio %d/%d: %s"), state.switchTarget + 1,
                        state.audioTrackCount, state.audioTracks[state.switchTarget].name);
            state.audioTrackPick = state.switchTarget;
            state.audItag = trackAudioItag(state.audioTrackPick, state.videoIsVp9);
            state.switchPending = 0;
            state.audioNoticePending = 1;
         } else if (state.reopenPending) {   // the rebuild after the end (reopenAt): it just plays on, no notice
            state.reopenPending = 0;
         } else if (state.audioTrackCount > 1) {
            // say once, as the video starts, that it has other tracks and which button reaches them - the
            // complaint this answers was exactly that there was no way to know or to change it
            snprintf(state.audioNotice, sizeof state.audioNotice,
                     trn(state.audioTrackCount, "Audio: %s  -  Square: %d track", "Audio: %s  -  Square: %d tracks"),
                     state.audioTracks[state.audioTrackPick].name, state.audioTrackCount);
            state.audioNoticePending = 1;
         }
         // the chips, now the formats and the track playing are settled. The subtitle chip only on the first
         // adoption: after an audio switch it still names the pick, which the switch leaves alone.
         setQualityChip();
         setAudioChip();
         if (subsHudLabel.text[0] == '\0' && state.captionCount > 0 && !state.isLive)
            uiSetTextLabel(&subsHudLabel, CHIP_TEXT_WEIGHT, tr("Subtitles off"));
      } else if (state.reopenPending) {
         state.reopenPending = 0;
         fail(tr("couldn't reopen the video"));
      } else if (state.switchPending && !state.switchReverting) {
         // the new track would not open, and the old player is gone: rebuild the track we came from, once
         logError("[yt] audio track %s did not open, going back\n", state.audioTracks[state.switchTarget].name);
         state.switchReverting = 1;
         state.switchTarget = state.audioTrackPick;
         startSwitchWorker();
      } else if (state.switchPending) {
         state.switchPending = 0;
         fail(tr("couldn't reopen the video"));
      }
   }

   // the audio notice waits for the picture: a rebuild's seek reload can outlast the toast otherwise
   if (state.audioNoticePending && state.firstFrameSeen && state.stage == STAGE_PLAYING) {
      showToast(state.audioNotice);
      state.audioNoticePending = 0;
   }

   // reap the sponsorblock fetch; its segments are safe to read once joined
   if (state.sbWorkerDone && state.sbThreadActive) {
      joinThread(state.sbWorkerTid);
      state.sbThreadActive = 0;
      state.sbReady = 1;
   }

   // chapters: when the description parse found none, ask /next once for youtube's own list. (V3.1.0 Test 3) Not in a
   // bench run, like SponsorBlock: no request beside the stream's while it is measured
   if (state.stage == STAGE_PLAYING && !state.chFetchTried && state.chapters.count == 0 && !state.isLive &&
       isBareVideoId(requestedInput) && !isBenchPlay()) {
      state.chFetchTried = 1;
      state.chThreadActive = (spawnJoinableThread(&state.chWorkerTid, chapterWorker, 0,
                              THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-chapters") == 0);
   }
   if (state.chWorkerDone && state.chThreadActive) {
      joinThread(state.chWorkerTid);
      state.chThreadActive = 0;
      state.chapters = state.fetchedChapters;   // safe to adopt now the worker is reaped
   }

   // subtitles: reap a finished fetch (stale if the pick moved mid-fetch), then start one whenever
   // the pick and the fetched track disagree. (V3.0.3) A translation goes on after its cues are published: they are
   // read from then on; a pick that moved cancels it, and a translation Google broke off is said once.
   if (state.subThreadActive && !state.subWorkerDone) {
      if (state.subtitleFetched != state.subtitlePick) state.subtitleTranslation.cancel = 1;
      if (state.subtitleTranslation.cancel) state.subtitlesReady = 0;   // a cancelled translation is never shown
      else if (state.subtitleTranslation.published && !state.subtitlesReady) {
         __sync_synchronize();   // the worker's cues before this thread reads them
         state.subtitlesReady = 1;
      }
   }
   if (state.subtitlesReady && state.subtitleTranslation.stopped && !state.subtitleStoppedShown &&
       state.subtitleFetched == state.subtitlePick) {
      state.subtitleStoppedShown = 1;
      showToast(tr("Translation stopped - the rest in the original language"));
   }
   if (state.subWorkerDone && state.subThreadActive) {
      joinThread(state.subWorkerTid);
      state.subThreadActive = 0;
      // (V3.0.3) a cancelled translation is stale even when the pick came back to its track: the rest of it never came
      state.subtitlesReady = (state.subtitleFetched == state.subtitlePick) && !state.subtitleTranslation.cancel;
      if (!state.subtitlesReady) state.subtitleFetched = -1;   // pick moved mid-fetch: re-picking must refetch
      else if (state.subtitleTrack->count == 0) {   // fetch failed or empty track: drop to Off, visibly
         int failed = state.subtitleFetched;
         state.subtitlePick = state.subtitleFetched = -1;
         state.subtitlesReady = 0;
         uiSetTextLabel(&subsHudLabel, CHIP_TEXT_WEIGHT, tr("Subtitles off"));
         // (V3.0.0) a translation YouTube refused is taken off the list: Triangle would only ask for it again
         if (failed >= 0 && failed < state.captionCount && state.captionTracks[failed].translated) {
            for (int i = failed + 1; i < state.captionCount; i++) state.captionTracks[i - 1] = state.captionTracks[i];
            state.captionCount--;
            showToast(state.subtitleFetchRc == -429 ? tr("Google Translate refused the subtitles - try later")
                                                    : tr("Translated subtitles unavailable"));
         } else {
            showToast(tr("Subtitles unavailable"));
         }
      }
   }
   if (state.subtitlePick >= 0 && state.subtitlePick != state.subtitleFetched && !state.subThreadActive) {
      if (!state.subtitleTrack) state.subtitleTrack = malloc(sizeof *state.subtitleTrack);
      if (state.subtitleTrack) {
         state.subtitlesReady = 0;
         state.subtitleScanFrom = 0;
         state.subWorkerDone = 0;
         memset(&state.subtitleTranslation, 0, sizeof state.subtitleTranslation);
         if (state.player) state.subtitleTranslation.position = getVideoPositionSeconds(state.player);
         state.subtitleStoppedShown = 0;
         state.subtitleFetched = state.subtitlePick;
         state.subThreadActive = (spawnJoinableThread(&state.subWorkerTid, subtitleWorker, 0,
                                  THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "yt-subs") == 0);
         if (!state.subThreadActive) state.subtitleFetched = -1;   // spawn failed: retry next frame
      }
   }

   // feed the cue covering the current position into the label; setLabelText only rasterises on change
   if (state.subThreadActive && state.player)   // (V3.0.3) where a translation goes on from
      state.subtitleTranslation.position = getVideoPositionSeconds(state.player);
   if (state.subtitlesReady && state.subtitlePick >= 0 && state.stage == STAGE_PLAYING && state.player)
      setSubtitleText(getSubtitleCueText(state.subtitleTrack, getVideoPositionSeconds(state.player), &state.subtitleScanFrom));

   // The manual offer is recomputed BEFORE input is read, not after. Computing it afterwards left Triangle
   // judged against the previous frame's answer: on the first frame after the playhead left an "ask"
   // segment - or after scrubbing out of one - a Triangle meant for the subtitles would still have run the
   // skip and jumped the video forward to that segment's end. It also has to clear itself when the segment
   // ends, so it is recomputed every frame rather than latched.
   state.skipPrompt = (state.stage == STAGE_PLAYING && !state.descriptionVisible && !state.chaptersVisible && !state.optionsVisible &&
                       !state.audioPickerVisible)
                      ? findSkipOffer() : -1;
   if (state.skipPrompt >= 0 && state.skipPrompt != state.skipPromptShown) {
      const SponsorSegment *segment = &state.sb.segments[state.skipPrompt];
      char offer[160], length[16];
      snprintf(offer, sizeof offer, tr("Skip %s"), getSponsorCategoryName(segment->category));
      setLabelText(&skipPromptLabel, offer);
      // the panel's countdown is sized for the whole segment, so the panel keeps its width as it counts
      formatTime(length, sizeof length, secondsUp(segment->end - segment->start));
      state.skipTimeReserveW = uiGetDigitsWidth(&skipDigits, length);
      state.skipPromptShown = state.skipPrompt;
   }

   if (state.stage == STAGE_PLAYING && state.player && !overlayHadPad && !state.descriptionVisible && !state.chaptersVisible &&
       !state.optionsVisible && !state.audioPickerVisible)
      handlePlaybackInput();
   if (state.sbReady && state.stage == STAGE_PLAYING && state.player && !isVideoPaused(state.player) && !state.seeking)
      autoSkipSponsor();
   updateNetwork();   // (V3.1.1 Test 4) a pause while the network catches up, Auto's step when it is too slow

   // after the input, so the hint captions already say what the buttons do after this frame's presses
   updateHud();

   // status text: the failure reason, or "Loading..." until playback. setLabelText skips unchanged
   // text, so calling it each frame only rasterises on a real change.
   // (V4.0.2) an age-restricted video says what takes it longer: the TV player being prepared, the ads' time
   if (state.stage == STAGE_FAILED) {
      if (!state.failShown) { showFailText(state.message); state.failShown = 1; }
   } else if (state.stage != STAGE_PLAYING) {
      char note[256];
      if (state.adWaitLeft > 0) snprintf(note, sizeof note, tr("YouTube's ad time before this video: %d s"), state.adWaitLeft);
      else getResolveNote(note, sizeof note);
      setLabelText(&statusLabel, note[0] ? note : tr("Loading..."));
   }
}

// measure the real presented frame rate: a changed frame pointer is a new frame; tally them per second.
static void measureFps(const uint8_t *frame)
{
   if (frame && frame != state.lastFrame) { state.framesThisSecond++; state.lastFrame = frame; }
   uint64_t now = sys_time_get_system_time();
   if (now - state.fpsTickUs >= 1000000) { state.measuredFps = state.framesThisSecond; state.framesThisSecond = 0; state.fpsTickUs = now; }
}

// rebuild the overlay lines. setLabelText skips unchanged text, so calling this per frame only
// rasterises when a value actually moves (fps + time once a second).
static void updateStatLabels(void)
{
   char line[96];
   int rate = 0, channels = 0;
   getAudioTrackInfo(state.player, &rate, &channels);
   float pos = getVideoPositionSeconds(state.player), duration = getVideoDurationSeconds(state.player);

   if (isVideoOnLowTrack(state.player))   // (Test 14) the 1080p stream plays where 1440p is too heavy (V3.1.0: or 1440p for 4K)
      snprintf(line, sizeof line, "Video  itag %d   %dx%d   VP9 (%dp too heavy)", state.vp9LowItag, state.vp9LowW,
               state.vp9LowH, state.vidH);
   else
      snprintf(line, sizeof line, "Video  itag %d   %dx%d   %s", state.vidItag, state.vidW, state.vidH,
               isVideoVp9(state.player) ? "VP9" : "H.264");
   setLabelText(&statLabels[0], line);
   // the decoder on the frame-rate line: the video line is already as wide as the panel
   snprintf(line, sizeof line, "FPS  %d   (target %d)   %s", state.measuredFps, state.vidFps,
            getVideoDecoderName(state.player));
   setLabelText(&statLabels[1], line);
   if (state.audItag) snprintf(line, sizeof line, "Audio  itag %d   %s %d Hz   %d ch", state.audItag,
                               isAudioOpus(state.player) ? "Opus" : "AAC", rate, channels);
   else               strCopy(line, sizeof line, "Audio  none");
   setLabelText(&statLabels[2], line);
   // the times as row A writes them (formatTime: h:mm:ss past an hour), so the panel and the HUD under it
   // name one duration the same way; a live stream has no duration, only how far behind live it plays, the
   // segment it is on and whether its rewind is on
   char now[16], length[16];
   formatTime(now, sizeof now, (int)pos);
   formatTime(length, sizeof length, (int)(duration + 0.5f));
   if (state.liveEnded) {   // a video's time, and where in the recording's segments
      formatTime(now, sizeof now, (int)liveTimelinePosition());
      formatTime(length, sizeof length, (int)(liveTimelineLength() + 0.5f));
      snprintf(line, sizeof line, "Time  %s / %s   sq %ld of %ld", now, length, (long)livePositionSq(), state.liveEdgeSq);
   } else if (state.isLive) {
      formatTime(now, sizeof now, (int)(liveTimelineLength() - liveTimelinePosition() + 0.5f));
      snprintf(line, sizeof line, "Live  -%s   sq %ld   DVR %s", now, (long)livePositionSq(), state.liveDvr ? "on" : "off");
   } else {
      snprintf(line, sizeof line, "Time  %s / %s", now, length);
   }
   setLabelText(&statLabels[3], line);
   // (V3.1.1 Test 4) the network: how much is in ahead, how fast it comes against the media's rate, Auto's cap. Whole
   // tenths by hand: the app's printf has no floating point
   HttpStreamHealth health;
   getHttpStreamHealth(&health);
   // (V3.1.1 Test 7) VP9: what the decoder has in hand ahead of the clock - its input is VP9's cushion, the http ring beside
   // it the feeder empties as the bytes come (getVideoInputAheadMs)
   int vp9Full = 0, vp9InMs = state.player ? getVideoInputAheadMs(state.player, &vp9Full) : -1;
   if (health.streams == 0) strCopy(line, sizeof line, "Net  -");
   else {
      int inMs = vp9InMs >= 0 ? vp9InMs : health.aheadMs;
      int ahead = inMs < 0 ? 0 : inMs / 100;
      if (inMs < 0 || health.complete) strCopy(line, sizeof line, "Net  all in");
      else snprintf(line, sizeof line, "Net  %d.%d s in%s", ahead / 10, ahead % 10, vp9InMs >= 0 && vp9Full ? " (full)" : "");
      size_t n = strlen(line);
      snprintf(line + n, sizeof line - n, "   %d.%d / %d.%d Mbit/s%s", health.linkKbps / 1000, health.linkKbps % 1000 / 100,
               health.mediaKbps / 1000, health.mediaKbps % 1000 / 100, state.netBuffering ? "   waits" : "");
      n = strlen(line);
      if (netCapHeight) snprintf(line + n, sizeof line - n, "   Auto %dp", netCapHeight);
   }
   setLabelText(&statLabels[4], line);
   // (V4.0.4 Test 2) the display buffers and the mode's rate - 1920x1080 at 59.94 Hz, or what TEE's HDMI mod gives
   int milliHz = getGfxRefreshMilliHz();
   snprintf(line, sizeof line, "Screen  %dx%d   %d.%d%d Hz%s", getGfxOutputWidth(), getGfxOutputHeight(), milliHz / 1000,
            milliHz % 1000 / 100, milliHz % 100 / 10, isHiresOn() ? "   HDMI mod" : "");
   setLabelText(&statLabels[5], line);
   // so a panel opened by a stray R3 says how it goes away again
   setLabelText(&statLabels[6], tr("Press R3 to hide"));
}

// the stats panel sits under the title block, so the two never overlap while the controls are up, and
// above the volume plate
static void drawStatsOverlay(void)
{
   int x = HUD_X, y = STATS_Y;
   uiFillRounded(x, y, STATS_PANEL_W, STAT_LINES * STATS_LINE_H + 2 * STATS_PAD_Y, UI_RADIUS_PANEL,
                 activeTheme->panelOnVideo);
   for (int i = 0; i < STAT_LINES; i++) {
      int lineY = y + STATS_PAD_Y + i * STATS_LINE_H;
      uiDrawLabelAt(&statLabels[i], x + STATS_PAD_X, uiLabelYForCenter(&statLabels[i], lineY, STATS_LINE_H));
   }
}

// ---- drawing the HUD (Bild 2) ----

// Bild 2's two gradients, only with the HUD: dark at the top edge, fading out over 260 px, and from y 620
// down to nearly opaque at the bottom edge, behind the chapter row, the timeline and the hints
static void drawGradients(void)
{
   uint32_t base = activeTheme->gradientBase;
   uiFillGradient2V(0, 0, state.screenW, TOP_GRADIENT_H, uiWithAlpha(base, 0xC7), uiWithAlpha(base, 0x00));
   UiGradientStop bottom[3];
   bottom[0].at = 0.00f; bottom[0].argb = uiWithAlpha(base, 0x00);
   bottom[1].at = 0.45f; bottom[1].argb = uiWithAlpha(base, 0xB3);
   bottom[2].at = 1.00f; bottom[2].argb = uiWithAlpha(base, 0xF0);
   uiFillGradientV(0, BOTTOM_GRADIENT_Y, state.screenW, state.screenH - BOTTOM_GRADIENT_Y, bottom, 3);
}

// the meta line's width: "channel · views", or whichever of the two the entry has (0 for neither)
static int metaLineWidth(void)
{
   int width = channelLabel.tt.tex.w > 0 ? channelLabel.tt.tex.w : 0;
   if (width > 0 && viewsLabel.tt.tex.w > 0) width += META_GAP + metaDotLabel.tt.tex.w + META_GAP;
   if (viewsLabel.tt.tex.w > 0) width += viewsLabel.tt.tex.w;
   return width;
}

// the title plate's right edge (HUD_X without a title), which the toast keeps clear of
static int titlePlateRight(void)
{
   return HUD_X + (titleLabel.tt.tex.w > 0 ? uiGetTextBoxWidth(&titleLabel, TITLE_PLATE_PAD_X) : 0);
}

// Top left: "channel · views" on a chip in the top-right chips' row and look, when the video came from a
// list, and the title on a plate of the same fill under it. Each label's capitals are centred by its own
// font's measure, so a channel name that fell back to FONT_POP stays level with the views beside it.
static void drawTitleBlock(void)
{
   int metaW = metaLineWidth();
   if (metaW > 0) {
      uiFillRounded(HUD_X, CHIP_Y, metaW + 2 * CHIP_PAD_X, CHIP_H, CHIP_RADIUS, activeTheme->chipOnVideo);
      int x = HUD_X + CHIP_PAD_X;
      if (channelLabel.tt.tex.w > 0) {
         uiDrawLabelAt(&channelLabel, x, uiLabelYForCenter(&channelLabel, CHIP_Y, CHIP_H));
         x += channelLabel.tt.tex.w + META_GAP;
         if (viewsLabel.tt.tex.w > 0) {
            uiDrawLabelAt(&metaDotLabel, x, uiLabelYForCenter(&metaDotLabel, CHIP_Y, CHIP_H));
            x += metaDotLabel.tt.tex.w + META_GAP;
         }
      }
      if (viewsLabel.tt.tex.w > 0) uiDrawLabelAt(&viewsLabel, x, uiLabelYForCenter(&viewsLabel, CHIP_Y, CHIP_H));
   }
   if (titleLabel.tt.tex.w > 0)
      uiDrawTextBox(HUD_X, TITLE_PLATE_Y, TITLE_PLATE_H, TITLE_PLATE_PAD_X, TITLE_PLATE_RADIUS, &titleLabel,
                    activeTheme->chipOnVideo);
}

static int audioChipWidth(void)
{
   if (state.audioTrackCount <= 1 || audioCountLabel.tt.tex.w <= 0) return 0;
   return 2 * CHIP_PAD_X + audioNameLabel.tt.tex.w + audioCountLabel.tt.tex.w;
}

// The audio chip in Bild 2's accent look: accentSoft, an accent ring, text in accentText. The 20 % accent on
// its own turns into a pale wash on a white picture, which accentText cannot be read on, so it is laid over
// the dark fill the other chips have.
static void drawAudioChip(int x, int w)
{
   uiFillRounded(x, CHIP_Y, w, CHIP_H, AUDIO_CHIP_RADIUS, activeTheme->chipOnVideo);
   uiFillRounded(x, CHIP_Y, w, CHIP_H, AUDIO_CHIP_RADIUS, activeTheme->accentSoft);
   uiDrawNineSlice(UI_TEX_RING_R20_W3, x, CHIP_Y, w, CHIP_H, AUDIO_RING_SCALE,
                   uiWithAlpha(activeTheme->accent, AUDIO_RING_ALPHA));
   int textX = x + CHIP_PAD_X;
   uiDrawLabelAt(&audioNameLabel, textX, uiLabelYForCenter(&audioNameLabel, CHIP_Y, CHIP_H));
   uiDrawLabelAt(&audioCountLabel, textX + audioNameLabel.tt.tex.w, uiLabelYForCenter(&audioCountLabel, CHIP_Y, CHIP_H));
}

// Top right, laid out from the right edge leftwards - read left to right: quality, audio track, subtitles.
// A chip shows only when its value is known (its label has text).
static void drawChips(void)
{
   int x = HUD_RIGHT;
   if (subsHudLabel.tt.tex.w > 0) {
      x -= uiGetTextBoxWidth(&subsHudLabel, CHIP_PAD_X);
      uiDrawTextBox(x, CHIP_Y, CHIP_H, CHIP_PAD_X, CHIP_RADIUS, &subsHudLabel, activeTheme->chipOnVideo);
      x -= CHIP_GAP;
   }
   int audioW = audioChipWidth();
   if (audioW > 0) {
      x -= audioW;
      drawAudioChip(x, audioW);
      x -= CHIP_GAP;
   }
   if (qualityLabel.tt.tex.w > 0) {
      x -= uiGetTextBoxWidth(&qualityLabel, CHIP_PAD_X);
      uiDrawTextBox(x, CHIP_Y, CHIP_H, CHIP_PAD_X, CHIP_RADIUS, &qualityLabel, activeTheme->chipOnVideo);
   }
}

// Row A: the chapter block on the left (with chapters only), the time on the right - or, on a live stream,
// the LIVE badge where the time would be: red at the live edge, dark behind it (a rewind, a pause, a scrub) and
// after how far behind ("-1:23"). An ended stream shows a video's time. The times are fixed-width digits; text
// on the gradient is outlined.
static void drawRowA(float position, float duration)
{
   uint32_t outline = activeTheme->gradientBase;
   if (state.isLive && !state.liveEnded) {
      float behind = duration - position;   // the live timeline ends at live
      int badgeX = HUD_RIGHT - uiGetBadgeWidth(&liveLabel);
      // a scrub shows its target's distance from live at once, the few seconds of slack only count for playing
      if (state.seeking ? behind < 0.5f : isLiveBehindAtEdge(behind)) {
         uiDrawBadge(badgeX, LIVE_BADGE_Y, &liveLabel, activeTheme->live);
      } else {
         char length[16], text[20];
         formatTime(length, sizeof length, (int)(behind + 0.5f));
         snprintf(text, sizeof text, "-%s", length);
         uiDrawBadge(badgeX, LIVE_BADGE_Y, &liveLabel, activeTheme->chipOnVideo);
         uiDrawDigitsOutlined(&timeDigits, badgeX - LIVE_BEHIND_GAP - uiGetDigitsWidth(&timeDigits, text),
                              uiTextYForBaseline(timeDigits.font, timeDigits.size, ROW_A_BASELINE), text,
                              activeTheme->textPrimary, outline, TEXT_OUTLINE);
      }
   } else {
      char now[16], length[16], total[24];
      formatTime(now, sizeof now, (int)position);
      formatTime(length, sizeof length, (int)(duration + 0.5f));
      snprintf(total, sizeof total, " / %s", length);
      int totalX = HUD_RIGHT - uiGetDigitsWidth(&totalDigits, total);
      uiDrawDigitsOutlined(&timeDigits, totalX - uiGetDigitsWidth(&timeDigits, now),
                           uiTextYForBaseline(timeDigits.font, timeDigits.size, ROW_A_BASELINE), now,
                           activeTheme->textPrimary, outline, TEXT_OUTLINE);
      uiDrawDigitsOutlined(&totalDigits, totalX, uiTextYForBaseline(totalDigits.font, totalDigits.size, ROW_A_BASELINE),
                           total, activeTheme->textSecondary, outline, TEXT_OUTLINE);
   }
   if (state.hudChapter >= 0) {
      uiPlaceLabelBaseline(&chapterNameLabel, HUD_X, ROW_A_BASELINE);
      uiDrawLabelOutlined(&chapterNameLabel, outline, TEXT_OUTLINE);
      uiPlaceLabelBaseline(&chapterInfoLabel, HUD_X + chapterNameLabel.tt.tex.w, ROW_A_BASELINE);
      uiDrawLabelOutlined(&chapterInfoLabel, outline, TEXT_OUTLINE);
   }
}

// x of a time on the timeline: one linear map for the knob, the played part, the chapter gaps and the
// sponsor marks, so they all agree on where a second is
static int timelineX(float seconds, float duration)
{
   if (duration <= 0.0f) return HUD_X;
   float fraction = seconds / duration;
   if (fraction < 0.0f) fraction = 0.0f;
   if (fraction > 1.0f) fraction = 1.0f;
   return HUD_X + (int)(fraction * HUD_W + 0.5f);
}

typedef struct { int x0, x1; } TimelinePiece;

// The track as one piece per chapter, with a 5-px gap where one chapter ends and the next begins (2 px of it
// before the boundary, 3 after) in place of the old notches; without chapters, one piece from end to end. A
// chapter the bar cannot place - out of order, or starting past the end (the /next list is not checked
// against the duration) - makes no gap, and one too short to outlast its gap leaves no piece.
static int buildTimelinePieces(TimelinePiece *pieces, float duration)
{
   int count = 0, left = HUD_X;
   float last = 0.0f;
   for (int i = 0; i < state.chapters.count && duration > 0.0f && !state.isLive; i++) {   // live: no chapters
      float start = state.chapters.chapters[i].start;
      if (start <= last || start >= duration) continue;
      int boundary = timelineX(start, duration);
      if (boundary - 2 > left) { pieces[count].x0 = left; pieces[count].x1 = boundary - 2; count++; }
      left = boundary + 3;
      last = start;
   }
   if (HUD_RIGHT > left) { pieces[count].x0 = left; pieces[count].x1 = HUD_RIGHT; count++; }
   return count;
}

// The timeline: each piece in seekTrack, the played part over it in the accent, the sponsor segments over
// both in their category colours (as SponsorBlock marks them on YouTube, so a skipped stretch stays visible
// in what has been watched), and the knob on top with its halo and glow. Every piece is one rounded 9-slice.
static void drawTimeline(float position, float duration)
{
   TimelinePiece pieces[MAX_CHAPTERS + 1];
   int count = buildTimelinePieces(pieces, duration);
   int playedX = timelineX(position, duration);

   for (int i = 0; i < count; i++) {
      int x0 = pieces[i].x0, x1 = pieces[i].x1;
      if (playedX >= x1) { uiFillRounded(x0, TRACK_Y, x1 - x0, TRACK_H, TRACK_RADIUS, activeTheme->accent); continue; }
      uiFillRounded(x0, TRACK_Y, x1 - x0, TRACK_H, TRACK_RADIUS, activeTheme->seekTrack);
      // the played part's right end lies under the knob, so its rounding never shows
      if (playedX > x0) uiFillRounded(x0, TRACK_Y, playedX - x0, TRACK_H, TRACK_RADIUS, activeTheme->accent);
   }

   if (state.sbReady && duration > 0.0f && !state.isLive)   // a live window's seconds are not the video's
      for (int s = 0; s < state.sb.count; s++) {
         const SponsorSegment *segment = &state.sb.segments[s];
         int sx0 = timelineX(segment->start, duration), sx1 = timelineX(segment->end, duration);
         if (sx1 - sx0 < SPONSOR_MIN_W) { sx0 = (sx0 + sx1) / 2 - SPONSOR_MIN_W / 2; sx1 = sx0 + SPONSOR_MIN_W; }
         // cut to the pieces, so a segment across a chapter boundary leaves the gap a gap
         for (int i = 0; i < count; i++) {
            int a = sx0 > pieces[i].x0 ? sx0 : pieces[i].x0;
            int b = sx1 < pieces[i].x1 ? sx1 : pieces[i].x1;
            if (b > a) uiFillRounded(a, TRACK_Y, b - a, TRACK_H, TRACK_RADIUS, getSponsorCategoryColor(segment->category));
         }
      }

   uiDrawGlow(playedX - KNOB_D / 2, KNOB_CY - KNOB_D / 2, KNOB_D, KNOB_D, KNOB_GLOW_SCALE, activeTheme->knobGlow);
   uiFillCircleAt(playedX, KNOB_CY, KNOB_HALO_D, activeTheme->accentSoft);
   uiFillCircleAt(playedX, KNOB_CY, KNOB_D, activeTheme->accent);
}

// the SponsorBlock legend where layoutLegend put it: a dot in each category's colour, then its name
static void drawLegend(void)
{
   if (state.legendPlace == LEGEND_NONE) return;
   Font *font = uiGetFont(LEGEND_WEIGHT);
   int x, labelY;
   if (state.legendPlace == LEGEND_IN_HINT_ROW) {
      x = HUD_RIGHT - state.legendWidth;
      labelY = uiTextYForCenter(font, LEGEND_SIZE, HINT_ROW_Y, UI_HINT_GLYPH_H);
   } else if (state.legendPlace == LEGEND_IN_ROW_A) {
      x = HUD_RIGHT - timeReserve() - ROW_A_GAP - state.legendWidth;
      labelY = uiTextYForBaseline(font, LEGEND_SIZE, ROW_A_BASELINE);
   } else {
      x = HUD_X;
      labelY = uiTextYForBaseline(font, LEGEND_SIZE, LEGEND_LINE_BASELINE);
   }
   UiTextMetrics metrics = uiGetTextMetrics(font, LEGEND_SIZE);
   int dotCenterY = labelY + (metrics.capTop + metrics.baseline) / 2;   // the dots sit on the capitals' middle
   for (int i = 0; i < state.legendCount; i++) {
      uiFillCircleAt(x + LEGEND_DOT / 2, dotCenterY, LEGEND_DOT, getSponsorCategoryColor(state.legendCategories[i]));
      x += LEGEND_DOT + LEGEND_DOT_GAP;
      moveLabel(&legendLabels[i], x, labelY);
      uiDrawLabelOutlined(&legendLabels[i], activeTheme->gradientBase, TEXT_OUTLINE);
      x += legendLabels[i].tt.tex.w + LEGEND_ITEM_GAP;
   }
}

// the whole HUD, in Bild 2's paint order: gradients, title block, chips, row A, timeline, hints and legend
static void drawHud(void)
{
   float duration = timelineLength();
   float position = hudPosition();
   drawGradients();
   drawTitleBlock();
   drawChips();
   drawRowA(position, duration);
   // a live stream's timeline is its rewind window, so only with the streamer's rewind on
   if (!state.isLive || state.liveDvr) drawTimeline(position, duration);
   uiDrawHints(&hudHints, HUD_X, HINT_ROW_Y, UI_ALIGN_LEFT);
   drawLegend();
}

// the HUD shows while scrubbing / paused / ended, else auto-hides after the last activity
static int controlsVisible(void)
{
   if (state.controlsHidden) return 0;   // put away with O until the next activity (showControls)
   if (viewerPaused() || isVideoEnded(state.player) || state.seeking) return 1;
   return state.controlsShownUs != 0 && sys_time_get_system_time() - state.controlsShownUs < CONTROLS_VISIBLE_US;
}

// (V3.0.3) a white-rasterised label drawn in one colour
static void drawLabelTinted(const Label *label, int x, int y, uint32_t tint)
{
   drawGfxTexture(x, y, label->tt.tex.w, label->tt.tex.h, label->tt.tex, 0.0f, 0.0f, 1.0f, 1.0f, tint, GFX_FILTER_NEAREST);
}

// (V3.0.3) a subtitle in the style set (START > Subtitle style): the plate in its colour and opacity, an edge drawn as
// the text in black (white under black text) offset beneath it - a shadow down and right, an outline all round,
// since the font renderer has no outline of its own - and the text in its colour on top
static void drawStyledSubtitle(const Label *label, int x, int y)
{
   int w = label->tt.tex.w, h = label->tt.tex.h;
   uint32_t plate = getSubtitleBackgroundColor();
   if (plate >> 24)
      uiFillRounded(x - SUBTITLE_PAD_X, y - SUBTITLE_PAD_Y, w + 2 * SUBTITLE_PAD_X, h + 2 * SUBTITLE_PAD_Y, SUBTITLE_RADIUS,
                    plate);
   uint32_t color = getSubtitleTextColor();
   uint32_t edgeColor = (color & 0x00FFFFFFu) == 0 ? 0xFFFFFFFFu : 0xFF000000u;
   int offset = getSubtitleTextSize() >= 45 ? 3 : 2;
   SubtitleEdge edge = getSubtitleEdge();
   if (edge == SUBTITLE_EDGE_SHADOW) {
      drawLabelTinted(label, x + offset, y + offset, edgeColor);
   } else if (edge == SUBTITLE_EDGE_OUTLINE) {
      for (int dy = -offset; dy <= offset; dy += offset)
         for (int dx = -offset; dx <= offset; dx += offset)
            if (dx || dy) drawLabelTinted(label, x + dx, y + dy, edgeColor);
   }
   drawLabelTinted(label, x, y, color);
}

// The active subtitle cue, centred low on the picture on a dark plate. While the HUD is up it moves above
// the bottom block - and above the skip offer as well when that stands, as a wide cue would run into it.
static void drawSubtitle(int hudUp)
{
   if (state.subtitlePick < 0 || subtitleLabel.tt.tex.w == 0) return;
   int bottom = SUBTITLE_BOTTOM;
   if (hudUp) {
      bottom = (state.legendPlace == LEGEND_OWN_LINE ? LEGEND_LINE_TOP : ROW_A_TOP) - SUBTITLE_HUD_GAP;
      if (state.skipPrompt >= 0 && bottom > SKIP_Y - SUBTITLE_HUD_GAP) bottom = SKIP_Y - SUBTITLE_HUD_GAP;
   }
   int w = subtitleLabel.tt.tex.w, h = subtitleLabel.tt.tex.h;
   int x = state.screenW / 2 - w / 2, y = bottom - h;
   drawStyledSubtitle(&subtitleLabel, x, y);   // (V3.0.3) in the style set
}

// ---- the overlays ----

// an overlay's panel: surface1, its heading on the left of the top band and that overlay's own buttons on
// the right of it, a hairline under the two
static void drawOverlayPanel(int x, int y, int w, int h, const Label *heading, const UiHints *hints)
{
   uiFillRounded(x, y, w, h, UI_RADIUS_PANEL, activeTheme->surface1);
   uiDrawLabelAt(heading, x + PANEL_PAD_X, uiLabelYForCenter(heading, y, PANEL_HEADER_H));
   uiDrawHints(hints, x + w - PANEL_PAD_X, y + (PANEL_HEADER_H - UI_HINT_GLYPH_H) / 2, UI_ALIGN_RIGHT);
   uiFillRect(x + PANEL_PAD_X, y + PANEL_HEADER_H - 2, w - 2 * PANEL_PAD_X, 2, activeTheme->hairline);
}

// a slim scroll bar beside a window of `height` px onto `total` px: where the window is, and how much of the
// whole it shows
static void drawScrollBar(int x, int y, int height, int offset, int maxOffset, int total)
{
   if (maxOffset <= 0 || total <= 0) return;
   uiFillPill(x, y, SCROLLBAR_W, height, activeTheme->hairline);
   int thumbH = height * height / total;
   if (thumbH < 40) thumbH = 40;
   if (thumbH > height) thumbH = height;
   uiFillPill(x, y + (height - thumbH) * offset / maxOffset, SCROLLBAR_W, thumbH, activeTheme->textTertiary);
}

// The description on a panel over the dimmed video: the slice of the text texture the scroll position
// selects (the texture is drawn through a window, so no clipping is needed), fading into the panel at an
// edge where more text runs on, and a scroll bar beside it when there is more than one window of it.
static void drawDescription(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->scrim);
   drawOverlayPanel(DESCRIPTION_PANEL_X, DESCRIPTION_PANEL_Y, DESCRIPTION_PANEL_W, DESCRIPTION_PANEL_H,
                    &descriptionHeading, &descriptionHints);
   if (descriptionTexture.tex.w == 0) return;

   int visibleHeight = descriptionTexture.tex.h - state.descriptionScroll;
   if (visibleHeight > DESCRIPTION_VIEW_H) visibleHeight = DESCRIPTION_VIEW_H;
   if (visibleHeight <= 0) return;

   float sliceTop    = (float)state.descriptionScroll / descriptionTexture.tex.h;
   float sliceBottom = (float)(state.descriptionScroll + visibleHeight) / descriptionTexture.tex.h;
   drawGfxTexture(DESCRIPTION_VIEW_X, DESCRIPTION_VIEW_Y, descriptionTexture.tex.w, visibleHeight,
                  descriptionTexture.tex, 0.0f, sliceTop, 1.0f, sliceBottom, 0xFFFFFFFF, GFX_FILTER_NEAREST);

   int maxScroll = descriptionTexture.tex.h - DESCRIPTION_VIEW_H;
   if (maxScroll <= 0) return;
   uint32_t panel = activeTheme->surface1;
   if (state.descriptionScroll > 0)
      uiFillGradient2V(DESCRIPTION_VIEW_X, DESCRIPTION_VIEW_Y, DESCRIPTION_TEXT_W, DESCRIPTION_FADE_H,
                       panel, uiWithAlpha(panel, 0x00));
   if (state.descriptionScroll < maxScroll)
      uiFillGradient2V(DESCRIPTION_VIEW_X, DESCRIPTION_VIEW_Y + DESCRIPTION_VIEW_H - DESCRIPTION_FADE_H, DESCRIPTION_TEXT_W,
                       DESCRIPTION_FADE_H, uiWithAlpha(panel, 0x00), panel);
   drawScrollBar(DESCRIPTION_PANEL_X + DESCRIPTION_PANEL_W - PANEL_PAD_X - SCROLLBAR_W, DESCRIPTION_VIEW_Y,
                 DESCRIPTION_VIEW_H, state.descriptionScroll, maxScroll, descriptionTexture.tex.h);
}

// The chapter picker on a panel: rows windowed around the selection, the start times in fixed-width digits
// right-aligned in a column of their own, the titles after them. The selected row lies on an accent plate,
// its time in the accent's text colour.
static void drawChapters(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->scrim);

   // window the rows around the selection so long lists stay reachable without a scrollbar
   int rows = state.chapters.count < CHAPTER_VISIBLE_ROWS ? state.chapters.count : CHAPTER_VISIBLE_ROWS;
   int firstRow = state.chapterSelected - rows / 2;
   if (firstRow > state.chapters.count - rows) firstRow = state.chapters.count - rows;
   if (firstRow < 0) firstRow = 0;

   int panelW = state.chapterPanelWidth + 2 * PANEL_PAD_X;
   if (panelW < CHAPTER_PANEL_MIN_W) panelW = CHAPTER_PANEL_MIN_W;
   if (panelW > CHAPTER_PANEL_MAX_W) panelW = CHAPTER_PANEL_MAX_W;
   int panelH = PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP + rows * CHAPTER_ROW_HEIGHT + CHAPTER_LIST_PAD_BOTTOM;
   int panelX = state.screenW / 2 - panelW / 2, panelY = state.screenH / 2 - panelH / 2;
   drawOverlayPanel(panelX, panelY, panelW, panelH, &chaptersHeading, &chapterHints);

   int timeRight = panelX + PANEL_PAD_X + state.chapterTimeWidth;
   int titleX    = timeRight + CHAPTER_TIME_GAP;
   int topY      = panelY + PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP;
   int plateX    = panelX + PANEL_PAD_X - CHAPTER_ROW_INSET;
   int plateW    = panelW - 2 * (PANEL_PAD_X - CHAPTER_ROW_INSET);

   for (int row = 0; row < rows; row++) {
      int index    = firstRow + row;
      int rowY     = topY + row * CHAPTER_ROW_HEIGHT;
      int selected = index == state.chapterSelected;
      if (selected) uiFillRounded(plateX, rowY + 4, plateW, CHAPTER_ROW_HEIGHT - 8, UI_RADIUS_ROW, activeTheme->rowHighlight);
      char timeText[16];
      formatTime(timeText, sizeof timeText, (int)state.chapters.chapters[index].start);
      uiDrawDigits(&totalDigits, timeRight - uiGetDigitsWidth(&totalDigits, timeText),
                   uiTextYForCenter(totalDigits.font, totalDigits.size, rowY, CHAPTER_ROW_HEIGHT), timeText,
                   selected ? activeTheme->accentText : activeTheme->textSecondary);
      // capitals centred by each label's own measured font: a title that fell back to FONT_POP stays level
      // with its Manrope time
      uiDrawLabelAt(&chapterLabels[index], titleX, uiLabelYForCenter(&chapterLabels[index], rowY, CHAPTER_ROW_HEIGHT));
   }
}

// (V3.0.1) the audio track list on a panel like the chapter picker's: rows windowed around the selection, the
// selected one on an accent plate, "Playing" at the right of the track that plays
static void drawAudioPicker(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->scrim);

   int count = state.audioTrackCount;
   int rows = count < CHAPTER_VISIBLE_ROWS ? count : CHAPTER_VISIBLE_ROWS;
   int firstRow = state.audioPickerSelected - rows / 2;
   if (firstRow > count - rows) firstRow = count - rows;
   if (firstRow < 0) firstRow = 0;

   int panelW = state.audioPanelWidth + 2 * PANEL_PAD_X;
   if (panelW < CHAPTER_PANEL_MIN_W) panelW = CHAPTER_PANEL_MIN_W;
   if (panelW > CHAPTER_PANEL_MAX_W) panelW = CHAPTER_PANEL_MAX_W;
   int panelH = PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP + rows * CHAPTER_ROW_HEIGHT + CHAPTER_LIST_PAD_BOTTOM;
   int panelX = state.screenW / 2 - panelW / 2, panelY = state.screenH / 2 - panelH / 2;
   drawOverlayPanel(panelX, panelY, panelW, panelH, &audioTracksHeading, &audioPickerHints);

   int topY   = panelY + PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP;
   int plateX = panelX + PANEL_PAD_X - CHAPTER_ROW_INSET;
   int plateW = panelW - 2 * (PANEL_PAD_X - CHAPTER_ROW_INSET);
   for (int row = 0; row < rows; row++) {
      int index = firstRow + row;
      int rowY  = topY + row * CHAPTER_ROW_HEIGHT;
      if (index == state.audioPickerSelected)
         uiFillRounded(plateX, rowY + 4, plateW, CHAPTER_ROW_HEIGHT - 8, UI_RADIUS_ROW, activeTheme->rowHighlight);
      uiDrawLabelAt(&audioTrackLabels[index], panelX + PANEL_PAD_X,
                    uiLabelYForCenter(&audioTrackLabels[index], rowY, CHAPTER_ROW_HEIGHT));
      if (index == state.audioTrackPick)
         uiDrawLabelAt(&audioOnLabel, panelX + panelW - PANEL_PAD_X - audioOnLabel.tt.tex.w,
                       uiLabelYForCenter(&audioOnLabel, rowY, CHAPTER_ROW_HEIGHT));
   }
}

// The options menu on a panel like the chapter picker's: its page's rows, the selected one on an accent plate.
// (V3.0.3) the subtitle style page: the sample in the style set on a stand-in for the picture, the rows under it
static void drawSubtitleStyle(void)
{
   int panelW = STYLE_PANEL_W;
   int panelH = PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP + STYLE_PREVIEW_H + STYLE_PREVIEW_GAP +
                SUBTITLE_STYLE_FIELDS * CHAPTER_ROW_HEIGHT + CHAPTER_LIST_PAD_BOTTOM;
   int panelX = state.screenW / 2 - panelW / 2, panelY = state.screenH / 2 - panelH / 2;
   drawOverlayPanel(panelX, panelY, panelW, panelH, &styleHeading, &styleHints);

   int previewX = panelX + PANEL_PAD_X, previewY = panelY + PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP;
   int previewW = panelW - 2 * PANEL_PAD_X;
   uiFillRounded(previewX, previewY, previewW, STYLE_PREVIEW_H, UI_RADIUS_ROW, STYLE_PREVIEW_BACKDROP);
   if (stylePreviewLabel.tt.tex.w > 0)
      drawStyledSubtitle(&stylePreviewLabel, previewX + previewW / 2 - stylePreviewLabel.tt.tex.w / 2,
                         previewY + STYLE_PREVIEW_H / 2 - stylePreviewLabel.tt.tex.h / 2);

   int topY   = previewY + STYLE_PREVIEW_H + STYLE_PREVIEW_GAP;
   int plateX = panelX + PANEL_PAD_X - CHAPTER_ROW_INSET;
   int plateW = panelW - 2 * (PANEL_PAD_X - CHAPTER_ROW_INSET);
   for (int row = 0; row < SUBTITLE_STYLE_FIELDS; row++) {
      int rowY = topY + row * CHAPTER_ROW_HEIGHT;
      if (row == state.optionsSelected)
         uiFillRounded(plateX, rowY + 4, plateW, CHAPTER_ROW_HEIGHT - 8, UI_RADIUS_ROW, activeTheme->rowHighlight);
      uiDrawLabelAt(&styleLabels[row], panelX + PANEL_PAD_X, uiLabelYForCenter(&styleLabels[row], rowY, CHAPTER_ROW_HEIGHT));
   }
}

static void drawOptions(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->scrim);
   if (state.optionsLevel == 2) { drawSubtitleStyle(); return; }

   int level = state.optionsLevel;
   int rows = level == 0 ? OPTION_ROWS : state.qualityCount + 1;
   Label *labels = level == 0 ? optionLabels : qualityLabels;
   int panelW = CHAPTER_PANEL_MIN_W;
   int panelH = PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP + rows * CHAPTER_ROW_HEIGHT + CHAPTER_LIST_PAD_BOTTOM;
   int panelX = state.screenW / 2 - panelW / 2, panelY = state.screenH / 2 - panelH / 2;
   drawOverlayPanel(panelX, panelY, panelW, panelH, level == 0 ? &optionsHeading : &qualityHeading, &optionHints);

   int topY   = panelY + PANEL_HEADER_H + CHAPTER_LIST_PAD_TOP;
   int plateX = panelX + PANEL_PAD_X - CHAPTER_ROW_INSET;
   int plateW = panelW - 2 * (PANEL_PAD_X - CHAPTER_ROW_INSET);
   for (int row = 0; row < rows; row++) {
      int rowY = topY + row * CHAPTER_ROW_HEIGHT;
      if (row == state.optionsSelected)
         uiFillRounded(plateX, rowY + 4, plateW, CHAPTER_ROW_HEIGHT - 8, UI_RADIUS_ROW, activeTheme->rowHighlight);
      uiDrawLabelAt(&labels[row], panelX + PANEL_PAD_X, uiLabelYForCenter(&labels[row], rowY, CHAPTER_ROW_HEIGHT));
   }
}

// a brief toast at the top right: under the chips - or under the title plate, when it would reach the plate
static void drawToast(void)
{
   if (state.toastShownUs == 0 || sys_time_get_system_time() - state.toastShownUs >= TOAST_VISIBLE_US) return;
   if (toastLabel.tt.tex.w <= 0) return;
   int x = HUD_RIGHT - uiGetTextBoxWidth(&toastLabel, TOAST_PAD_X);
   int y = x >= titlePlateRight() + TOAST_TITLE_GAP ? TOAST_Y : TOAST_Y_LOW;
   uiDrawTextBox(x, y, TOAST_H, TOAST_PAD_X, TOAST_RADIUS, &toastLabel, activeTheme->panelOnVideo);
}

// The offer panel (Bild 2): the console's Triangle on a disc, "Skip <category>", and under it the category's
// colour and the time left in the segment. On the right, where the eye is not busy with the picture's
// centre. Drawn whenever an offer stands, controls up or not - a skip button that hides with the controls
// is a skip button you miss.
static void drawSkipPrompt(void)
{
   if (state.skipPrompt < 0) return;
   const SponsorSegment *segment = &state.sb.segments[state.skipPrompt];

   char left[16];
   formatTime(left, sizeof left, secondsUp(segment->end - getVideoPositionSeconds(state.player)));
   int subW    = SKIP_SUB_DOT + SKIP_SUB_DOT_GAP + state.skipTimeReserveW + skipSuffixLabel.tt.tex.w;
   int columnW = skipPromptLabel.tt.tex.w > subW ? skipPromptLabel.tt.tex.w : subW;
   int panelW  = SKIP_TEXT_DX + columnW + SKIP_PAD_R;
   int x = HUD_RIGHT - panelW, y = SKIP_Y;

   uiFillRounded(x, y, panelW, SKIP_H, SKIP_RADIUS, activeTheme->panelOnVideo);
   uiDrawNineSlice(UI_TEX_RING_R20_W3, x, y, panelW, SKIP_H, SKIP_RING_SCALE, activeTheme->hintFillOnVideo);

   // (V3.0.0) the triangle as the hint rows draw it: a round chip with a white symbol
   int discX = x + SKIP_PAD_L, discY = y + (SKIP_H - SKIP_DISC_D) / 2;
   uiDrawButtonGlyph(GLYPH_TRIANGLE, discX, discY, SKIP_DISC_D, activeTheme->hintFillOnVideo);

   int textX = x + SKIP_TEXT_DX;
   uiDrawLabelAt(&skipPromptLabel, textX, uiLabelYForBaseline(&skipPromptLabel, y + SKIP_TITLE_BASELINE));
   int subY = uiTextYForBaseline(skipDigits.font, skipDigits.size, y + SKIP_SUB_BASELINE);
   UiTextMetrics metrics = uiGetTextMetrics(skipDigits.font, skipDigits.size);
   uiFillCircleAt(textX + SKIP_SUB_DOT / 2, subY + (metrics.capTop + metrics.baseline) / 2, SKIP_SUB_DOT,
                  getSponsorCategoryColor(segment->category));
   int digitsX = textX + SKIP_SUB_DOT + SKIP_SUB_DOT_GAP;
   uiDrawDigits(&skipDigits, digitsX, subY, left, activeTheme->textSecondary);
   uiDrawLabelAt(&skipSuffixLabel, digitsX + uiGetDigitsWidth(&skipDigits, left),
                 uiLabelYForBaseline(&skipSuffixLabel, y + SKIP_SUB_BASELINE));
}

// an icon with its ink - not its em box - centred on (cx, cy)
static void drawIconInkCentered(Icon *icon, int cx, int cy, uint32_t color)
{
   if (!icon->tex || icon->tex->w <= 0 || icon->tex->h <= 0) return;
   drawIcon(icon, cx - icon->tex->w / 2 - icon->offsetX, cy - icon->tex->h / 2 - icon->offsetY, color);
}

// The volume, for as long as the meter would have shown (2.5 s after the last step): a plate on the left
// with the level as a percentage, a bar filling from the bottom, and the meter's speaker under it (muted at
// 0, low for the bottom half). The percentage is outlined fixed-width digits, so it does not twitch as it
// counts.
static void drawVolume(void)
{
   if (volumeMeter.shownUs == 0 || sys_time_get_system_time() - volumeMeter.shownUs >= VOLUME_VISIBLE_US) return;
   int level = volumeMeter.level;
   int centerX = HUD_X + VOLUME_PLATE_W / 2;
   uiFillRounded(HUD_X, VOLUME_PLATE_Y, VOLUME_PLATE_W, VOLUME_PLATE_H, UI_RADIUS_PANEL, activeTheme->panelOnVideo);

   char percent[8];
   snprintf(percent, sizeof percent, "%d%%", (level * 100 + VOLUME_METER_PILLS / 2) / VOLUME_METER_PILLS);
   uiDrawDigitsOutlined(&timeDigits, centerX - uiGetDigitsWidth(&timeDigits, percent) / 2,
                        uiTextYForCenter(timeDigits.font, timeDigits.size, VOLUME_NUMBER_BOX_Y, VOLUME_NUMBER_BOX_H),
                        percent, activeTheme->textPrimary, activeTheme->gradientBase, TEXT_OUTLINE);

   int barX = centerX - VOLUME_BAR_W / 2, barH = VOLUME_BAR_BOTTOM - VOLUME_BAR_TOP;
   int fillH = barH * level / VOLUME_METER_PILLS;
   uiFillRounded(barX, VOLUME_BAR_TOP, VOLUME_BAR_W, barH, VOLUME_BAR_W / 2, activeTheme->progressTrack);
   if (fillH > 0) uiFillRounded(barX, VOLUME_BAR_BOTTOM - fillH, VOLUME_BAR_W, fillH, VOLUME_BAR_W / 2, activeTheme->accent);

   Icon *speaker = level <= 0 ? &volumeMeter.speakerOff
                 : level * 2 <= VOLUME_METER_PILLS ? &volumeMeter.speakerLow
                 : &volumeMeter.speakerHigh;
   drawIconInkCentered(speaker, centerX, VOLUME_ICON_CY, activeTheme->textPrimary);
}

// (V3.1.1 Test 4) the spinner while the network catches up (updateNetwork): eight dots round the middle of the picture on
// a dark disc, the brightest one a step on every NET_SPIN_STEP_US, the ones behind it fading
#define NET_SPIN_STEP_US 110000ull
#define NET_SPIN_DOT     14
#define NET_SPIN_DISC    120
static void drawNetSpinner(void)
{
   static const int OFFSETS[8][2] = { { 0, -36 }, { 25, -25 }, { 36, 0 }, { 25, 25 }, { 0, 36 }, { -25, 25 }, { -36, 0 },
                                      { -25, -25 } };
   static const uint8_t ALPHAS[8] = { 0xFF, 0xC8, 0x96, 0x6E, 0x50, 0x3C, 0x30, 0x28 };
   int cx = state.screenW / 2, cy = state.screenH / 2;
   int head = (int)((sys_time_get_system_time() / NET_SPIN_STEP_US) % 8);
   uiFillCircleAt(cx, cy, NET_SPIN_DISC, 0x8C000000u);
   for (int i = 0; i < 8; i++) {
      int dot = (head - i + 8) % 8;
      uiFillCircleAt(cx + OFFSETS[dot][0], cy + OFFSETS[dot][1], NET_SPIN_DOT, ((uint32_t)ALPHAS[i] << 24) | 0x00FFFFFFu);
   }
}

// ---- (V3.1.1 Test 7) copy mode, the VP9 project's M4.2 ----
// A 30 fps VP9 picture is drawn from the decoder's buffer once, in the frame that shows it first, and beside that into a
// surface of our own; the presents after it draw the surface, and the player gives the buffer back once that frame has
// flipped (video-player.h isVideoFrameCopyWanted / markVideoFrameCopied). (V3.1.1 Test 9) Copy ahead (vp9-display=ahead):
// a picture is copied at the first present after it came, while it is still to come - when it is due its surface is
// drawn -, into one of COPY_SURFACES_AHEAD surfaces instead of two. A copy goes into a surface no picture of the player's
// ring is in (getVideoCopySurfacesHeld: ready, on screen, leaving it) and that every frame which drew it has flipped past.
// The surfaces are made once for the screen's stay, at the first copy's letterbox, and drawn into the letterbox of the
// moment (another stream of the video may round to a pixel more or less). The first copies of every player, and every
// COPY_CHECK_EVERY-th after them, are checked: points of the picture read on the PPU at the copy and converted as the
// shader does, against the surface once that frame has flipped - the copy is what is on screen, and nobody watches the
// screen during a bench. Never with the display shared with TEE VP9's RSX part (gfx-share): its rules are its own.
#define COPY_SURFACES_COPY  2
#define COPY_SURFACES_AHEAD 6   // 8100 KB each at 1080p: 47 MB of the 220 MB of VRAM free while a 4K video plays
#define COPY_SURFACES_MAX   6
#define COPY_VRAM_SPARE     (16u * 1024 * 1024)   // (V4.0.4 Test 2) left for labels, the description, the menus' textures
#define COPY_CHECK_FIRST  3
#define COPY_CHECK_EVERY  600
#define COPY_CHECK_POINTS 9
#define COPY_CHECK_SLACK  8   // a channel may differ this much: the RSX filters with 8-bit weights, the PPU in floats
static struct {
   GfxRenderTarget surface[COPY_SURFACES_MAX];
   int      made;              // how many there are (COPY_SURFACES_COPY or _AHEAD), 0: none yet
   int      w, h;              // the size they were made for (the first copy's letterbox)
   uint32_t lastFlip[COPY_SURFACES_MAX];   // the flip of the last frame that drew or wrote each one
   uint32_t writes[COPY_SURFACES_MAX];     // the copies made into each one (the check's guard)
   uint64_t surfacePts[COPY_SURFACES_MAX]; // (V3.1.1 Test 9) the time stamp of the picture copied into each one last
   uint32_t stayCopies, drawnFromCopy, wrongCopy;   // ... in the screen's stay: copies, presents that drew one, and of
                                                    // them those whose surface held another picture (the log's check)
   int      failed;            // they could not be made: the picture is drawn from the planes for the rest of the stay
   const VideoPlayer *player;  // the player the copies belong to
   uint32_t copies;            // ... and how many it made
   int      checkArmed, checkSurface;
   uint32_t checkFlip, checkCopy, checkWrites;
   int      checkX[COPY_CHECK_POINTS], checkY[COPY_CHECK_POINTS];
   uint8_t  checkRgb[COPY_CHECK_POINTS][3];
   int      checksDone, checksFailed;
} copyView;

// a plane's value (0 - 1) at a normalised point, bilinear as the RSX filters: texel centres at .5, the edges clamped
static float copyPlaneSample(const uint8_t *plane, int pitch, int w, int h, float u, float v)
{
   float s = u * (float)w - 0.5f, t = v * (float)h - 0.5f;
   int i0 = (int)(s + 1.0f) - 1, j0 = (int)(t + 1.0f) - 1;   // floor, for s, t > -1
   float fs = s - (float)i0, ft = t - (float)j0;
   int i1 = i0 + 1, j1 = j0 + 1;
   if (i0 < 0) i0 = 0;
   if (j0 < 0) j0 = 0;
   if (i1 > w - 1) i1 = w - 1;
   if (j1 > h - 1) j1 = h - 1;
   if (i0 > w - 1) i0 = w - 1;
   if (j0 > h - 1) j0 = h - 1;
   float a = plane[j0 * pitch + i0], b = plane[j0 * pitch + i1], c = plane[j1 * pitch + i0], d = plane[j1 * pitch + i1];
   return ((a * (1.0f - fs) + b * fs) * (1.0f - ft) + (c * (1.0f - fs) + d * fs) * ft) / 255.0f;
}

// what the shader (fpshader-yuv.cg) writes for pixel (px, py) of a w x h surface the picture fills
static void copyCheckExpect(const GfxYuvPlanes *p, int w, int h, int px, int py, uint8_t rgb[3])
{
   float fx = ((float)px + 0.5f) / (float)w, fy = ((float)py + 0.5f) / (float)h;
   float u = ((float)p->left + fx * (float)p->width) / (float)p->planeW;
   float v = ((float)p->top + fy * (float)p->height) / (float)p->planeH;
   float uc = u * (float)p->planeW / (2.0f * (float)p->planeWC) + ((float)p->leftC - (float)p->left * 0.5f) / (float)p->planeWC;
   float vc = v * (float)p->planeH / (2.0f * (float)p->planeHC) + ((float)p->topC - (float)p->top * 0.5f) / (float)p->planeHC;
   float y = (copyPlaneSample(p->y, p->pitchY, p->planeW, p->planeH, u, v) - 0.0625f) * 1.1644f;
   float cu = copyPlaneSample(p->u, p->pitchC, p->planeWC, p->planeHC, uc, vc) - 0.5f;
   float cv = copyPlaneSample(p->v, p->pitchC, p->planeWC, p->planeHC, uc, vc) - 0.5f;
   float c[3] = { y + 1.7928f * cv, y - 0.2132f * cu - 0.5329f * cv, y + 2.1124f * cu };
   for (int k = 0; k < 3; k++) {
      float x = c[k] < 0.0f ? 0.0f : c[k] > 1.0f ? 1.0f : c[k];
      rgb[k] = (uint8_t)(x * 255.0f + 0.5f);
   }
}

// the points of the copy just made into surface k, and what they should hold, for copyCheckRun after its flip
static void copyCheckArm(const GfxYuvPlanes *p, int k)
{
   static const int AT[3] = { 17, 50, 83 };   // percent across and down
   int n = 0;
   for (int a = 0; a < 3; a++)
      for (int b = 0; b < 3; b++, n++) {
         copyView.checkX[n] = copyView.w * AT[a] / 100;
         copyView.checkY[n] = copyView.h * AT[b] / 100;
         copyCheckExpect(p, copyView.w, copyView.h, copyView.checkX[n], copyView.checkY[n], copyView.checkRgb[n]);
      }
   copyView.checkArmed = 1;
   copyView.checkSurface = k;
   copyView.checkFlip = getGfxNextFlipId();
   copyView.checkCopy = copyView.copies;
   copyView.checkWrites = copyView.writes[k];
}

// at a present after the copy's frame has flipped: the surface's pixels against the picture's, to the log
static void copyCheckRun(void)
{
   if (!copyView.checkArmed || (int32_t)(getGfxFlipsDone() - copyView.checkFlip) < 0) return;
   copyView.checkArmed = 0;
   if (copyView.writes[copyView.checkSurface] != copyView.checkWrites) return;   // written again since: nothing to compare
   const GfxTexture *tex = &copyView.surface[copyView.checkSurface].tex;
   const uint8_t *base = getGfxTexturePixels(tex);
   if (!base) return;
   int within = 0, worst = 0, worstPoint = -1;
   uint32_t worstWord = 0;
   for (int n = 0; n < COPY_CHECK_POINTS; n++) {
      const uint8_t *px = base + (size_t)copyView.checkY[n] * (size_t)tex->pitch + (size_t)copyView.checkX[n] * 4;
      int diff = 0;
      for (int k = 0; k < 3; k++) {   // A8R8G8B8: alpha, red, green, blue in memory
         int d = (int)px[1 + k] - (int)copyView.checkRgb[n][k];
         if (d < 0) d = -d;
         if (d > diff) diff = d;
      }
      if (diff <= COPY_CHECK_SLACK) within++;
      if (diff > worst) {
         worst = diff;
         worstPoint = n;
         worstWord = ((uint32_t)px[0] << 24) | ((uint32_t)px[1] << 16) | ((uint32_t)px[2] << 8) | px[3];
      }
   }
   copyView.checksDone++;
   if (within < COPY_CHECK_POINTS) copyView.checksFailed++;
   if (within == COPY_CHECK_POINTS)
      logInfo("[play] copy check, copy %u: %d of %d points as the picture (largest difference %d) - checks %d, failed %d\n",
              copyView.checkCopy, within, COPY_CHECK_POINTS, worst, copyView.checksDone, copyView.checksFailed);
   else
      logWarn("[play] copy check, copy %u: %d of %d points as the picture - at (%d, %d) the surface holds %08x, the picture "
              "%02x%02x%02x (difference %d) - checks %d, failed %d\n", copyView.checkCopy, within, COPY_CHECK_POINTS,
              copyView.checkX[worstPoint], copyView.checkY[worstPoint], (unsigned)worstWord, copyView.checkRgb[worstPoint][0],
              copyView.checkRgb[worstPoint][1], copyView.checkRgb[worstPoint][2], worst, copyView.checksDone,
              copyView.checksFailed);
}

// (V4.0.4 Test 2) n pixels of the 1920 x 1080 canvas in the screen's own, where those are more (TEE's HDMI mod)
static int screenPixels(int n)
{
   int out = getGfxOutputWidth();
   return out > state.screenW ? (n * out + state.screenW / 2) / state.screenW : n;
}

// the surfaces, made at the first copy of the screen's stay for a picture drawn w x h: COPY_SURFACES_AHEAD of them to copy
// ahead, else COPY_SURFACES_COPY. 0: none - the picture is drawn from its planes. (V4.0.4 Test 2) They hold the picture in
// the screen's pixels: in 4K one of 1920 x 1080 would throw three of four away. There each takes 32 MB, so there are as
// many as leave COPY_VRAM_SPARE for the rest, from two on
static int copySurfacesFor(int w, int h, int ahead)
{
   if (copyView.failed) return 0;
   if (copyView.made) return 1;
   w = screenPixels(w);
   h = screenPixels(h);
   int want = ahead ? COPY_SURFACES_AHEAD : COPY_SURFACES_COPY;
   size_t each = (((size_t)w * 4 + 63) & ~(size_t)63) * (size_t)h, room = getFreeVram();
   int fit = room > COPY_VRAM_SPARE ? (int)((room - COPY_VRAM_SPARE) / each) : 0;
   if (want > fit && fit >= 2) want = fit;
   for (int k = 0; k < want; k++) {
      if (createGfxRenderTarget(&copyView.surface[k], w, h) == 0) continue;
      if (k >= 2) { want = k; break; }   // (the free VRAM lies in pieces: fewer will do)
      for (int j = 0; j < k; j++) freeGfxRenderTarget(&copyView.surface[j]);   // (made just now: nothing reads them)
      copyView.failed = 1;
      logWarn("[play] copy mode: no VRAM for %d %dx%d surfaces - the picture is drawn from the decoder's buffer\n", want, w,
              h);
      return 0;
   }
   copyView.made = want;
   copyView.w = w;
   copyView.h = h;
   for (int k = 0; k < want; k++) { copyView.lastFlip[k] = getGfxFlipsDone(); copyView.writes[k] = 0; }
   logInfo("[play] copy mode%s: %d %dx%d surfaces, %d KB of VRAM each\n", ahead ? " ahead" : "", want, w, h,
           copyView.surface[0].tex.pitch * h / 1024);
   return 1;
}

// (V3.1.1 Test 9) a surface a copy may go into: no picture of the player's is in it, and every frame that drew it has
// flipped. -1: none
static int copyFreeSurface(VideoPlayer *player)
{
   uint32_t held = getVideoCopySurfacesHeld(player), done = getGfxFlipsDone();
   for (int k = 0; k < copyView.made; k++)
      if (!(held & (1u << k)) && (int32_t)(done - copyView.lastFlip[k]) >= 0) return k;
   return -1;
}

// the picture of these planes (time stamp pts) into a free surface, in the frame being drawn: the surface's number, -1
// when not copied
static int copyIntoSurface(VideoPlayer *player, const GfxYuvPlanes *planes, uint64_t pts, int w, int h, int ahead)
{
   if (isGfxShared() || !copySurfacesFor(w, h, ahead)) return -1;
   int k = copyFreeSurface(player);
   if (k < 0) return -1;
   beginGfxRenderTarget(&copyView.surface[k]);
   drawGfxYuvPlanes(0, 0, copyView.w, copyView.h, planes);
   endGfxRenderTarget();
   copyView.lastFlip[k] = getGfxNextFlipId();
   copyView.writes[k]++;
   copyView.surfacePts[k] = pts;
   copyView.copies++;
   copyView.stayCopies++;
   if (copyView.copies <= COPY_CHECK_FIRST || copyView.copies % COPY_CHECK_EVERY == 0) copyCheckArm(planes, k);
   return k;
}

// the screen is done with the surfaces (termPlay, after finishGfx)
static void freeCopySurfaces(void)
{
   if (copyView.stayCopies)   // (V3.1.1 Test 9)
      logInfo("[play] copy mode: %u copies, %u presents drew a copy, %u of them another picture's - checks %d, failed %d\n",
              copyView.stayCopies, copyView.drawnFromCopy, copyView.wrongCopy, copyView.checksDone, copyView.checksFailed);
   copyView.stayCopies = copyView.drawnFromCopy = copyView.wrongCopy = 0;
   copyView.checksDone = copyView.checksFailed = 0;
   for (int k = 0; k < COPY_SURFACES_MAX; k++)
      if (copyView.surface[k].tex.offset) freeGfxRenderTarget(&copyView.surface[k]);
   copyView.made = 0;
   copyView.failed = 0;
   copyView.checkArmed = 0;
   copyView.player = NULL;
}

static void drawPlay(void)
{
   fillGfxRectangle(0, 0, state.screenW, state.screenH, activeTheme->letterbox);   // letterbox bars read as black, not the app background

   const uint8_t *frame = NULL;
   if (state.player) {
      // (V3.1.1 Test 7) copy mode: a new player's pictures are not in the surfaces; a check under way is looked at
      if (copyView.player != state.player) {
         copyView.player = state.player;
         copyView.copies = 0;
         copyView.checkArmed = 0;
      }
      copyCheckRun();
      int w, h;
      frame = getVideoFrame(state.player, &w, &h);
      if (frame) {
         if (!state.firstFrameSeen) showControls();   // bring up the HUD as playback starts; it auto-hides as usual
         if (!state.firstFrameSeen) state.firstFrameUs = sys_time_get_system_time();   // (V3.1.1 Test 7)
         state.firstFrameSeen = 1;
         // a live player's first picture: its pts is where the segment it began with starts (livePositionSq);
         // opened at the edge, how far behind the newest moment it plays is what counts as live from now on
         if (state.isLive && !state.liveAnchored) {
            state.liveFirstPtsNs = getVideoPositionNs(state.player);
            state.liveAnchored = 1;
            if (state.liveOpenedAtEdge) {
               state.liveLatencySec = (float)((liveEdgeNow() + 1.0 - (double)state.liveFirstSq) * state.liveSegmentSec);
               // whole milliseconds: the app's printf has no floating point (a %f printed nothing, and the
               // number after it went wrong - "sq 0" in Test9's log)
               logInfo("[yt] live: playing %d ms behind the newest segment's end, from sq %ld\n",
                       (int)(state.liveLatencySec * 1000.0f), state.liveFirstSq);
            }
         }
         int dx, dy, dw, dh;
         getGfxLetterboxRect(w, h, &dx, &dy, &dw, &dh);
         // drawn where the decoder put it: a packed H.264 frame, or a VP9 picture in the decoder's own buffer
         VideoFrameLayout layout;
         int drawable = getVideoFrameLayout(state.player, &layout);
         int copyMode = isVideoFrameCopyWanted(state.player);   // (V3.1.1 Test 7) 1 copy, (Test 9) 2 copy ahead
         if (drawable == 1) {
            GfxYuvPlanes planes = { layout.y, layout.u, layout.v, layout.pitchY, layout.pitchC, layout.planeW, layout.planeH,
                                    layout.planeWC, layout.planeHC, layout.left, layout.top, layout.width, layout.height,
                                    layout.leftC, layout.topC };
            drawGfxYuvPlanes(dx, dy, dw, dh, &planes);
            // (V3.1.1 Test 7) copy mode: and into a surface of our own - the presents after this one draw that, and the
            // decoder has the buffer back once this frame has flipped
            if (copyMode) {
               int k = copyIntoSurface(state.player, &planes, layout.pts, dw, dh, copyMode == 2);
               if (k >= 0) markVideoFrameCopied(state.player, layout.pts, k);
            }
         } else if (drawable == 2 && layout.surface >= 0 && layout.surface < copyView.made) {   // the picture, from its copy
            drawGfxTexture(dx, dy, dw, dh, copyView.surface[layout.surface].tex, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu,
                           GFX_FILTER_NEAREST);
            copyView.lastFlip[layout.surface] = getGfxNextFlipId();
            // (V3.1.1 Test 9) the surface holds the picture the player shows - copied ahead, pictures and surfaces are many
            copyView.drawnFromCopy++;
            if (copyView.surfacePts[layout.surface] != layout.pts && ++copyView.wrongCopy <= 5)
               logWarn("[play] copy mode: surface %d holds the picture of %u ms, the player shows the one of %u ms\n",
                       layout.surface, (unsigned)(copyView.surfacePts[layout.surface] / 1000000ull),
                       (unsigned)(layout.pts / 1000000ull));
         }
         // (V3.1.1 Test 9) copy ahead: the next picture to come into a free surface now - its buffer goes back after this
         // frame's flip, long before it is due
         // (V4.0.4 Test 2) Up to two where a present is as long as a picture (24 Hz): one would only make up for the one shown,
         // and the pictures ahead that a big key frame used up would never come back
         if (copyMode == 2) {
            int milliHz = getGfxRefreshMilliHz();
            for (int n = milliHz > 0 && milliHz <= 30500 ? 2 : 1; n > 0; n--) {
               VideoFrameLayout next;
               if (!getVideoFrameToCopy(state.player, &next)) break;
               GfxYuvPlanes nextPlanes = { next.y, next.u, next.v, next.pitchY, next.pitchC, next.planeW, next.planeH,
                                           next.planeWC, next.planeHC, next.left, next.top, next.width, next.height,
                                           next.leftC, next.topC };
               int k = copyIntoSurface(state.player, &nextPlanes, next.pts, dw, dh, 1);
               if (k < 0) break;
               markVideoFrameCopied(state.player, next.pts, k);
            }
         }
      }
      measureFps(frame);
      int overlayUp = state.chaptersVisible || state.descriptionVisible || state.optionsVisible ||   // a full-screen overlay
                      state.audioPickerVisible;                                                     // hides the HUD noise
      int hudUp = state.stage == STAGE_PLAYING && controlsVisible() && !overlayUp;   // live too: title, chips, LIVE
      if (state.netBuffering && state.stage == STAGE_PLAYING && !overlayUp) drawNetSpinner();   // (V3.1.1 Test 4)
      if (hudUp) drawHud();
      if (state.showStats && frame) { updateStatLabels(); drawStatsOverlay(); }   // over the HUD's gradient
      if (state.stage == STAGE_PLAYING && !overlayUp) { drawSubtitle(hudUp); drawSkipPrompt(); drawToast(); drawVolume(); }
      if (state.chaptersVisible) drawChapters();
      if (state.optionsVisible) drawOptions();
      if (state.audioPickerVisible) drawAudioPicker();
      if (state.descriptionVisible) drawDescription();
   }

   // until the first frame is presented (open, then the async resume seek's reload) keep the loading
   // status up instead of a black screen; with no player this shows the failure message.
   if (!state.firstFrameSeen) {
      // (V4.0.2) a failure reason of several lines (showFailText) is centred as a block: half of the lines past the
      // first go above the one-line centre
      int y = uiLabelYForCenter(&statusLabel, 0, state.screenH);
      int extra = statusLabel.tt.tex.h - uiGetTextMetrics(statusLabel.font, statusLabel.size).texH;
      if (extra > 0) y -= extra / 2;
      drawLabelAt(&statusLabel, state.screenW / 2 - statusLabel.tt.tex.w / 2, y);
   }
}

static void termPlay(void)
{
   // (V4.0.2) an age-restricted video's worker may be in its minute of QuickJS or the ads' seconds: both end now
   state.leaving = 1;
   if (state.threadActive) stopResolve();
   if (state.threadActive) { joinThread(state.workerTid); state.threadActive = 0; }
   if (state.sbThreadActive) { joinThread(state.sbWorkerTid); state.sbThreadActive = 0; }   // usually already done
   if (state.subThreadActive) {   // (V3.0.3) a translation would go on to the end of the track: stop it
      state.subtitleTranslation.cancel = 1;
      joinThread(state.subWorkerTid);
      state.subThreadActive = 0;
   }
   if (state.chThreadActive) { joinThread(state.chWorkerTid); state.chThreadActive = 0; }
   free(state.subtitleTrack);
   state.subtitleTrack = NULL;
   // save the resume position on the way out; a finished video is saved as 0 so it restarts next time.
   // only once a frame has actually played: a failed open or a resume seek that never landed must not
   // clobber a good saved position with 0. storage ignores non-id keys, so typed urls no-op.
   // an ended live stream keeps its place like a video (the worker picks it up again). (V3.1.0 Test 3) A bench run keeps
   // nothing: the video was played for numbers, not watched
   if (state.player && state.firstFrameSeen && (!state.isLive || state.liveEnded) && !isBenchPlay())
      setWatchedPosition(requestedInput, isVideoEnded(state.player) ? 0 : (int)timelinePosition());
   if (state.player || state.pendingPlayer) finishGfx();   // RSX may still be sampling a frame buffer
   freeCopySurfaces();   // (V3.1.1 Test 7) ... or a copy of one: after finishGfx nothing reads them
   if (state.player) { destroyVideoPlayer(state.player); state.player = NULL; }
   if (state.pendingPlayer) { destroyVideoPlayer(state.pendingPlayer); state.pendingPlayer = NULL; }
   freeLabel(&statusLabel);
   for (int i = 0; i < STAT_LINES; i++) freeLabel(&statLabels[i]);
   uiFreeDigits(&timeDigits);
   uiFreeDigits(&totalDigits);
   uiFreeDigits(&skipDigits);
   freeLabel(&toastLabel);
   freeLabel(&skipPromptLabel);
   freeLabel(&skipSuffixLabel);
   freeLabel(&titleLabel);
   freeLabel(&channelLabel);
   freeLabel(&metaDotLabel);
   freeLabel(&viewsLabel);
   freeLabel(&qualityLabel);
   freeLabel(&audioNameLabel);
   freeLabel(&audioCountLabel);
   freeLabel(&subtitleLabel);
   freeLabel(&stylePreviewLabel);   // (V3.0.3) and the style page's
   freeLabel(&styleHeading);
   for (int i = 0; i < SUBTITLE_STYLE_FIELDS; i++) freeLabel(&styleLabels[i]);
   uiTermHints(&styleHints);
   subtitleLabelSize = 0;
   saveSubtitleStyle();             // a style page left by the player closing: saved all the same
   freeLabel(&subsHudLabel);
   freeLabel(&chapterNameLabel);
   freeLabel(&chapterInfoLabel);
   freeLabel(&liveLabel);
   for (int i = 0; i < SPONSOR_CATEGORY_COUNT; i++) freeLabel(&legendLabels[i]);   // unused ones are empty
   for (int i = 0; i < MAX_CHAPTERS; i++) freeLabel(&chapterLabels[i]);
   freeLabel(&descriptionHeading);
   freeLabel(&chaptersHeading);
   freeLabel(&optionsHeading);
   freeLabel(&qualityHeading);
   for (int i = 0; i < OPTION_ROWS; i++) freeLabel(&optionLabels[i]);
   for (int i = 0; i < MAX_QUALITY_CHOICES + 1; i++) freeLabel(&qualityLabels[i]);
   freeLabel(&audioTracksHeading);
   freeLabel(&audioOnLabel);
   for (int i = 0; i < MAX_AUDIO_TRACKS; i++) freeLabel(&audioTrackLabels[i]);
   uiTermHints(&hudHints);
   uiTermHints(&audioPickerHints);
   uiTermHints(&descriptionHints);
   uiTermHints(&chapterHints);
   // (V3.1.1 Test 11) the options menu's row too: initPlay makes its captions anew for every video (uiInitHints clears
   // the row), and since V1.1 their textures stayed - about 34 KB of VRAM a video on TEE's console
   uiTermHints(&optionHints);
   freeVolumeMeter(&volumeMeter);
   freeTextTexture(&descriptionTexture);
   // no closeFont: the fonts are the app's shared ones, and closing one would blank every label on every
   // screen still using it (ui-fonts.h)
   // (V4.0.4 Test 2) the lists are shown in 1080p60 again - unless autoplay goes on (the next video decides), or the app
   // ends (the XMB sets its own mode)
   if (!hiresKept && !appExitRequested) leaveHires();
   hiresKept = 0;
}

// (V3.1.0 Test 3) what the bench reads of the screen (bench.h)
VideoPlayer *getPlayScreenPlayer(void) { return state.player; }
int hasPlayScreenPicture(void) { return state.firstFrameSeen; }
int hasPlayScreenFailed(void) { return state.stage == STAGE_FAILED; }

Screen playScreen = { initPlay, NULL, updatePlay, drawPlay, NULL, termPlay, SCREEN_TERMINATED };

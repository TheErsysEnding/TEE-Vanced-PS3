#pragma once

// downloads - background video downloads. R3 on a list page or a search result queues a video; a single
// low-priority worker drains the queue one at a time, remuxing the same H.264 + AAC streams the player would
// show into one .mp4, then handing it to video-export so it turns up in the XMB's Video column. The active
// download's progress shows as an Ember chip on the browse screens, inside the TV's safe area: by default
// bottom-right, just above their hint row, or wherever a screen puts it with drawDownloadOverlayAt.
// Everything runs off the UI thread; the queue is cancelled and cleared on app exit.

#include "extractor.h"   // SearchResult
#include "ui-draw.h"     // UiAlign

#define DOWNLOAD_OVERLAY_H 44   // the chip's height: a pill, as tall as the Ember filter chips (Bild 6)

// set up the worker state + overlay; call after initUiFonts (the overlay's labels use the shared fonts),
// after initIconFont (its download icon) and after initGfx (its percent digits are textures)
void initDownloads(void);
void shutdownDownloads(void);   // cancel + clear the queue, join the worker, free the overlay; call at exit

void enqueueDownload(const SearchResult *item);   // add a video to the download queue (spawns the worker if idle)

// (V3.0.0) in which form a video is downloaded (the R3 page, download-choice.h). Keep the numbers: a job file keeps
// them (quality=, an interrupted download starts again in its form). (Test 34) The page lists its rows in an order of
// its own (2160p first), and settings.txt's download-quality= is a word (2160, 1440, 1080, xmb).
typedef enum {
   DOWNLOAD_1440P,      // 1440p60 VP9 (+ Opus) for the app's Downloads page; a video without it gets DOWNLOAD_1080P60
   DOWNLOAD_1080P60,    // 1080p60 H.264 (+ AAC) for the Downloads page (the TEE Decoder plays it)
   DOWNLOAD_XMB,        // the MP4 the XMB's own player keeps up with (1080p30 / 720p60), into its Video column
   DOWNLOAD_2160P,      // (V3.1.1 Test 34) 2160p VP9 (+ Opus) for the Downloads page; a video without it gets 1440p's
   DOWNLOAD_480P,       // (Test 35) 480p H.264 (+ AAC) for the Downloads page, at up to 30 fps: the smallest file
   DOWNLOAD_XMB_480P,   // (Test 35) the XMB's MP4 in 480p, at up to 30 fps
   DOWNLOAD_XMB_720P,   // (V4.0.3) the XMB's MP4 in 720p: 720p30, or 720p60 for a 60-fps video
   DOWNLOAD_XMB_SOUND,  // (V4.0.3) the sound alone, YouTube's AAC as it is in an M4A, into the XMB's Music column
   DOWNLOAD_APP_FORMAT, // (V4.0.3 Test 3) one of YouTube's video streams, picked on the R3 page, for the Downloads page
   DOWNLOAD_QUALITY_COUNT
} DownloadQuality;
// (Test 35) the forms that go to the XMB (V4.0.3: four)
static inline int isXmbQuality(int quality)
{
   return quality == DOWNLOAD_XMB || quality == DOWNLOAD_XMB_480P || quality == DOWNLOAD_XMB_720P || quality == DOWNLOAD_XMB_SOUND;
}
void enqueueDownloadAs(const SearchResult *item, DownloadQuality quality);

// (V4.0.3 Test 3) the R3 page lists the video streams YouTube offers for a video that the app plays - H.264 up to 1080p,
// VP9 above, each size and frame rate once - and the one picked is downloaded as it is (DOWNLOAD_APP_FORMAT). Its size
// and rate are kept with the job: what the Downloads page shows, and what stands in for it should YouTube no longer
// offer that itag when the download begins (the nearest of the same codec at or below it).
typedef struct { int itag, width, height, fps, isVp9; } DownloadFormat;
int  isAppDownloadFormat(const StreamFormat *format);   // 1 for a stream the page lists
void enqueueDownloadFormat(const SearchResult *item, const DownloadFormat *format);

// The app's downloads: one folder each under getDownloadsDir(), the streams as YouTube served them (no remux: the
// player reads WebM and MP4 alike) and an info.txt, written last, which makes the folder count.
#define LOCAL_INPUT_PREFIX "local:"   // playVideo("local:<videoId>") plays a download (extractors/local.c)
typedef struct {
   char title[160], channel[48], videoId[16], duration[12], date[16];
   int  width, height, fps, itag, isVp9;
   long long bytes;
   long long time;                   // when it finished (the console clock), for the newest-first order
   char videoPath[160], audioPath[160];
} DownloadInfo;
const char *getDownloadsDir(void);
int  readDownloadInfo(const char *videoId, DownloadInfo *out);   // 0 when the download is complete on disk
int  listDownloads(SearchResults *out);                          // newest first; the count (0 = none)
int  deleteDownload(const char *videoId);                        // 0 when its folder is gone
unsigned getDownloadsRevision(void);                             // moves when a download lands or is deleted

// (V3.0.0) downloads that never finished. Every download asked for leaves a job.txt in its folder from the moment
// it is queued until it is done, so one that a power cut, a crash or leaving the app cut short - or that was still
// waiting in the queue - is still there at the next start. Call these at start-up, before anything is queued.
// The count of such jobs (0 = none), and the first one's title for the question.
int  findInterruptedDownloads(char *firstTitle, int titleCap);
void restartInterruptedDownloads(void);   // queue each one again (from the start, in the form it was asked for)
void deleteInterruptedDownloads(void);    // throw them away, half-written files and all

// (V3.0.0) a download of the app's own moved into the XMB's Video column: its H.264 streams remuxed into one MP4
// where the XMB's player keeps up with them (30 fps, or 720p and below), else the XMB's MP4 downloaded afresh
// (VP9 and 1080p60 do not play there). Once the XMB has it, the app's copy is deleted - the app does not see what the
// system took. 0 when it was queued.
int  moveDownloadToXmb(const char *videoId);
// (V3.1.1 Test 36) the bench's xmb-export=: an MP4 with its H.264 and its AAC remuxed as the XMB's downloads are ("x" in
// front of its name, in the staging folder), then handed to the XMB under title. Blocks while it remuxes. 0 when queued.
int  remuxFileForXmb(const char *path, const char *title);

void updateDownloadOverlay(void);         // refresh the "Downloading ..." label; call each frame in a screen update
// draws it bottom-right, above the hint row (UI_HINTS_BOTTOM_Y), if a download is active; call in a screen draw
void drawDownloadOverlay(int screenWidth);
// (V3.0.0) only the last download's result - "Downloaded ..." / "Download failed at 90%: ..." - for a few seconds from
// the first time it is drawn, placed as drawDownloadOverlayAt places its chip: for a screen that shows the running
// download elsewhere (Home: in the rail). Nothing otherwise.
void drawDownloadResultAt(int x, int y, UiAlign align);
// The same chip with its top at y and its left edge, middle or right edge at x (align), for a screen whose
// content reaches down to its hint row - the search results run to just above it. Draws nothing while no
// download is running.
void drawDownloadOverlayAt(int x, int y, UiAlign align);
// the chip's width as it would be drawn now, 0 while no download is running
int  getDownloadOverlayWidth(void);

// (V3.0.0) for the rail's download indicator: 1 while downloads run or wait, with the running one's place in
// this batch (*index of *total - "1/10"; the batch starts over once the queue has run empty) and its percent
int  getDownloadStatus(int *index, int *total, int *percent);
// (V3.0.0) the Downloads page lists the app's own downloads still on their way too (listDownloads, at the top,
// SearchResult.downloadState): 1 while this one downloads (*percent), 2 while it waits in the queue, 0 otherwise
int  getDownloadProgress(const char *videoId, int *percent);
// (V3.0.0) stops a download of the app's own that runs or waits, and throws its half-written files away (an earlier
// complete copy of the same video stays). 0 when there was one.
int  cancelDownload(const char *videoId);

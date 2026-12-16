// video-export - registers finished downloads with the system's video database (see video-export.h).
// (V4.0.3) and an M4A with its music database: each kind has its own utility, initialized for a run of files of that
// kind and finalized before the other kind's run begins.

#include "video-export.h"
#include "app-paths.h"

#include "thread.h"             // lwmutex
#include "path.h"               // getParentPath / getBaseName
#include "string-utilities.h"   // strCopy / truncateUtf8
#include "vfs.h"                // MAX_PATH_LEN
#include "dbg.h"

#include <cell/sysmodule.h>
#include <sysutil/sysutil_common.h>   // cellSysutilCheckCallback
#include <sysutil/sysutil_video_export.h>
#include <sysutil/sysutil_music_export.h>   // (V4.0.3) the Music column
#include <sysutil/sysutil_gamecontent.h>
#include <string.h>                   // (Test 36) strncmp: the /app_home start
#include <stdio.h>                    // ... snprintf

#define MAX_PENDING    8
#define TITLE_MAX      64     // CELL_VIDEO_EXPORT_UTIL_VIDEO_TITLE_MAX_LENGTH, CELL_MUSIC_EXPORT_UTIL_MUSIC_TITLE_MAX_LENGTH
#define ALBUM_TITLE    "TEE Vanced"             // the album the XMB groups these under (Test 35: was "Yo! Player Downloads")
#define SHUTDOWN_WAIT_MS 15000   // cap on how long exit waits for a registration to commit
#define SHUTDOWN_POLL_MS 20
#define FALLBACK_DIR   YO_DATA_DIR "/downloads"   // exports will fail from here; downloads still work

typedef enum { EXPORT_IDLE, EXPORT_INITIALIZING, EXPORT_REGISTERING, EXPORT_FINALIZING } ExportState;

typedef struct { char path[MAX_PATH_LEN]; char title[TITLE_MAX]; char artist[TITLE_MAX]; int music; } PendingExport;

static struct {
   sys_lwmutex_t mutex;         // guards pending[] and count
   PendingExport pending[MAX_PENDING];
   int           count;

   ExportState   state;
   volatile int  finished;      // the sysutil callback fired
   volatile int  result;        // what it reported
   int           activeMusic;   // (V4.0.3) the run under way is the Music column's (cellMusicExport), else the Video column's
   int           musicRetried;  // (V4.0.3) the file in hand was refused once without a genre and is being tried with one
   char          activeName[MAX_PATH_LEN];   // file currently with the system
   char          activeDir[MAX_PATH_LEN];    // ... and its folder
   char          activeTitle[TITLE_MAX];     // its title: the export reads this after the call returns
   char          activeArtist[TITLE_MAX];    // (V4.0.3) an M4A's channel, the same way
   char          stagingDir[MAX_PATH_LEN];   // the directory the export will accept files from
   int           videoReady;    // the video module loaded
   int           musicReady;    // (V4.0.3) the music module loaded
   int           ready;         // either: exporting is possible
} exporter;

// the sysutil pump calls this on the same thread as updateVideoExport, so a plain flag is enough
static void onExportFinished(int result, void *userdata)
{
   (void)userdata;
   exporter.result = result;
   exporter.finished = 1;
}

// the two utilities number their errors alike: 0x8002ca01... for video, 0x8002c601... for music, in the same order
static const char *getExportErrorName(int result)
{
   if (result == CELL_VIDEO_EXPORT_UTIL_RET_OK)     return "ok";
   if (result == CELL_VIDEO_EXPORT_UTIL_RET_CANCEL) return "cancelled";
   unsigned family = (unsigned)result & 0xFFFFFF00u;
   if (family != 0x8002ca00u && family != 0x8002c600u) return "unknown";
   switch ((unsigned)result & 0xFFu) {
      case 0x01: return "busy";
      case 0x02: return "internal";
      case 0x03: return "bad parameter";
      case 0x04: return "hdd access";
      case 0x05: return "database internal";
      case 0x06: return "database register";
      case 0x07: return "set metadata";
      case 0x08: return "flush metadata";
      case 0x09: return "move";
      case 0x0a: return "not initialized";
      default:   return "unknown";
   }
}

static void queueExport(const char *path, const char *title, const char *artist, int music)
{
   if (!path || !path[0]) return;
   if (music ? !exporter.musicReady : !exporter.videoReady) {
      logWarn("[export] the %s export module is not loaded: %s not registered with the xmb\n", music ? "music" : "video",
              getBaseName(path));
      return;
   }

   lock(&exporter.mutex);
   int full = exporter.count >= MAX_PENDING;
   if (!full) {
      PendingExport *item = &exporter.pending[exporter.count++];
      strCopy(item->path, sizeof item->path, path);
      strCopy(item->title, sizeof item->title, title && title[0] ? title : getBaseName(path));
      truncateUtf8(item->title, TITLE_MAX - 1);
      strCopy(item->artist, sizeof item->artist, artist ? artist : "");
      truncateUtf8(item->artist, TITLE_MAX - 1);
      item->music = music;
   }
   unlock(&exporter.mutex);

   if (full) logWarn("[export] queue full, %s not registered with the xmb\n", getBaseName(path));
}

void queueVideoExport(const char *path, const char *title) { queueExport(path, title, NULL, 0); }

void queueMusicExport(const char *path, const char *title, const char *artist) { queueExport(path, title, artist, 1); }

// hand the file in hand to the system (activeDir / activeName): it moves the file out of our folder and into the database
static void registerActiveFile(void)
{
   exporter.finished = 0;
   int rc;
   if (exporter.activeMusic) {
      logInfo("[export] registering music dir='%s' file='%s' title='%s'%s\n", exporter.activeDir, exporter.activeName,
              exporter.activeTitle, exporter.musicRetried ? " (again, with a genre)" : "");
      // the call returns before the export finishes, so everything it points at has to outlive this function
      static CellMusicExportSetParam param;
      memset(&param, 0, sizeof param);
      param.title        = exporter.activeTitle;
      param.game_title   = (char *)ALBUM_TITLE;
      param.artist       = exporter.activeArtist[0] ? exporter.activeArtist : NULL;
      param.genre        = exporter.musicRetried ? (char *)"" : NULL;
      param.game_comment = NULL;
      rc = cellMusicExportFromFile(exporter.activeDir, exporter.activeName, &param, onExportFinished, NULL);
   } else {
      logInfo("[export] registering dir='%s' file='%s' title='%s'\n", exporter.activeDir, exporter.activeName, exporter.activeTitle);
      static CellVideoExportSetParam param;
      memset(&param, 0, sizeof param);
      param.title        = exporter.activeTitle;
      param.game_title   = (char *)ALBUM_TITLE;
      param.game_comment = NULL;
      param.editable     = 1;
      param.reserved2    = NULL;
      rc = cellVideoExportFromFile(exporter.activeDir, exporter.activeName, &param, onExportFinished, NULL);
   }
   if (rc < 0) {
      logError("[export] %s rejected, rc=0x%x (%s)\n", exporter.activeName, rc, getExportErrorName(rc));
      exporter.finished = 1;
      exporter.result = rc;
   }
   exporter.state = EXPORT_REGISTERING;
}

static void registerNextFile(void)
{
   lock(&exporter.mutex);
   getParentPath(exporter.pending[0].path, exporter.activeDir, sizeof exporter.activeDir);
   strCopy(exporter.activeName, sizeof exporter.activeName, getBaseName(exporter.pending[0].path));
   strCopy(exporter.activeTitle, sizeof exporter.activeTitle, exporter.pending[0].title);
   strCopy(exporter.activeArtist, sizeof exporter.activeArtist, exporter.pending[0].artist);
   unlock(&exporter.mutex);
   exporter.musicRetried = 0;
   registerActiveFile();
}

static void dropQueueHead(void)
{
   lock(&exporter.mutex);
   for (int i = 1; i < exporter.count; i++) exporter.pending[i - 1] = exporter.pending[i];
   if (exporter.count > 0) exporter.count--;
   unlock(&exporter.mutex);
}

static int getQueueCount(void)
{
   lock(&exporter.mutex);
   int count = exporter.count;
   unlock(&exporter.mutex);
   return count;
}

// (V4.0.3) -1 when the queue is empty, else 1 when its head goes to the Music column, 0 when to the Video column
static int getQueueHeadKind(void)
{
   lock(&exporter.mutex);
   int kind = exporter.count > 0 ? exporter.pending[0].music : -1;
   unlock(&exporter.mutex);
   return kind;
}

static void finalizeRun(void)
{
   exporter.state = EXPORT_FINALIZING;
   exporter.finished = 0;
   int rc = exporter.activeMusic ? cellMusicExportFinalize(onExportFinished, NULL) : cellVideoExportFinalize(onExportFinished, NULL);
   if (rc < 0) {   // nothing will call back: the next run may begin
      logError("[export] finalize failed, rc=0x%x (%s)\n", rc, getExportErrorName(rc));
      exporter.state = EXPORT_IDLE;
   }
}

// one call per state, in order: initialize once, register every queued file of the run's kind, finalize when the
// queue empties or the next file is of the other kind (whose run begins at the next call)
void updateVideoExport(void)
{
   if (!exporter.ready) return;

   if (exporter.state == EXPORT_IDLE) {
      int kind = getQueueHeadKind();
      if (kind < 0) return;
      exporter.activeMusic = kind;
      exporter.finished = 0;
      int rc = kind ? cellMusicExportInitialize2(CELL_MUSIC_EXPORT_UTIL_VERSION_CURRENT, onExportFinished, NULL)
                    : cellVideoExportInitialize2(CELL_VIDEO_EXPORT_UTIL_VERSION_CURRENT, onExportFinished, NULL);
      if (rc < 0) {
         logError("[export] %s initialize failed, rc=0x%x (%s), dropping %s\n", kind ? "music" : "video", rc,
                  getExportErrorName(rc), getBaseName(exporter.pending[0].path));
         dropQueueHead();
         return;
      }
      exporter.state = EXPORT_INITIALIZING;
      return;
   }

   if (!exporter.finished) return;
   exporter.finished = 0;
   int result = exporter.result;

   switch (exporter.state) {
      case EXPORT_INITIALIZING:
         if (result != CELL_VIDEO_EXPORT_UTIL_RET_OK) {
            logError("[export] %s initialize failed: %s (0x%x)\n", exporter.activeMusic ? "music" : "video",
                     getExportErrorName(result), result);
            dropQueueHead();
            finalizeRun();
            break;
         }
         registerNextFile();
         break;

      case EXPORT_REGISTERING:
         // (V4.0.3) the music utility's parameters are documented only in part: a file refused for its parameters is
         // tried once more with an empty genre in place of none
         if (exporter.activeMusic && (unsigned)result == CELL_MUSIC_EXPORT_UTIL_ERROR_PARAM && !exporter.musicRetried) {
            logWarn("[export] %s refused for its parameters: once more with a genre\n", exporter.activeName);
            exporter.musicRetried = 1;
            registerActiveFile();
            break;
         }
         if (result == CELL_VIDEO_EXPORT_UTIL_RET_OK)
            logInfo("[export] %s registered with the xmb%s\n", exporter.activeName, exporter.activeMusic ? " (music)" : "");
         else logError("[export] %s failed: %s (0x%x)\n", exporter.activeName, getExportErrorName(result), result);
         dropQueueHead();
         if (getQueueHeadKind() == exporter.activeMusic) registerNextFile();
         else finalizeRun();
         break;

      case EXPORT_FINALIZING:
      default:
         exporter.state = EXPORT_IDLE;
         break;
   }
}

// the export only accepts a directory the game content utility handed out, so downloads have to be
// written there. asking for it is also what tells the system this process owns that directory.
static void resolveStagingDir(void)
{
   strCopy(exporter.stagingDir, sizeof exporter.stagingDir, FALLBACK_DIR);

   int rc = cellSysmoduleLoadModule(CELL_SYSMODULE_SYSUTIL_GAME);
   if (rc != CELL_OK) { logError("[export] game content module failed to load, rc=0x%x\n", rc); return; }

   unsigned int type = 0, attributes = 0;
   CellGameContentSize size;
   char dirName[CELL_GAME_DIRNAME_SIZE + 1] = { 0 };
   logInfo("[export] calling cellGameBootCheck\n");
   rc = cellGameBootCheck(&type, &attributes, &size, dirName);
   if (rc != CELL_OK) { logError("[export] boot check failed, rc=0x%x\n", rc); return; }
   logInfo("[export] boot check ok, type=%u attributes=0x%x dir='%s'\n", type, attributes, dirName);

   char contentInfoPath[CELL_GAME_PATH_MAX] = { 0 };
   char usrdirPath[CELL_GAME_PATH_MAX] = { 0 };
   logInfo("[export] calling cellGameContentPermit\n");
   rc = cellGameContentPermit(contentInfoPath, usrdirPath);
   if (rc != CELL_OK || !usrdirPath[0]) { logError("[export] content permit failed, rc=0x%x\n", rc); return; }

   strCopy(exporter.stagingDir, sizeof exporter.stagingDir, usrdirPath);
   // (V3.1.1 Test 36) started through webMAN (its game list, /play.ps3) the utility hands out /app_home/PS3_GAME/USRDIR -
   // the same folder, which the export refuses (0x8002ca03, bad parameter: every bench export failed so). Its place on
   // the HDD, by the folder the boot check names, is what a start from the XMB hands out.
   if (strncmp(usrdirPath, "/app_home", 9) == 0 && dirName[0]) {
      snprintf(exporter.stagingDir, sizeof exporter.stagingDir, "/dev_hdd0/game/%s/USRDIR", dirName);
      logInfo("[export] started as %s: staging in %s instead\n", usrdirPath, exporter.stagingDir);
   }
}

void initVideoExport(void)
{
   createLock(&exporter.mutex);
   resolveStagingDir();
   makeDir(exporter.stagingDir);

   if (cellSysmoduleLoadModule(CELL_SYSMODULE_VIDEO_EXPORT) == CELL_OK) exporter.videoReady = 1;
   else logError("[export] video export module missing, downloads will not reach the xmb's Video column\n");
   if (cellSysmoduleLoadModule(CELL_SYSMODULE_MUSIC_EXPORT) == CELL_OK) exporter.musicReady = 1;   // (V4.0.3)
   else logError("[export] music export module missing, sound downloads will not reach the xmb's Music column\n");
   exporter.ready = exporter.videoReady || exporter.musicReady;
   if (exporter.ready) logInfo("[export] ready (video %s, music %s), staging in %s\n", exporter.videoReady ? "yes" : "no",
                               exporter.musicReady ? "yes" : "no", exporter.stagingDir);
}

const char *getVideoStagingDir(void) { return exporter.stagingDir; }

// finishing matters: the system writes its database entry as part of the export, and finalize is what
// flushes that metadata, so tearing the module down early loses the registration on the next XMB restart.
static void waitForExportToFinish(void)
{
   for (int waited = 0; waited < SHUTDOWN_WAIT_MS; waited += SHUTDOWN_POLL_MS) {
      if (exporter.state == EXPORT_IDLE && getQueueCount() == 0) return;
      cellSysutilCheckCallback();
      updateVideoExport();
      sleepMs(SHUTDOWN_POLL_MS);
   }
   logWarn("[export] still busy after %d ms, the last registration may not stick\n", SHUTDOWN_WAIT_MS);
}

void shutdownVideoExport(void)
{
   if (exporter.ready) waitForExportToFinish();
   if (exporter.videoReady) cellSysmoduleUnloadModule(CELL_SYSMODULE_VIDEO_EXPORT);
   if (exporter.musicReady) cellSysmoduleUnloadModule(CELL_SYSMODULE_MUSIC_EXPORT);
   exporter.ready = exporter.videoReady = exporter.musicReady = 0;
   destroyLock(&exporter.mutex);
}

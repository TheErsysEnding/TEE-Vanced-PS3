// hires-output - (V4.0.4 Test 2) a video in the big modes of TEE's HDMI mod (see hires-output.h).

#include "hires-output.h"
#include "settings.h"           // getHdmiModAllowed: settings.txt hdmi-mod=
#include "gfx.h"                // setGfxOutput: the display buffers, and asking for the resolution
#include "app.h"                // appPoll, appExitRequested: the XMB's Quit while the mode changes
#include "syscall.h"            // peekLv1: syscall 11, which only a CFW answers
#include "dbg.h"

#include <sysutil/sysutil_sysparam.h>   // CELL_VIDEO_OUT_RESOLUTION_*, cellVideoOutGetState
#include <cell/cell_fs.h>       // cellFsStat: the mod's marker file
#include <sys/sys_time.h>
#include <sys/timer.h>
#include <string.h>

// the mod's marker file: written when a mode is applied, deleted when the stock one is restored
#define MARKER          "/dev_hdd0/tmp/ps3_himode_active"

// the hypervisor's tables in Evilnat 4.93, where the mod's own notes have them (TECHNICAL-DEEP-DIVE.md). Read, never written
#define LV1_CLOCK_MAP   0x13F4E0ull   // which clock each video mode takes: the mod leaves it alone, so it names the firmware
#define CLOCK_MAP_493   0x0204020403050204ull
#define LV1_RASTER_H    0x13EE00ull   // mode 12: width - 1, the whole line - 1
#define LV1_RASTER_V    0x13EE10ull   //          height - 1, all lines - 1
#define LV1_CLOCK       0x13F420ull   //          its pixel clock in MHz, a float in the low half
#define LV1_ACTIVE      0x376920ull   // what drives the screen now: mode, width - and 8 bytes on height, bytes a line
#define BIG_MODE        12u           // the mode the mod changes

#define WAIT_MAX_US     5000000ull    // so long may the mode take to come through one of the two resolutions
#define WRONG_MODE_US   3000000ull    // ... and so long, when the screen changed to something else
#define BACK_MAX_US     3000000ull    // ... and the way back
#define RATE_WINDOW_US  1000000ull    // the vertical blanks of so long tell the mode's rate from the XMB's (isRateOf)
#define SETTLE_US       2000000ull    // a TV shows nothing for about so long after a change of mode
#define MEASURE_FROM_US 3000000ull    // the screen's real rate, for the log: from here ...
#define MEASURE_US      10000000ull   // ... over so long

static HiresMode current;             // the mode on the screen, while on
static int       on;
static volatile int refused;          // the mode did not come once: not asked for again in this run (black for nothing)
static HiresMode simulated;           // hires-sim=, width 0: none
static int       simulatedFails;      // ... with -fail behind it: the mode never comes
static uint64_t  askedUs, onSinceUs;
static uint64_t  measureUs;
static uint32_t  measureVblank, measureMissed;
static int       measured;

static uint64_t nowUs(void) { return (uint64_t)sys_time_get_system_time(); }

// bytes a line of the display buffers, as gfx makes them (the RSX's tiled memory knows 16384 and 10240, not 15360)
static uint32_t pitchOf(const HiresMode *mode) { return mode->width == 3840 ? 0x4000u : 0x2800u; }

void setHiresSimulation(const char *name)
{
   static const struct { const char *name; HiresMode mode; } MODES[] = {
      { "4k24", { 3840, 2160, 23995 } }, { "1440p50", { 2560, 1440, 50000 } }, { "1440p30", { 2560, 1440, 30000 } },
   };
   memset(&simulated, 0, sizeof simulated);
   for (unsigned i = 0; name && i < sizeof MODES / sizeof MODES[0]; i++) {
      size_t length = strlen(MODES[i].name);
      if (strncmp(name, MODES[i].name, length) != 0 || (name[length] && strcmp(name + length, "-fail") != 0)) continue;
      simulated = MODES[i].mode;
      simulatedFails = name[length] != 0;
   }
}

int probeHires(HiresMode *mode)
{
   if (!mode || refused || !getHdmiModAllowed()) return 0;
   if (!on && getGfxOutputWidth() != 1920) return 0;   // the mod is made for an XMB in 1080p
   if (simulated.width) { *mode = simulated; return 1; }
   // on nearly every console the end of it. Any other answer than "not there" goes on to the hypervisor's tables: the file
   // is another program's, and those are what counts
   CellFsStat status;
   if (cellFsStat(MARKER, &status) == CELL_FS_ENOENT) return 0;

   static volatile int said;   // the log gets a line for what is found, not one for every video
   if (peekLv1(LV1_CLOCK_MAP) != CLOCK_MAP_493) {
      if (said != 1) logInfo("[hires] the HDMI mod's marker is there, but lv1 cannot be read or is another firmware's\n");
      said = 1;
      return 0;
   }
   uint64_t h = peekLv1(LV1_RASTER_H), v = peekLv1(LV1_RASTER_V);
   union { uint32_t bits; float mhz; } clock;
   clock.bits = (uint32_t)peekLv1(LV1_CLOCK);
   int width = (int)(uint32_t)(h >> 32) + 1, line = (int)(uint32_t)h + 1;
   int height = (int)(uint32_t)(v >> 32) + 1, lines = (int)(uint32_t)v + 1;
   int size = (width == 3840 && height == 2160) || (width == 2560 && height == 1440);
   int sound = line > width && line <= 4096 && lines > height && lines <= 4096 && clock.mhz > 100.0f && clock.mhz < 400.0f;
   double hz = size && sound ? (double)clock.mhz * 1.0e6 / ((double)line * (double)lines) : 0.0;
   if (hz < 23.0 || hz > 61.0) {   // the marker outlives a restart, the mod does not - or it holds a mode of another kind
      if (said != 2) logInfo("[hires] the HDMI mod's marker is there, but mode 12 is %d x %d (%d x %d): no big mode\n", width, height,
                             line, lines);
      said = 2;
      return 0;
   }
   mode->width = width;
   mode->height = height;
   mode->milliHz = (int)(hz * 1000.0 + 0.5);
   if (said != 3) logInfo("[hires] TEE's HDMI mod has %d x %d at %d mHz ready (raster %d x %d, %d MHz)\n", width, height,
                          mode->milliHz, line, lines, (int)(clock.mhz + 0.5f));
   said = 3;
   return 1;
}

int isHiresFit(const HiresMode *mode, int fps)
{
   if (!mode || fps <= 0) return 0;
   for (int blanks = 1; blanks <= 2; blanks++) {   // as the player's display sync has it (video-player.c setUpDisplaySync)
      int want = fps * 1000 * blanks, off = mode->milliHz - want;
      if (off < 0) off = -off;
      if (off * 100 <= want) return 1;
   }
   return 0;
}

// what the hypervisor drives the screen with: 1 this mode, 0 nothing new yet, -1 our buffers, but in another mode
static int isDriven(const HiresMode *mode)
{
   if (simulated.width) return !simulatedFails && nowUs() - askedUs > 400000;
   uint64_t a = peekLv1(LV1_ACTIVE), b = peekLv1(LV1_ACTIVE + 8);
   if (a == (((uint64_t)BIG_MODE << 32) | (uint32_t)mode->width) &&
       b == (((uint64_t)(uint32_t)mode->height << 32) | pitchOf(mode))) return 1;
   return (uint32_t)b == pitchOf(mode) ? -1 : 0;
}

// how a change went, for the log: when lv1 and the first flip were there, the black frames and the vertical blanks in it,
// and what the system itself says of the screen
static int lv1Ms, flipMs, blackFrames;
static uint32_t changeVblank;
static int baseMilliHz;               // the screen's rate in 1080p

static void sayHowItWent(const char *what, uint64_t startUs)
{
   CellVideoOutState state;
   memset(&state, 0, sizeof state);
   int rc = cellVideoOutGetState(CELL_VIDEO_OUT_PRIMARY, 0, &state);
   logInfo("[hires] %s: lv1 changed after %d ms, first flip after %d ms, %d black frames and %u vertical blanks in %d ms | the "
           "system says 0x%x, state %d, resolution %d, rates 0x%x\n", what, lv1Ms, flipMs, blackFrames,
           getGfxVblankCount() - changeVblank, (int)((nowUs() - startUs) / 1000), rc, state.state, state.displayMode.resolutionId,
           state.displayMode.refreshRates);
}

// lv1's words on the mode in use lie in its heap, where TEE's consoles have them; another model may have them elsewhere. The
// vertical blanks tell it as well: the mode's 24, 30 or 50 in a second against the XMB's 60. (Not where those are the same)
static int isRateOf(const HiresMode *mode, uint32_t vblanks, uint64_t us)
{
   int milliHz = (int)((uint64_t)vblanks * 1000000000ull / us), off = milliHz - mode->milliHz, apart = baseMilliHz - mode->milliHz;
   if (off < 0) off = -off;
   if (apart < 0) apart = -apart;
   return off * 100 <= mode->milliHz * 6 && apart * 100 >= mode->milliHz * 15;
}

static void showBlack(void)
{
   beginGfxFrame();
   clearGfx(0xFF000000);
   endGfxFrame();
}

// black frames until the mode is there: 1, or 0 when it does not come (or the app is to close). One frame at a time: none is
// shown while the output changes, and a queue of them would have nowhere to go
static int waitForMode(const HiresMode *mode)
{
   uint64_t startUs = nowUs();
   lv1Ms = flipMs = -1;
   blackFrames = 0;
   changeVblank = getGfxVblankCount();
   uint64_t windowUs = 0;   // the present second's begin, from startUs
   uint32_t windowVblank = changeVblank;
   int byRate = 0;
   for (;;) {
      uint64_t waitedUs = nowUs() - startUs;
      int driven = isDriven(mode);
      if (driven && lv1Ms < 0) lv1Ms = (int)(waitedUs / 1000);
      if (waitedUs - windowUs >= RATE_WINDOW_US) {
         uint32_t vblank = getGfxVblankCount();
         if (!driven && isRateOf(mode, vblank - windowVblank, waitedUs - windowUs)) {
            if (!byRate) logInfo("[hires] %u vertical blanks in %d ms are the mode's: lv1's words on it must lie elsewhere (%08x "
                                 "%08x)\n", vblank - windowVblank, (int)((waitedUs - windowUs) / 1000),
                                 simulated.width ? 0u : (unsigned)(peekLv1(LV1_ACTIVE) >> 32),
                                 simulated.width ? 0u : (unsigned)peekLv1(LV1_ACTIVE));
            byRate = 1;
         }
         windowUs = waitedUs;
         windowVblank = vblank;
      }
      if (!driven && byRate) driven = 1;
      if (waitedUs > WAIT_MAX_US) return 0;
      appPoll();
      if (appExitRequested) return 0;
      if (getGfxFlipsPending() > 0) { sys_timer_usleep(500); continue; }
      if (blackFrames && flipMs < 0) flipMs = (int)(waitedUs / 1000);
      if (driven > 0 && blackFrames >= 2) return 1;   // (two: the screen shows our buffers, not what lay behind the old one)
      if (driven < 0 && waitedUs > WRONG_MODE_US) return 0;
      showBlack();
      blackFrames++;
   }
}

static void goBack(void)
{
   uint64_t startUs = nowUs();
   if (setGfxOutput(NULL) != 0) { logError("[hires] 1080p was refused: the big mode stays\n"); return; }
   on = 0;
   lv1Ms = flipMs = -1;
   blackFrames = 0;
   changeVblank = getGfxVblankCount();
   while (nowUs() - startUs < BACK_MAX_US) {
      int left = simulated.width || (uint32_t)(peekLv1(LV1_ACTIVE) >> 32) != BIG_MODE;
      if (left && lv1Ms < 0) lv1Ms = (int)((nowUs() - startUs) / 1000);
      appPoll();
      if (appExitRequested) return;
      if (getGfxFlipsPending() > 0) { sys_timer_usleep(500); continue; }
      if (blackFrames && flipMs < 0) flipMs = (int)((nowUs() - startUs) / 1000);
      if (left && blackFrames >= 3) break;
      showBlack();
      blackFrames++;
   }
   sayHowItWent("back in 1080p", startUs);
}

int enterHires(const HiresMode *mode)
{
   if (!mode || refused) return 0;
   if (on) {
      if (current.width == mode->width && current.height == mode->height && current.milliHz == mode->milliHz) return 1;
      goBack();
      if (on) return 0;
   }
   // the mod's app can lead both resolutions to the mode, or only one: 4K first through 1440x1080, 1440p through 1600x1080
   static const int IDS[2] = { CELL_VIDEO_OUT_RESOLUTION_1440x1080, CELL_VIDEO_OUT_RESOLUTION_1600x1080 };
   int first = mode->height == 2160 ? 0 : 1, changed = 0;
   uint64_t startUs = nowUs();
   baseMilliHz = getGfxRefreshMilliHz();
   for (int attempt = 0; attempt < 2 && !appExitRequested; attempt++) {
      GfxOutput output;
      output.resolutionId = simulated.width ? CELL_VIDEO_OUT_RESOLUTION_1080 : IDS[(first + attempt) & 1];
      output.width = mode->width;
      output.height = mode->height;
      output.milliHz = mode->milliHz;
      askedUs = nowUs();
      if (setGfxOutput(&output) != 0) continue;
      changed = 1;
      if (waitForMode(mode)) {
         on = 1;
         current = *mode;
         onSinceUs = nowUs();
         measureUs = 0;
         measured = 0;
         logInfo("[hires] %d x %d at %d mHz is on after %d ms (through resolution %d%s)\n", mode->width, mode->height,
                 mode->milliHz, (int)((onSinceUs - startUs) / 1000), output.resolutionId, simulated.width ? ", simulated" : "");
         sayHowItWent("on", askedUs);
         return 1;
      }
      if (!appExitRequested) {
         if (!simulated.width)
            logWarn("[hires] through resolution %d the mode did not come, %d flips pending: lv1 says %08x %08x %08x %08x\n",
                    output.resolutionId, getGfxFlipsPending(), (unsigned)(peekLv1(LV1_ACTIVE) >> 32),
                    (unsigned)peekLv1(LV1_ACTIVE), (unsigned)(peekLv1(LV1_ACTIVE + 8) >> 32), (unsigned)peekLv1(LV1_ACTIVE + 8));
         sayHowItWent("not on", askedUs);
      }
   }
   if (changed && !appExitRequested) {
      goBack();
      refused = 1;
      logWarn("[hires] the big mode did not come: 1080p for the rest of this run\n");
   }
   return 0;
}

void leaveHires(void) { if (on) goBack(); }

int isHiresOn(void) { return on; }

int isHiresSettling(void) { return on && nowUs() - onSinceUs < SETTLE_US; }

void updateHires(void)
{
   if (!on || measured) return;
   uint64_t now = nowUs();
   if (!measureUs) {
      if (now - onSinceUs < MEASURE_FROM_US) return;
      measureUs = now;
      measureVblank = getGfxVblankCount();
      measureMissed = getGfxVblanksMissed();
      return;
   }
   uint64_t us = now - measureUs;
   if (us < MEASURE_US) return;
   measured = 1;
   int milliHz = (int)(((uint64_t)(getGfxVblankCount() - measureVblank) * 1000000000ull + us / 2) / us);
   logInfo("[hires] measured over 10 s: the screen runs at %d mHz (the mode says %d), %u vertical blanks without a new frame\n",
           milliHz, current.milliHz, getGfxVblanksMissed() - measureMissed);
}

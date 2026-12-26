#pragma once

// hires-output - (V4.0.4 Test 2) a video in the big modes of TEE's HDMI mod: 3840x2160 at 24 Hz, 2560x1440 at 50 or 30 Hz.
//
// The mod (github.com/TheErsysEnding/ps3-real-4k-1440p, an app of its own for CFW with access to lv1) puts one bigger video
// mode into the hypervisor's table, in RAM only, and leads two resolutions nobody uses - 1440x1080 and 1600x1080 - to it.
// The XMB and every other program stay at 1080p60. A program gets the mode by asking for one of the two resolutions with
// display buffers of the real size (gfx.h setGfxOutput).
//
// TEE Vanced keeps to 1080p60 as well, lists and menus and all, and changes over only for a video whose frame rate fits the
// mode - every picture then stays one or two vertical blanks on the screen, 24 pictures a second at 24 Hz without the 3:2
// of 60 Hz -, and back after it. A console without the mod answers those resolutions too, but really shows no more than
// they say, so nothing is guessed: the mod's marker file, the mode itself in the hypervisor's table (the marker outlives a
// restart, the mode does not), and after the change what the hypervisor says it drives the screen with - or, where that is
// not to be found, the rate the screen really runs at. The hypervisor's memory is only ever read. Whatever does not fit:
// 1080p60, as if there were no mod.

typedef struct {
   int width, height;   // 3840 x 2160 or 2560 x 1440
   int milliHz;         // vertical blanks in 1000 s, from the mode's own clock and raster: 23995, 50000, 30000
} HiresMode;

// any thread: 1 and the mode the mod has ready, 0 without one (no mod, another firmware, hdmi-mod=off, the XMB not in 1080p,
// or a mode that did not come earlier in this run)
int  probeHires(HiresMode *mode);
// 1 when a video of `fps` pictures a second takes one or two vertical blanks of the mode for each, to within 1 %
int  isHiresFit(const HiresMode *mode, int fps);

// UI thread, between two frames. enterHires changes over and waits until the hypervisor drives the screen with the mode
// (a second or so, black meanwhile; at most 5 s for each of the two resolutions): 1 on, 0 back in 1080p60. leaveHires goes
// back to 1080p60; nothing when no big mode is on.
int  enterHires(const HiresMode *mode);
void leaveHires(void);
int  isHiresOn(void);
int  isHiresSettling(void);   // the mode came only just and the TV is still finding the signal: hold the start of the video
void updateHires(void);       // each frame while a video plays: measures the screen's real rate once, for the log

// the bench's hires-sim=4k24|1440p50|1440p30: as if the mod had that mode ready, with the display buffers of its size, but
// the video output left as it is and lv1 never read - for RPCS3, which knows neither. With -fail behind it the mode never
// comes (as far as lv1 goes: with RPCS3's vertical blanks at the mode's rate it is taken by that): the way back to 1080p60
void setHiresSimulation(const char *name);

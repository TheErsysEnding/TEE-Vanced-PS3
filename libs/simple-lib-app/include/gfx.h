#pragma once

// 2D graphics over libgcm/RSX.
// Color format: 0xAARRGGBB. Origin at top-left.
// All drawing uses a virtual 1920x1080 canvas: lay screens out for 1080p and the GPU
// scales the frame to the TV's real resolution (720p/576p/480p) automatically.
// getGfxScreenWidth/Height return the virtual size; getGfxDisplayBuffer is real pixels.

#include <stdint.h>
#include <stddef.h>

#define AUTO 0

typedef enum {
   GFX_FILTER_NEAREST = 0, // sharp, pixelated - good for pixel art and sprites (auto-switches to linear on sub-1080p screens, where nothing draws 1:1)
   GFX_FILTER_LINEAR  = 1  // smooth, blended - good for text and photos
} GfxFilter;

typedef enum {
   GFX_VSYNC_OFF = 0, // uncapped (HSYNC)
   GFX_VSYNC_ON  = 1  // locked to display refresh
} GfxVsync;

typedef struct {
   uint32_t offset;
   int w, h;
   int pitch; // vram row stride in bytes (may be wider than w*4 due to alignment or slot reuse)
} GfxTexture;

typedef struct {
   int x, y, w, h;
} SpriteRegion;

int  initGfx(GfxVsync vsync);
void termGfx(void);

// changes how a finished frame reaches the screen, at any time. GFX_VSYNC_ON waits for the display's
// next refresh (smooth, but holds the frame back by up to one refresh); GFX_VSYNC_OFF shows it at the
// next scan line, which is as soon as the screen can - at the cost of tearing.
void setGfxVsync(GfxVsync vsync);

// microseconds the last endGfxFrame spent blocked before it could reuse a buffer. with vsync on this
// is the wait for the next refresh; with it off endGfxFrame's flip barrier makes it track the previous
// frame's RSX draw time (double-buffered, so the CPU can't get ahead of the GPU).
uint64_t getGfxFlipWaitUs(void);

// Offscreen render target (render-to-texture). Draw a scene into one of these instead of
// the display buffer, then sample `tex` like any other texture (cross-fades, post effects,
// UI/scene caching, screenshots). Generic: not tied to any one app.
//   createGfxRenderTarget  allocate an w*h RGBA color surface (0 on success)
//   beginGfxRenderTarget   redirect subsequent draws into rt (flushes the current batch);
//                          drawing coordinates are relative to the target's own w*h
//   endGfxRenderTarget     restore drawing to the frame's display buffer
//   freeGfxRenderTarget    release the surface VRAM
// begin/end do NOT clear -- call clearGfx() after begin if you want a known background.
// Targets are valid between beginGfxFrame/endGfxFrame; do not flip while one is bound.
typedef struct {
   GfxTexture tex;     // sample this after endGfxRenderTarget (tex.offset/w/h/pitch)
} GfxRenderTarget;

int  createGfxRenderTarget(GfxRenderTarget *rt, int w, int h);
void beginGfxRenderTarget(GfxRenderTarget *rt);
void endGfxRenderTarget(void);
void freeGfxRenderTarget(GfxRenderTarget *rt);
// (TEE Vanced V3.1.1 Test 7) the PPU's view of a texture or target in VRAM - its first byte, rows tex->pitch apart, pixels
// A8R8G8B8 - for reading a few back once the RSX is through with it (a flip after the draw). Local memory is readable on the
// PS3; RPCS3 mirrors a target's pixels only with its "Write Color Buffers" option. NULL when gfx is not up
const uint8_t *getGfxTexturePixels(const GfxTexture *tex);

// Screenshot: returns a CPU-readable pointer to the FRONT (currently displayed) framebuffer in local
// memory -- the last fully-rendered+flipped frame -- and writes the screen width/height + row pitch
// (bytes). Pixels are A8R8G8B8. Valid until the next flip; NULL if gfx isn't initialised. (On RPCS3
// needs the "Write Color Buffers" GPU option; on real PS3 local memory is readable directly.)
const void *getGfxDisplayBuffer(int *w, int *h, int *pitch);

// Every drawing call below spends vertices from a fixed per-frame pool: a filled rectangle or a
// line costs 6, a triangle 3, a stroked rectangle 24, a circle 18-72 depending on its radius, and
// a texture or glyph 6. The pool is refilled only by beginGfxFrame -- nothing reclaims it early,
// not a texture change, not finishGfx, because the RSX reads those vertices asynchronously and the
// memory cannot be reused until the frame is over. Past the pool, calls are dropped whole and a
// warning is logged; a screen that draws in loops should ask how much is left rather than assume.
void beginGfxFrame(void);
int  getGfxVertexBudget(void);   // vertices one frame may spend in total
int  getGfxVerticesUsed(void);   // how many this frame has spent so far

void clearGfx(uint32_t argb);
void fillGfxRectangle(int x, int y, int w, int h, uint32_t argb);
void strokeGfxRectangle(int x, int y, int w, int h, int thickness, uint32_t argb);
void drawGfxBox(int x, int y, int w, int h, int thickness, uint32_t fill, uint32_t border);
void fillGfxCircle(int cx, int cy, int radius, uint32_t argb);
void drawGfxTriangle(float x0, float y0, uint32_t c0, float x1, float y1, uint32_t c1, float x2, float y2, uint32_t c2);
void drawGfxLine(int x0, int y0, int x1, int y1, int thickness, uint32_t argb);
void drawGfxTexture(int x, int y, int w, int h, GfxTexture tex, float u0, float v0, float u1, float v1, uint32_t tint, GfxFilter filter);
void endGfxFrame(void);

// Blocks until the RSX has finished all submitted commands. Call before reusing
// or freeing VRAM that a previous frame drew from, so the GPU is never reading
// memory while the CPU overwrites it.
void finishGfx(void);

// Loads a PNG or JPEG file into a VRAM texture (dispatches by extension). Returns a
// zero-initialised texture on failure (check .offset). Implemented in image-loader.c.
GfxTexture loadGfxTexture(const char *path);

// Loads an in-memory PNG/JPEG (format sniffed from magic bytes) into a VRAM texture.
// Returns a zero-initialised texture on failure (check .offset). Implemented in image-loader.c.
GfxTexture loadGfxTextureMem(const void *data, uint32_t size);
uint32_t   uploadGfxTexture(const void *rgba, int w, int h, int srcPitch);
void       updateGfxTexture(uint32_t offset, const void *rgba, int w, int h, int srcPitch, int slotW, int slotH);

// Video frame path (zero-copy). allocGfxVideoBuffer returns main memory mapped for RSX access —
// decode YUV 4:2:0 planar frames (Y then U then V, packed) straight into it, then drawGfxYuvFrame
// samples the planes in place and converts to RGB in a fragment shader. No per-frame copies.
// frameW/frameH are the coded plane dimensions; x/y/w/h the on-screen rectangle.
void *allocGfxVideoBuffer(size_t size);
void  freeGfxVideoBuffer(void *buffer);
void  drawGfxYuvFrame(int x, int y, int w, int h, const void *yuvPlanes, int frameW, int frameH);

// (TEE Vanced) the same for planes that are not packed: each one its own block, rows `pitch` bytes apart and a
// border around the picture - the TEE VP9 building block's pictures, drawn straight from its memory (mapped for
// the RSX). Every plane's first byte must be 128-byte aligned; the picture is the luma rectangle left/top/
// width/height, its chroma starts at leftC/topC. The RSX scales it to the rectangle on screen (1440p to 1080p).
typedef struct {
   const void *y, *u, *v;            // each plane's first byte (border included)
   int pitchY, pitchC;               // bytes from one row to the next
   int planeW, planeH;               // the luma plane's size in samples (border included)
   int planeWC, planeHC;             // the chroma planes'
   int left, top, width, height;     // the picture inside the luma plane
   int leftC, topC;                  // its top left inside the chroma planes
} GfxYuvPlanes;
void  drawGfxYuvPlanes(int x, int y, int w, int h, const GfxYuvPlanes *planes);

// the virtual canvas size (always 1920x1080), NOT the TV's real resolution
int getGfxScreenWidth(void);
int getGfxScreenHeight(void);

// (TEE Vanced V4.0.4) the display area: everything drawn on the screen - the UI and the video alike - is shrunk to this
// share of the screen around its middle, for a TV that cuts the picture's edges off (overscan). In per cent, 80 to 100
// (100 = the whole screen, the default); it applies from the next frame on. The virtual canvas stays 1920x1080: the
// viewport does the shrinking, so no draw call changes and nothing costs more. Offscreen targets are never shrunk.
void setGfxDisplayArea(int percent);
int  getGfxDisplayArea(void);

// (TEE Vanced V4.0.4 Test 2) another video mode while the app runs: display buffers of another size, and the console asked
// for the resolution that goes with them. It is there for the modes TEE's HDMI mod puts behind two resolutions nobody uses
// (3840x2160 behind 1440x1080, 2560x1440 behind 1600x1080): hires-output.h of the app knows them and checks that they
// came, gfx only makes the buffers and asks. The virtual canvas stays 1920x1080, the viewport scales it up. Up to 30 Hz
// there are two buffers and no frame is queued ahead - a frame has 33 ms or more, and what is drawn now is on the screen
// one vertical blank later -; above, three buffers and one frame ahead, as in initGfx's mode.
typedef struct {
   int resolutionId;     // for cellVideoOutConfigure (CELL_VIDEO_OUT_RESOLUTION_*), asked for as 16:9
   int width, height;    // the display buffers, in the screen's own pixels
   int milliHz;          // the mode's vertical blanks in 1000 s
} GfxOutput;
// UI thread, between two frames; waits for the last flip and the RSX. 0: asked for - the screen follows within a second
// or two, draw black frames meanwhile (one at a time: getGfxFlipsPending) -, -1: nothing changed (no memory, refused).
// NULL: back to the mode initGfx found. The size in use again with another resolutionId only asks again.
int  setGfxOutput(const GfxOutput *output);
int  getGfxOutputWidth(void);      // the display buffers' pixels - not the virtual canvas
int  getGfxOutputHeight(void);
int  getGfxRefreshMilliHz(void);   // the screen's rate as the mode in use has it (59940, 23995 ...), 0: not known
int  getGfxFlipsPending(void);     // flips queued that the screen has not shown yet

// the rsx clocks the console is actually running at. stock is 500 / 650 MHz;
// an overclocked cfw reports higher values here.
int getGfxCoreClockMhz(void);
int getGfxMemoryClockMhz(void);

// fits a w x h frame inside the screen preserving aspect ratio; returns the centred destination
// rect (the letterbox for a video frame).
static inline void getGfxLetterboxRect(int w, int h, int *dx, int *dy, int *dw, int *dh)
{
   int screenW = getGfxScreenWidth(), screenH = getGfxScreenHeight();
   float frameAspect  = (float)w / (float)h;
   float screenAspect = (float)screenW / (float)screenH;
   if (frameAspect > screenAspect) { *dw = screenW; *dh = (int)(screenW / frameAspect); }
   else                            { *dh = screenH; *dw = (int)(screenH * frameAspect); }
   *dx = (screenW - *dw) / 2;
   *dy = (screenH - *dh) / 2;
}

// free-list VRAM allocator. allocateVram returns an aligned pointer into RSX
// local memory; freeVram releases it and coalesces adjacent free space. Each
// owner frees what it allocated (no global mark/reset).
void      *allocateVram(size_t size, size_t alignment);
void       freeVram(void *ptr);
size_t     getUsedVram(void);            // bytes currently allocated
size_t     getFreeVram(void);            // total free bytes (may be fragmented)
size_t     getLargestFreeBlock(void);    // largest single free run

// frees the VRAM backing a texture and zeroes it. safe on a zeroed/empty tex.
void       freeGfxTexture(GfxTexture *tex);

// As freeGfxTexture, but for a texture the frame being drawn may still name: the memory goes back
// at the start of the next frame instead, so nothing has to wait for the GPU mid-frame.
void       retireGfxTexture(GfxTexture *tex);

// ---- (TEE Vanced V3.1.0 Test 3) the display's counters ----
// getGfxNextFlipId: the number the flip of the frame being drawn will have (flips queued so far + 1);
// getGfxFlipsDone: the flips the screen has shown (the flip handler counts them); getGfxVblankCount: the screen's
// vertical blanks (cellGcmGetVBlankCount). A picture drawn into frame n may be released once flipsDone - n >= 0.
uint32_t getGfxNextFlipId(void);
uint32_t getGfxFlipsDone(void);
uint32_t getGfxVblankCount(void);
// the vertical blanks the screen showed a frame again for because the next one was not there: the flip handler counts
// them from the vblank count at each flip (so a present never reads a vblank count and a flip count that disagree for
// the moment between the vblank and the handler)
uint32_t getGfxVblanksMissed(void);
// the flips since initGfx: how many, how many came more than 25 ms / 41.7 ms after the one before (a missed vblank /
// two), the longest gap in microseconds - for the bench (apps/yo-player bench.c), read on the UI thread
typedef struct { uint32_t flips, gaps25, gaps42, maxGapUs; } GfxFlipStats;
void getGfxFlipStats(GfxFlipStats *stats);

// ---- (TEE Vanced V3.1.0 Test 4) the RSX shared with TEE VP9's RSX part (settings.txt gfx-share=on, experimental) ----
// setGfxShareMode, before initGfx: on = one command buffer of 955 KB instead of libgcm's 32 KB segments, a lock around
// every group of commands, no wait for the flip in the command stream - the five rules of tee_vp9/tv9_rsx_host.h, whose nine
// tv9h_ functions gfx.c implements. test: settings.txt rsx-test= (NULL or "" for none; "small-cb" makes the buffer 48 KB, so it
// starts over every frame or two; "fail-start" keeps TEE VP9's RSX part from starting). Off, the default: the command stream
// of V3.1.0 Test 3, command for command.
void setGfxShareMode(int on, const char *test);
int  isGfxShared(void);                       // on, and libgcm's buffer had the layout the sharing needs
// for the player (video-player.h VideoDisplayHooks): TEE VP9 may use the RSX - shared, not braked, and the last run did not
// end while the RSX predicted (the marker DBG_DIR/rsx-active); the RSX can read `address` (it is mapped for it)
int  isGfxRsxAllowed(void);
int  isGfxRsxReadable(const void *address);
// around tvp9_close of a decoder with the RSX part (it unmaps memory, which wants the RSX idle): from another thread the UI
// writes no commands meanwhile (at most 5 s), and the RSX is drained (0, or -1 when it did not finish within timeoutUs); on
// the UI thread only the drain
int  pauseGfxDrawing(uint32_t timeoutUs);
void resumeGfxDrawing(void);
// the RSX part given up for the rest of the run, with a log line (once)
void brakeGfxRsx(const char *why);
// the crash marker: on when a decoder's RSX part predicts, off at its close - found at the next start, vp9-rsx is off once
void setGfxRsxActive(int on);

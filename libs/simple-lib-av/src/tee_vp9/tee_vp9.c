/* TEE VP9 building block - made by tools/make_baustein.sh from ps3/source/tee_vp9.c; do not edit here: change the
   project's file and run the script again. */
/* TEE VP9 - see tee_vp9.h. The decoder's PPU side: what the test application's run_pipe / take_frame / pixel_done
   do (test.c), without its checks and statistics and without the RSX, behind the interface of tee_vp9.h:

     tvp9_feed (the app's thread)  -> frames in the input ring
     the decoder's thread          -> entropy jobs to the entropy SPEs, their records into superblock-row order,
                                      pixel jobs to the pixel SPEs, finished pictures into the output queue
     tvp9_get_picture / _release   <- the app's display thread

   The three talk through single-writer rings (one side writes an index, the other reads it) and tv9p_wake; there
   is no lock. Everything else is the decoder thread's alone.

   Only tv9_plat.h is used from the system, so the same file builds with PSL1GHT and with Sony's SDK. */
#include "tee_vp9.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tv9_plat.h"
#include "vp9_job.h"
#include "vp9_pix_job.h"
#ifdef TV9_RSX
#include "rsx_mc.h"
#include "vp9_rsxmc.h"
#endif

#define MAX_ENT       2
#define MAX_PIX       4
#define DEPTH         3              /* entropy slots: frames sent to the entropy SPEs and not taken yet */
#define NTASK_MAX     7
#define NFB_MAX       16
#define INQ           256            /* frames fed and not taken from the entropy stage yet */
#define DQ            64             /* shown frames from their entropy answer to the output queue */
#define OUTQ          16             /* finished pictures the app has not fetched */
#define RELQ          64
/* (0.3.0) the buffers follow the largest stream (cfg_caps): up to 2560 x 1472 as in 0.2 - one frame's records 5 MB
   (the largest key frame of the test streams: 4.6 MB), an entropy SPE's part of them 4.5 MB, the vectors of 40 x 40
   superblocks; larger (4K: the largest frame of the YouTube samples has 7.0 MB of records) 9 MB and 5 MB */
#define REC_CAP       (d->rec_cap)   /* one frame's records, the superblock store in its end */
#define OUT_CAP       (d->out_cap)   /* per entropy SPE and slot: its part of one frame's records */
#define MV_BYTES      (d->mv_bytes)
#define STORE_ROWS    4              /* the superblock store (PIXJ_SBSTORE): a ring of 4 superblock rows ... */
#define STORE_COLS    (d->store_cols)  /* ... as wide as the widest stream, in the end of the task's records buffer */
#define STORE_BYTES   ((uint32_t)STORE_ROWS * (uint32_t)STORE_COLS * PIX_STORE_SB)
#define REC_TILE_HI   0x5449         /* a tile's record in the entropy stage's output (vp9_dec.h: VP9_REC_TILE_*) */
#define REC_TILE_LO   0x4C45
#define FRAME_KEY     0

/* (0.4.0) where the time went (tvp9_stats), sums of timebase ticks. The decoder's thread, around its one wait
   (tv9p_wait): what it waited for, as the last advance() left the pipeline - a wait may have several reasons (bits
   1 << T_*); its work between two waits. Then the pixel SPEs' own waits from their answers */
enum {
	T_BUSY,                          /* it waited while an SPE had a job (tvp9_stats.fps) */
	T_IDLE,                          /* ... no SPE had a job (the stream running: from its first frame to its end) */
	T_BUFFERS,                       /* ... the next frame out of the entropy stage found no free picture buffer */
	T_TASKS,                         /* ... it found no free task: the pixel stage was full */
	T_POOLS,                         /* ... a frame found no room in a pool of records */
	T_SLOTS,                         /* ... a pixel SPE was free, the next pixel job waited for a slot at the RSX */
	T_INPUT,                         /* ... the entropy SPEs had nothing to do and nothing fed waited */
	T_PPU,                           /* it worked between two waits */
	T_RSX,                           /* the pixel SPEs: waiting for the RSX's rows (pix_result.ticks_wait_rsx) */
	T_HALVES,                        /* ... one half of a split frame for the other (ticks_wait_half) */
	T_REFS,                          /* ... for reference rows other jobs decode (ticks_wait_prog) */
	T_N
};

typedef struct {
	uint8_t *mem;
	pix_frame pf;
	int refs;                        /* reference slots holding it */
	int writing, readers;            /* a pixel job decoding it; running ones reading it */
	int disp;                        /* pictures of it on their way to the app or held by it */
	int clear;                       /* (a size change while it was held) to be cleared when it comes free */
} fbuf;

typedef struct {
	pix_job job, job2;               /* the whole frame or its left half; its right half */
	int fb, refs[3], used, left, tiles;
	uint32_t na, nb, oa;
	int seam;
	int order;                       /* decode order */
	double ticks;                    /* its pixel jobs' time so far */
	int rsx_want, rsx_slot1;         /* the RSX predicts its inter blocks; its slot there + 1 (0: none yet, its jobs wait) */
	int rsx_level;                   /* ... the level it was given (-1: none) */
	uint32_t rsx_sizes;              /* ... the block sizes the RSX takes in this frame */
	struct {                         /* ... its records for the rectangle builder: one or two parts, walked row by row */
		const uint8_t *rec[2];
		uint32_t bytes[2], pos[2];
		int parts, mi_rows, mi_cols;
	} rr;
} ptask;

typedef struct {
	uint32_t off, size, padded;      /* in the input ring */
	int64_t pts;
	int newsize;                     /* a key frame of another size than the frames before it (0.2.2: no flush needed) */
} in_frame;

typedef struct {
	int fb, key, gen, index;
	int64_t pts;
	pix_frame pf;                    /* (0.2.2) the picture's planes and size as they were when it was decoded */
	int w, h, sy, sc;
} out_pic;

struct tvp9 {
	tvp9_config c;
	char err[200];
	volatile int failed, hung;
	void *thread;
	volatile int cmd_close, cmd_flush, flush_ack, eos, drained;
	volatile int gen;
	int nent, npix, lead, ntask, nfb;

	/* the stream's size, known from its first frame after tvp9_open / tvp9_flush */
	int geo, w, h, aw, ah, sy, sc, sbr;
	size_t ysize, csize, fb_cap, pic_bytes;
	uint32_t rec_cap, out_cap, mv_bytes;   /* (0.3.0) cfg_caps */
	int store_cols;
	uint8_t *pic_mem;
	int pic_own;
	fbuf fb[NFB_MAX];
	uint8_t *progmem;                /* per frame buffer 256 bytes: its progress, and a split frame's two */

	/* the entropy stage. (0.3.1) Every SPE writes a frame's records into a pool of its own: OUT_CAP set aside when
	   the frame is sent, what it wrote from its answer on, free again when the frame is taken */
	uint8_t *emem[MAX_ENT];
	uint32_t epool, eoff[MAX_ENT][DEPTH], elen[MAX_ENT][DEPTH];
	uint32_t *rowoffmem[DEPTH];
	uint8_t *mvmem[2], *xchgmem;
	int e_next, e_done, e_ans[MAX_ENT], e_got[DEPTH];   /* frames sent / taken / answered by SPE k; answers in a slot */
	uint32_t slot_in[DEPTH];         /* a slot's frame in inq */
	uint32_t seq, fseq;
	int reset_next;                  /* the next frame starts a stream (JOB_RESET) */

	/* the pixel stage */
	ptask tasks[NTASK_MAX];
	uint8_t *lfm[NTASK_MAX];
	uint8_t *rmem;                   /* (0.3.1) the tasks' records and superblock stores in one pool: a task what its frame */
	uint32_t rpool, roff[NTASK_MAX], rlen[NTASK_MAX];   /* needs, from take_frame to the end of its pixel jobs */
	int q[2 * NTASK_MAX], qn;        /* pixel jobs ready, in decode order: task * 2 + part */
	int run[MAX_PIX];                /* the job each pixel SPE runs (task * 2 + part), -1: none */
	int slotfb[8];

	/* shown frames, in the order fed */
	struct {
		int fb, key;
		int bad;                     /* not to be handed out (rsx_lost) */
		int64_t pts;
	} dq[DQ];
	uint32_t dq_r, dq_w;
	int pic_index;
	out_pic outq[OUTQ];
	volatile uint32_t out_w, out_r;  /* the decoder writes, the app reads */
	struct {
		int fb, gen;
	} relq[RELQ];
	volatile uint32_t rel_w, rel_r;  /* the app writes, the decoder reads */

	/* the input: frames in a byte ring, oldest first */
	uint8_t *inbuf;
	uint32_t in_cap, ring_w;         /* ring_w: the feeder's */
	in_frame inq[INQ];
	volatile uint32_t in_w;          /* the feeder's: frames fed */
	volatile uint32_t in_done;       /* the decoder's: frames whose bytes are free again */
	uint32_t in_sent;                /* the decoder's: frames sent to the entropy stage */
	int started;                     /* the feeder's: a key frame has come */
	int fed_w, fed_h;                /* the feeder's: the size of the last key frame fed (0: none since open / flush) */
	size_t fb_one;                   /* a frame buffer's bytes at the stream's size */
	int resizes;                     /* key frames of another size taken without a flush */

	/* the RSX's part (tvp9_config.rsx) */
	int rsx_on;                      /* asked for and prepared in tvp9_open */
	int rsx_started;                 /* its worker runs: set up for rsx_aw x rsx_ah */
	int rsx_aw, rsx_ah;
	int order;
	/* its share, chosen by trying (test.c's rsx_epoch_end): levels 0 nothing, 1 blocks from 32x32 on, 2 from 16x16
	   on, 3 all; a neighbour level is tried between two epochs of the held one */
	int rsx_best, rsx_level, rsx_phase, rsx_trial, rsx_ep_n, rsx_epoch, rsx_next_try[2], rsx_backoff[2], rsx_dir_last;
	double rsx_ep_ms, rsx_ms_a, rsx_ms_b;
	volatile int st_rsx_frames;
	/* the RSX part failed in the middle of the stream (rsx_lost): the stream goes on on the SPEs alone; the pictures
	   of the frames that were under way, and of all frames up to the next key frame, are not handed out */
	int rsx_lost;                    /* ... until tvp9_close */
	int mute;                        /* frames taken now are not shown: no key frame has come since */
	int muted;                       /* pictures not handed out so far */

	/* (0.4.0) A key frame puts its picture into all 8 reference slots, and YouTube's frames read only slots 0 - 2: the
	   key frame's copy in slots 3 - 7 holds a picture buffer that no frame reads up to the next key frame - at 4K with
	   6 buffers the one the pipeline lacks. take_frame gives such a buffer back when none is free (slot_give_back): a
	   buffer only slots hold that a key frame set and no frame has read since, with an inter frame taken since that key
	   frame. A slot given back is empty (slotfb -1) and marked gone. A frame that reads it after all has no reference:
	   it and every frame up to the next key frame are decoded but not handed out (mute, as after rsx_lost) - never a
	   wrong picture - and no buffer is given back any more until tvp9_close (slot_lost) */
	uint8_t slot_key, slot_read, slot_gone;   /* bit k: slot k's picture came from a key frame; a frame read it since;
	                                             its buffer was given back */
	int key_inters;                  /* inter frames taken since the last key frame */
	int gone_off;                    /* a frame read a slot given back: no more buffers given back (until tvp9_close) */
	volatile int st_refs_freed, st_refs_lost;   /* buffers given back; frames that read a slot given back (tvp9_stats) */
	int life_refs_freed, life_refs_lost;        /* ... before the last flush, for the line at tvp9_close */

	/* (0.3.2) tvp9_skip_before: shown frames no other frame refers to, with a time stamp below it, are parsed only */
	volatile int64_t skip_pts;           /* the app writes, the decoder reads (INT64_MIN: none) */
	volatile int st_skipped;

	/* statistics (the decoder thread writes, anyone reads) */
	volatile int st_frames, st_pictures, st_dropped;
	volatile int st_ent_waits, st_rec_waits;   /* (0.3.1) frames that waited for room in a pool */
	uint32_t ewait_at, rwait_at;
	volatile double st_entropy_ticks, st_pixel_ticks;
	/* (0.4.0) where the time went since tvp9_open / tvp9_flush (T_*: the decoder thread writes, anyone reads); what
	   held the pipeline up in the last advance() (1 << T_*, the decoder thread's); frames that waited for a picture
	   buffer. For the line at tvp9_close the same since tvp9_open: the parts before the last flush (life_*) */
	volatile double st_t[T_N];
	unsigned held;
	volatile int st_buf_waits;
	uint32_t bwait_at;
	double life_t[T_N];
	int life_frames, life_pictures, life_buf_waits, flushes;
	/* (0.4.0) the memory line: the total and the stream size it was logged for last (0: at tvp9_open) */
	size_t mem_logged;
	int mem_w, mem_h;

	vp9_job jobs[MAX_ENT][DEPTH];
	vp9_result results[MAX_ENT][DEPTH];
	pix_result mres[MAX_PIX];
} __attribute__((aligned(128)));

static void fail(tvp9 *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void fail(tvp9 *d, const char *fmt, ...)
{
	va_list ap;

	if (d->failed)
		return;
	va_start(ap, fmt);
	vsnprintf(d->err, sizeof(d->err), fmt, ap);
	va_end(ap);
	tv9p_sync();
	d->failed = 1;
	tv9p_log("TEE VP9 stops: %s", d->err);
}

/* (0.4.0) No floating point in this block's log lines (no %f, %e, %g): newlib converts such a number with Bigints it
   takes from the heap (_dtoa_r, _Balloc) for the calling thread's own _reent, and PSL1GHT keeps one per thread (TLS)
   and never gives them back when the thread ends (nothing calls _reclaim_reent). The decoder's thread ends with every
   tvp9_close - in TEE Vanced the decode thread that may open and close it too - so each such thread left a few small
   blocks in the middle of the heap: in the test application's run 3.82 (memory lines with %.2f from the decoder's
   thread) 28 decoders found no room for their 1 MB aligned blocks any more, 3.80 had one. Numbers with decimals go
   through these helpers: integer arithmetic and integer formatting only */
static const char *mib_text(char buf[24], unsigned long long bytes, int dec)   /* bytes as MiB, 1 or 2 decimals */
{
	const unsigned long long u = dec == 1 ? 10 : 100, x = bytes * u, q = x >> 20, r = x & 0xFFFFF;
	const unsigned long long t = q + (r > 0x80000 || (r == 0x80000 && (q & 1)));   /* (rounded as %.1f / %.2f would) */

	if (dec == 1)
		snprintf(buf, 24, "%llu.%llu", t / 10, t % 10);
	else
		snprintf(buf, 24, "%llu.%02llu", t / 100, t % 100);
	return buf;
}

static const char *ms_text(char buf[24], double ticks, double mhz)   /* timebase ticks as ms, 1 decimal */
{
	const unsigned long long t = ticks > 0 && mhz > 0 ? (unsigned long long)(ticks / (mhz * 100.0) + 0.5) : 0;

	snprintf(buf, 24, "%llu.%llu", t / 10, t % 10);
	return buf;
}

/* ---- configuration and memory ------------------------------------------------------------------------------ */

void tvp9_default(tvp9_config *c)
{
	memset(c, 0, sizeof(*c));
	c->entropy_spes = 2;
	c->pixel_spes = 4;
	c->max_width = 2560;
	c->max_height = 1440;
	c->pictures = 10;
	c->input_bytes = 6u << 20;
}

static int cfg_lead(const tvp9_config *c)
{
	return c->lead >= 1 && c->lead <= DEPTH ? c->lead : DEPTH;
}

static int cfg_tasks(const tvp9_config *c)
{
	return c->tasks >= 2 && c->tasks <= NTASK_MAX ? c->tasks : 5;
}

static int cfg_pictures(const tvp9_config *c)
{
	return c->pictures < 6 ? 6 : c->pictures > NFB_MAX ? NFB_MAX : c->pictures;
}

/* (0.4.0) a configuration for streams larger than 2560 x 1472 (more superblocks): cfg_caps' larger buffer sizes */
static int cfg_big(const tvp9_config *c)
{
	const uint32_t sbc = (uint32_t)(c->max_width + 63) / 64, sbr = (uint32_t)(c->max_height + 63) / 64;

	return sbc * sbr > 40u * 23u;
}

/* (0.3.0) the buffer sizes for streams up to max_width x max_height (see REC_CAP).
   (0.3.1) The pools of the records (struct tvp9: emem, rmem): up to 2560 x 1472 as large as the slots and task
   buffers of 0.3.0 together, so that every frame finds its place as before and nothing waits. Larger: a frame's worst
   case once and a typical frame's share for the others - the YouTube 4K samples have 0.3 - 1.5 MB of records a frame
   (both entropy SPEs; the fireworks passage 1 - 4 MB), key frames up to 7 MB, and 2 MB of superblock store a task.
   An entropy SPE: two frames' worst case (10 MB); the tasks: 9 MB + 2.5 MB for every task after the first */
static void cfg_caps(const tvp9_config *c, uint32_t *rec, uint32_t *out, uint32_t *mv, int *store_cols, uint32_t *epool,
                     uint32_t *rpool)
{
	const uint32_t sbc = (uint32_t)(c->max_width + 63) / 64, sbr = (uint32_t)(c->max_height + 63) / 64;
	const int big = cfg_big(c);
	const uint32_t nt = (uint32_t)cfg_tasks(c);

	*rec = big ? 9u << 20 : 5u << 20;
	*out = big ? 5u << 20 : 9u << 19;
	*mv = (sbc * sbr > 40u * 40u ? sbc * sbr : 40u * 40u) * VP9_MV_SB_BYTES;
	*store_cols = sbc > 40 ? (int)sbc : 40;
	*epool = big ? 2 * *out : DEPTH * *out;   /* (big: one frame parsed, one waiting in the mailbox) */
	*rpool = big ? *rec + (nt - 1) * (5u << 19) : nt * *rec;
	if (c->entropy_pool)
		*epool = c->entropy_pool < *out ? *out : (c->entropy_pool + 127) & ~127u;
	if (c->records_pool)
		*rpool = c->records_pool < *rec ? *rec : (c->records_pool + 127) & ~127u;
}

/* (0.3.1) a place for need bytes in a pool of cap bytes beside the n blocks [off, off + len) in use, oldest first:
   the block's own place of 0.3.0 first (home - given only for a pool of 0.3.0's size, where it is always free;
   POOL_NO_HOME else), then behind the newest block, then the start (a ring), then behind an older block (the room an
   answer left). 1 found (*at) */
#define POOL_NO_HOME 0xFFFFFFFFu
static int pool_place(const uint32_t *off, const uint32_t *len, int n, uint32_t cap, uint32_t home, uint32_t need,
                      uint32_t *at)
{
	uint32_t cand[NTASK_MAX + 2];
	int nc = 0;

	cand[nc++] = home;
	if (n > 0)
		cand[nc++] = (off[n - 1] + len[n - 1] + 127) & ~127u;
	cand[nc++] = 0;
	for (int i = n - 2; i >= 0 && nc < NTASK_MAX + 2; i--)
		cand[nc++] = (off[i] + len[i] + 127) & ~127u;
	for (int k = 0; k < nc; k++) {
		const uint32_t x = cand[k];
		int ok = x <= cap && need <= cap - x;

		for (int i = 0; ok && i < n; i++)
			ok = x + need <= off[i] || off[i] + len[i] <= x;
		if (ok) {
			*at = x;
			return 1;
		}
	}
	return 0;
}

/* a frame buffer of a w x h stream: every plane aligned to 64 / 32 with its border */
static size_t fb_size(int w, int h, int *sy, int *sc, size_t *ysize, size_t *csize)
{
	const int aw = (w + 63) & ~63, ah = (h + 63) & ~63;
	const int y = aw + 2 * PIX_BORDER_Y, c = aw / 2 + 2 * PIX_BORDER_C;
	const size_t ys = (size_t)y * (size_t)(ah + 2 * PIX_BORDER_Y), cs = (size_t)c * (size_t)(ah / 2 + 2 * PIX_BORDER_C);

	if (sy)
		*sy = y;
	if (sc)
		*sc = c;
	if (ysize)
		*ysize = ys;
	if (csize)
		*csize = cs;
	return (ys + 2 * cs + 127) & ~(size_t)127;
}

size_t tvp9_picture_memory_size(const tvp9_config *c)
{
	const size_t one = fb_size(c->max_width, c->max_height, NULL, NULL, NULL, NULL);

	return (one * (size_t)cfg_pictures(c) + 0xFFFFF) & ~(size_t)0xFFFFF;
}

static size_t lfm_bytes(const tvp9_config *c)
{
	return (size_t)((c->max_width + 63) / 64) * (size_t)((c->max_height + 63) / 64) * PIX_LFM_BYTES + 256;
}

size_t tvp9_memory_size(const tvp9_config *c)
{
	const int nent = c->entropy_spes == 1 ? 1 : 2;
	uint32_t rec, out, mv, epool, rpool;
	int scols;

	cfg_caps(c, &rec, &out, &mv, &scols, &epool, &rpool);
	return sizeof(tvp9) + (size_t)nent * epool + (size_t)DEPTH * VP9_ROWOFF_BYTES + 2 * (size_t)mv + VP9_XCHG_BYTES + rpool +
	       (size_t)cfg_tasks(c) * lfm_bytes(c) + (size_t)NFB_MAX * 256 + (c->input_bytes ? c->input_bytes : 6u << 20);
}

/* (0.4.0) the memory line (tee_vp9.h): what the decoder holds now - its allocations as asked for (not the allocator's
   own overhead, not the threads' stacks), the picture buffers also when the app gave their block, the RSX part's main
   memory (rsx_mc_memory). w 0: at tvp9_open, always logged; else a stream of w x h is set up (geometry), logged when
   the total changed since the last line (the RSX part's set-up at the first key frame) or the size since the last
   set-up */
static void memory_note(tvp9 *d, int w, int h)
{
	const size_t ent = (size_t)d->nent * d->epool, recs = ent + d->rpool;
	const size_t tabs = sizeof(tvp9) + (size_t)DEPTH * VP9_ROWOFF_BYTES + 2 * (size_t)MV_BYTES + VP9_XCHG_BYTES +
	                    (size_t)d->ntask * lfm_bytes(&d->c) + (size_t)NFB_MAX * 256;
	size_t sf = 0, ring = 0, rows = 0, more = 0, rsx, total;
	char at[40], tail[256], m_total[24], m_fb[24], m_ep[24], m_rp[24];   /* (integers only: see mib_text) */

#ifdef TV9_RSX
	rsx_mc_memory(&sf, &ring, &rows, &more);
#endif
	rsx = d->rsx_on ? sf + ring + rows : 0;
	total = d->pic_bytes + recs + tabs + d->in_cap + rsx;
	if (w && total == d->mem_logged && (!d->mem_w || (d->mem_w == w && d->mem_h == h))) {
		d->mem_w = w;
		d->mem_h = h;
		return;
	}
	if (w)
		snprintf(at, sizeof(at), "set up for %d x %d", w, h);
	else
		snprintf(at, sizeof(at), "at tvp9_open");
	tail[0] = 0;
	if (d->rsx_on) {
		char add[64], m_sf[24], m_ring[24], m_rows[24], m_more[24];

		add[0] = 0;
		if (more)
			snprintf(add, sizeof(add), "; the first key frame adds %s MB", mib_text(m_more, more, 2));
		snprintf(tail, sizeof(tail), " (prediction surfaces %s MB, vertex ring %s MB, rows %s MB%s)", mib_text(m_sf, sf, 2),
		         mib_text(m_ring, ring, 2), mib_text(m_rows, rows, 2), add);
	} else if (sf + ring)
		snprintf(tail, sizeof(tail), "; the RSX part keeps %llu bytes of an earlier stream", (unsigned long long)(sf + ring));
	tv9p_log("tee_vp9 memory: %llu bytes (%s MB) %s: pictures %llu (%d buffers of %s MB%s), records %llu (%d x %s MB "
	         "entropy, %s MB tasks), tables %llu, input %llu, rsx %llu%s", (unsigned long long)total,
	         mib_text(m_total, total, 2), at, (unsigned long long)d->pic_bytes, d->nfb, mib_text(m_fb, d->fb_cap, 2),
	         d->pic_own ? "" : ", the app's block", (unsigned long long)recs, d->nent, mib_text(m_ep, d->epool, 2),
	         mib_text(m_rp, d->rpool, 2), (unsigned long long)tabs, (unsigned long long)d->in_cap, (unsigned long long)rsx,
	         tail);
	d->mem_logged = total;
	if (w) {
		d->mem_w = w;
		d->mem_h = h;
	}
}

/* ---- a frame's header, as far as a player needs it ----------------------------------------------------------- */

typedef struct {
	const uint8_t *p;
	size_t size, bit;
} bitr;

static int rb(bitr *r, int n)
{
	int v = 0;

	while (n--) {
		const size_t byte = r->bit >> 3;

		v = v << 1 | (byte < r->size ? (r->p[byte] >> (7 - (r->bit & 7))) & 1 : 0);
		r->bit++;
	}
	return v;
}

int tvp9_probe(const void *block, size_t size, int *width, int *height, int *profile)
{
	bitr r = { block, size, 0 };
	int prof;

	if (!block || size < 1 || rb(&r, 2) != 2)
		return -1;
	prof = rb(&r, 1);
	prof |= rb(&r, 1) << 1;
	if (prof > 2)
		prof += rb(&r, 1);
	if (profile)
		*profile = prof;
	if (rb(&r, 1))                      /* show_existing_frame */
		return 0;
	if (rb(&r, 1) != FRAME_KEY)
		return 0;
	rb(&r, 2);                          /* show_frame, error_resilient_mode */
	if (size < 10 || rb(&r, 8) != 0x49 || rb(&r, 8) != 0x83 || rb(&r, 8) != 0x42)
		return -1;
	if (prof >= 2)
		rb(&r, 1);                      /* 10 or 12 bit */
	if (rb(&r, 3) != 7) {               /* the colour space; 7 is sRGB */
		rb(&r, 1);                      /* the colour range */
		if (prof == 1 || prof == 3)
			rb(&r, 3);                  /* subsampling x, y, a reserved bit */
	} else if (prof == 1 || prof == 3)
		rb(&r, 1);
	if (width)
		*width = rb(&r, 16) + 1;
	else
		rb(&r, 16);
	if (height)
		*height = rb(&r, 16) + 1;
	return 1;
}

/* a block's frames (libvpx's superframe index: a hidden frame in front of a shown one); returns how many */
static int superframe(const uint8_t *data, size_t size, const uint8_t **frames, size_t *sizes, int max)
{
	if (size > 0) {
		const uint8_t marker = data[size - 1];

		if ((marker & 0xe0) == 0xc0) {
			const int n = (marker & 7) + 1, mag = ((marker >> 3) & 3) + 1;
			const size_t index_sz = 2 + (size_t)mag * (size_t)n;

			if (size >= index_sz && data[size - index_sz] == marker && n <= max) {
				const uint8_t *x = data + size - index_sz + 1;
				size_t off = 0;
				int i, j;

				for (i = 0; i < n; i++) {
					size_t this_sz = 0;

					for (j = 0; j < mag; j++)
						this_sz |= (size_t)*x++ << (j * 8);
					if (this_sz > size - index_sz - off)
						return 0;               /* the index does not fit the block */
					frames[i] = data + off;
					sizes[i] = this_sz;
					off += this_sz;
				}
				return n;
			}
		}
	}
	frames[0] = data;
	sizes[0] = size;
	return 1;
}

/* ---- feeding (the app's thread) ---------------------------------------------------------------------------- */

/* room for n bytes in the ring: its offset, or 0xFFFFFFFF. The live frames are inq[in_done .. in_w), oldest first */
static uint32_t ring_room(tvp9 *d, uint32_t w, uint32_t n, uint32_t first_live, int any_live)
{
	if (!any_live)
		return n <= d->in_cap ? 0 : 0xFFFFFFFFu;
	if (w > first_live) {               /* the live bytes are [first_live, w) */
		if (w + n <= d->in_cap)
			return w;
		return n < first_live ? 0 : 0xFFFFFFFFu;
	}
	return w + n < first_live ? w : 0xFFFFFFFFu;   /* they wrap: [first_live, end) and [0, w); w == first_live is full */
}

int tvp9_feed(tvp9 *d, const void *block, size_t size, int64_t pts)
{
	const uint8_t *frames[8];
	size_t sizes[8];
	uint32_t offs[8], w, done, nlive;
	int n, i, m = 0, newsize;

	if (!d || d->failed || !block || size == 0 || size > d->in_cap / 2)
		return -1;
	n = superframe(block, size, frames, sizes, 8);
	if (n < 1)
		return -1;
	if (!d->started) {                  /* a stream starts with a key frame: what comes before is dropped */
		if (tvp9_probe(frames[0], sizes[0], NULL, NULL, NULL) != 1) {
			d->st_dropped++;
			return 1;
		}
		d->started = 1;
	}
	done = d->in_done;
	nlive = d->in_w - done;
	if (nlive + (uint32_t)n > INQ)
		return 0;
	w = nlive ? d->ring_w : 0;
	for (i = 0; i < n; i++) {
		const uint32_t padded = ((uint32_t)sizes[i] + 127) & ~127u;
		uint32_t at;

		if (!sizes[i])
			continue;
		at = ring_room(d, w, padded, nlive ? d->inq[done % INQ].off : (m ? offs[0] : 0), nlive || m);
		if (at == 0xFFFFFFFFu)
			return 0;                   /* (nothing is written yet: the ring is as it was) */
		offs[m] = at;
		frames[m] = frames[i];
		sizes[m] = sizes[i];
		w = at + padded;
		m++;
	}
	{                                   /* (0.2.2) a key frame of another size: the decoder changes over without a flush */
		int kw = 0, kh = 0;

		newsize = 0;
		if (m && tvp9_probe(frames[0], sizes[0], &kw, &kh, NULL) == 1) {
			newsize = d->fed_w && (kw != d->fed_w || kh != d->fed_h);
			d->fed_w = kw;
			d->fed_h = kh;
		}
	}
	for (i = 0; i < m; i++) {
		in_frame *f = &d->inq[(d->in_w + (uint32_t)i) % INQ];
		const uint32_t padded = ((uint32_t)sizes[i] + 127) & ~127u;

		f->newsize = i == 0 && newsize;
		memcpy(d->inbuf + offs[i], frames[i], sizes[i]);
		memset(d->inbuf + offs[i] + sizes[i], 0, padded - sizes[i]);
		f->off = offs[i];
		f->size = (uint32_t)sizes[i];
		f->padded = padded;
		f->pts = pts;
	}
	d->ring_w = w;
	tv9p_sync();
	d->in_w += (uint32_t)m;
	tv9p_sync();
	tv9p_wake();
	return 1;
}

void tvp9_end_of_stream(tvp9 *d)
{
	if (!d)
		return;
	d->eos = 1;
	tv9p_sync();
	tv9p_wake();
}

/* ---- the decoder's thread ------------------------------------------------------------------------------------ */

static pix_prog *prog_of(tvp9 *d, int fb)
{
	return (pix_prog *)(d->progmem + (size_t)fb * 256);
}

static pix_prog *recp_of(tvp9 *d, int fb)
{
	return (pix_prog *)(d->progmem + (size_t)fb * 256 + 128);
}

static pix_prog *halfp_of(tvp9 *d, int fb)
{
	return (pix_prog *)(d->progmem + (size_t)fb * 256 + 144);
}

#ifdef TV9_RSX
#define RSX_EPOCH 12                 /* frames a level is measured over */
static const uint32_t rsx_lv_sizes[4] = { 0, 0x1E00, 0x1FC0, 0x1FFF };

static void rsx_control_reset(tvp9 *d)
{
	d->rsx_best = d->rsx_level = 3;
	d->rsx_phase = d->rsx_ep_n = d->rsx_epoch = 0;
	d->rsx_ep_ms = 0;
	d->rsx_next_try[0] = d->rsx_next_try[1] = 1;
	d->rsx_backoff[0] = d->rsx_backoff[1] = 2;
	d->rsx_dir_last = 0;
}

/* RSX_EPOCH frames of the level in use are done: their mean is ms of pixel SPE time a frame. A trial level is taken
   when its epoch was at least 1.5 % faster than the better of the held level's epochs before and after it; one that
   was not makes its direction wait twice as long as before (2 .. 32 epochs) */
static void rsx_epoch_end(tvp9 *d, double ms)
{
	d->rsx_epoch++;
	if (d->rsx_phase == 1) {
		d->rsx_ms_b = ms;
		d->rsx_level = d->rsx_best;
		d->rsx_phase = 2;
		return;
	}
	if (d->rsx_phase == 2) {
		const int dir = d->rsx_trial > d->rsx_best;
		const double a = d->rsx_ms_a < ms ? d->rsx_ms_a : ms;

		d->rsx_phase = 0;
		if (d->rsx_ms_b < a * 0.985) {
			d->rsx_best = d->rsx_level = d->rsx_trial;
			d->rsx_backoff[dir] = 2;
			d->rsx_next_try[dir] = d->rsx_epoch + 1;
			if (d->rsx_next_try[!dir] < d->rsx_epoch + 4)
				d->rsx_next_try[!dir] = d->rsx_epoch + 4;
			d->rsx_dir_last = !dir;         /* (dir is asked first again) */
			return;                         /* (the next epoch is the new level's) */
		}
		d->rsx_backoff[dir] = d->rsx_backoff[dir] >= 16 ? 32 : d->rsx_backoff[dir] * 2;
		d->rsx_next_try[dir] = d->rsx_epoch + d->rsx_backoff[dir];
	}
	d->rsx_ms_a = ms;                       /* (an epoch of the held level) */
	for (int i = 0; i < 2; i++) {
		const int dir = d->rsx_dir_last ^ 1 ^ i, l = d->rsx_best + (dir ? 1 : -1);

		if (l >= 0 && l <= 3 && d->rsx_next_try[dir] <= d->rsx_epoch) {
			d->rsx_trial = d->rsx_level = l;
			d->rsx_phase = 1;
			d->rsx_dir_last = dir;
			return;
		}
	}
}

/* a task's records, superblock row sb_row, as rectangles for the RSX (rsx_mc's worker thread calls it row by row) */
static void rsx_rowfn(void *user, int sb_row, rsxmc_lists *L)
{
	ptask *tk = user;
	rsxmc_geom g = *rsx_mc_geom();

	g.sizes = tk->rsx_sizes;
	g.sizes2 = 0;
	g.compound = 0;
	for (int i = 0; i < tk->rr.parts; i++)
		tk->rr.pos[i] = rsxmc_build_row(L, &g, tk->rr.rec[i], tk->rr.bytes[i], tk->rr.pos[i], tk->rr.mi_rows, tk->rr.mi_cols,
		                                sb_row);
}

/* the frames waiting for a slot at the RSX, oldest first (test.c's rsx_assign); returns 1 when one got on */
static int rsx_assign(tvp9 *d)
{
	int moved = 0;

	for (;;) {
		ptask *tk = NULL;
		rsx_mc_desc desc;
		pix_frame pred;
		uint32_t pitch, base;
		uint64_t lab;
		int slot;

		for (int t = 0; t < d->ntask; t++)
			if (d->tasks[t].used && d->tasks[t].rsx_want && !d->tasks[t].rsx_slot1 && (!tk || d->tasks[t].order < tk->order))
				tk = &d->tasks[t];
		if (!tk)
			break;
		if (rsx_mc_failed() || d->rsx_level == 0) {   /* no rows from the RSX, or its level is "nothing": the SPEs alone */
			tk->rsx_want = 0;
			tk->rsx_level = rsx_mc_failed() ? -1 : 0;
			moved = 1;
			continue;
		}
		memset(&desc, 0, sizeof(desc));
		for (int k = 0; k < 3; k++) {
			desc.ref[k] = tk->job.ref[k];
			desc.prog[k] = (const pix_prog *)(uintptr_t)tk->job.ref_prog_ea[k];
		}
		desc.stride_y = tk->job.stride_y;
		desc.stride_c = tk->job.stride_c;
		desc.sb_rows = (tk->rr.mi_rows + 7) >> 3;
		desc.order = tk->order;
		desc.fn = rsx_rowfn;
		desc.user = tk;
		tk->rsx_sizes = rsx_lv_sizes[d->rsx_level];   /* (before the slot is taken: its rows are built from then on) */
		slot = rsx_mc_begin(&desc, &pred, &pitch, &lab, &base);
		if (slot < 0)
			break;                          /* (one comes with another frame's end) */
		tk->rsx_level = d->rsx_level;
		tk->rsx_slot1 = slot + 1;
		for (int part = 0; part < 1 + tk->tiles; part++) {
			pix_job *j = part ? &tk->job2 : &tk->job;

			j->flags |= PIXJ_RSX_PRED | PIXJ_RSX_MARKER | (rsx_mc_geom()->strips ? PIXJ_RSX_STRIPS : 0);
			j->pred = pred;
			j->pred_pitch_y = j->pred_pitch_c = pitch;
			j->rsx_sizes = tk->rsx_sizes & 0x1FFF;
			rsx_mc_marker(slot, &j->pred_lab_ea, &j->pred_lab_base);
		}
		d->st_rsx_frames++;
		moved = 1;
	}
	return moved;
}

/* the stream's size is known: the RSX's surfaces for it, its worker started */
static void rsx_setup(tvp9 *d)
{
	void *list[1] = { d->pic_mem };

	if (!d->rsx_on || d->rsx_lost || (d->rsx_started && d->rsx_aw == d->aw && d->rsx_ah == d->ah))
		return;
	if (d->rsx_started) {
		/* (0.2.2) a size change in the middle of the stream: pictures of the old size may still be on the screen,
		   read by the app's RSX from the picture block - nothing is unmapped, only the geometry changes */
		rsx_mc_stop();
		d->rsx_started = 0;
		if (rsx_mc_resize(d->aw, d->ah) != 0 || rsx_mc_start() != 0) {
			tv9p_log("TEE VP9: the RSX's part did not change over to %d x %d - on the SPEs alone from here on", d->w, d->h);
			d->rsx_lost = 1;
			return;
		}
		d->rsx_aw = d->aw;
		d->rsx_ah = d->ah;
		d->rsx_started = 1;
		rsx_control_reset(d);
		return;
	}
	d->rsx_started = 0;
	if (rsx_mc_init(list, 1, d->pic_bytes, d->aw, d->ah) != 0 || rsx_mc_start() != 0) {
		tv9p_log("TEE VP9: the RSX's part did not start - this stream on the SPEs alone");
		return;
	}
	d->rsx_aw = d->aw;
	d->rsx_ah = d->ah;
	d->rsx_started = 1;
	rsx_control_reset(d);
}

/* a task is over (done, or given up at a flush): its slot is free */
static void rsx_task_end(tvp9 *d, ptask *tk, int count)
{
	if (tk->rsx_slot1)
		rsx_mc_end(tk->rsx_slot1 - 1);
	tk->rsx_slot1 = 0;
	if (count && d->rsx_started && tk->rsx_level >= 0 && tk->rsx_level == d->rsx_level) {
		/* (frames given another level before the last change are not counted) */
		d->rsx_ep_ms += tk->ticks / tv9p_tick_mhz() / 1000.0;
		if (++d->rsx_ep_n >= RSX_EPOCH) {
			const double ms = d->rsx_ep_ms / d->rsx_ep_n;

			d->rsx_ep_ms = 0;
			d->rsx_ep_n = 0;
			rsx_epoch_end(d, ms);
		}
	}
}

/* The RSX part failed in the middle of the stream: its RSX did not take commands in time (rsx_mc's own waits), or a
   pixel SPE waited 4 s for a row. The frames under way have no proper predictions, and every frame after them builds
   on those. So: no frame goes to the RSX any more; the pictures of the frames under way and of all frames up to the
   next key frame are not handed out (their numbers are skipped); the pixel SPEs that wait for rows are let go */
static void rsx_lost(tvp9 *d, const char *why)
{
	int n = 0;

	if (d->rsx_lost)
		return;
	d->rsx_lost = 1;
	for (uint32_t k = d->dq_r; k != d->dq_w; k++)
		if (d->dq[k % DQ].fb >= 0 && d->fb[d->dq[k % DQ].fb].writing && !d->dq[k % DQ].key && !d->dq[k % DQ].bad) {
			d->dq[k % DQ].bad = 1;          /* (a key frame under way is whole: it has no predictions) */
			n++;
		}
	d->muted += n;
	d->mute = 1;
	rsx_mc_give_up();
	tv9p_log("TEE VP9: the RSX part failed (%s) - on the SPEs alone from here on; no pictures until the next key frame "
	         "(%d of the frames under way are not shown)", why, n);
}

/* ... while frames that have a slot at the RSX are under way: rows the RSX draws late must not make their SPEs wait */
static void rsx_lost_tick(tvp9 *d)
{
	for (int t = 0; t < d->ntask; t++)
		if (d->tasks[t].used && d->tasks[t].rsx_slot1) {
			rsx_mc_give_up();
			return;
		}
}
#else
#define rsx_setup(d)             ((void)0)
#define rsx_assign(d)            0
#define rsx_task_end(d, tk, n)   ((void)0)
#define rsx_lost(d, why)         ((void)0)
#define rsx_lost_tick(d)         ((void)0)
#define rsx_mc_failed()          0
#endif

/* the frame buffers for a w x h stream, inside the picture block */
static int geometry(tvp9 *d, int w, int h)
{
	size_t one;

	if (w < 16 || h < 16 || w > d->c.max_width || h > d->c.max_height || ((w + 63) & ~63) > STORE_COLS * 64) {
		fail(d, "a stream of %d x %d: the decoder is set up for %d x %d at most", w, h, d->c.max_width, d->c.max_height);
		return -1;
	}
	one = fb_size(w, h, &d->sy, &d->sc, &d->ysize, &d->csize);
	if (one > d->fb_cap) {
		fail(d, "a %d x %d frame needs %u bytes, a picture buffer has %u", w, h, (unsigned)one, (unsigned)d->fb_cap);
		return -1;
	}
	d->w = w;
	d->h = h;
	d->aw = (w + 63) & ~63;
	d->ah = (h + 63) & ~63;
	d->sbr = d->ah / 64;
	d->fb_one = one;
	for (int k = 0; k < d->nfb; k++) {
		uint8_t *m = d->pic_mem + (size_t)k * d->fb_cap;

		if (d->fb[k].disp)              /* (0.2.2) a picture of the size before, still the app's: cleared when it comes free */
			d->fb[k].clear = 1;
		else {
			memset(m, 0, one);
			d->fb[k].clear = 0;
		}
		d->fb[k].mem = m;
		d->fb[k].pf.y = (uint64_t)tv9p_ea(m + (size_t)PIX_BORDER_Y * (size_t)d->sy + PIX_BORDER_Y);
		d->fb[k].pf.u = (uint64_t)tv9p_ea(m + d->ysize + (size_t)PIX_BORDER_C * (size_t)d->sc + PIX_BORDER_C);
		d->fb[k].pf.v = d->fb[k].pf.u + d->csize;
		d->fb[k].pf.pad = 0;
	}
	d->geo = 1;
	tv9p_log("TEE VP9: a stream of %d x %d (frame buffers %d x %d, strides %d / %d)", w, h, d->aw, d->ah, d->sy, d->sc);
	rsx_setup(d);
	memory_note(d, w, h);               /* (0.4.0) the RSX part's set-up, another size */
	return 0;
}

/* entropy slot s's records (all SPEs' parts) superblock row by superblock row, as the pixel SPU takes them: every
   row's part of each tile (tile raster order) after a copy of the tile's record; side 0 / 1: only the tiles left of /
   from superblock column seam on (-1: all); returns the bytes, 0 when they do not add up or do not fit. *seam_out
   (when not NULL): the tile column start that splits the records' bytes most evenly, 0 with fewer than two tile
   columns. (test.c's rows_order) */
/* frame slot s's records from the entropy SPEs into superblock-row order at dst (NULL: only counted), all of them or
   one side of the seam; the bytes, 0 when they do not fit cap or are not in order */
static uint32_t rows_order(tvp9 *d, int s, uint8_t *dst, uint32_t cap, int seam, int side, int *seam_out)
{
	struct {
		const uint8_t *mem;
		uint32_t start, end;
		int r0, r1, c0;
	} t[VP9_RES_TILES];
	int starts[VP9_RES_TILES], nst = 0;
	uint32_t cbytes[VP9_RES_TILES];
	uint32_t n = 0;

	memset(t, 0, sizeof(t));
	for (int k = 0; k < d->nent; k++) {
		const vp9_result *er = &d->results[k][s];

		if (er->ntiles > VP9_RES_TILES)
			return 0;
		for (uint32_t i = 0; i < er->ntiles; i++) {
			const int idx = er->tile_idx[i];
			const uint32_t start = er->tile_off[i], end = i + 1 < er->ntiles ? er->tile_off[i + 1] : er->out_bytes;
			const uint8_t *mem = d->emem[k] + d->eoff[k][s];
			const uint32_t *tr = (const uint32_t *)(mem + start);

			if (idx >= VP9_RES_TILES || t[idx].mem || ((start | end) & 15) || end < start + 32 || end > d->jobs[k][s].out_cap ||
			    tr[0] != ((uint32_t)REC_TILE_HI << 16 | REC_TILE_LO))
				return 0;
			t[idx].mem = mem;
			t[idx].start = start;
			t[idx].end = end;
			t[idx].r0 = (int)(tr[2] >> 16) >> 3;
			t[idx].r1 = ((int)(tr[2] & 0xFFFF) + 7) >> 3;
			t[idx].c0 = (int)(tr[1] >> 16) >> 3;
		}
	}
	if (seam_out) {
		/* (0.4.2) the seam by a cost model of the pixel SPEs' work instead of the records' bytes alone: a tile column
		   costs about 58,800 cycles a superblock (its fixed work: prediction set-up, loop filter, borders) and 118
		   cycles a record byte (leaf 3.1 of the feinschliff scope, fitted over 11 inter jobs of yt_forest4k and
		   yt_london4k in the SPU emulator; it picked the best seam in all 11, the bytes in 9). Any tile column start is
		   an exact seam: this only moves work from one half to the other */
		uint64_t cost[VP9_RES_TILES], total = 0, left = 0, best = ~0ull;
		const int sbc = d->aw / 64;

		for (int idx = 0; idx < VP9_RES_TILES; idx++) {
			int k;

			if (!t[idx].mem)
				continue;
			for (k = 0; k < nst && starts[k] != t[idx].c0; k++)
				;
			if (k == nst)
				starts[nst++] = t[idx].c0;
		}
		for (int a = 1; a < nst; a++)
			for (int b = a; b > 0 && starts[b - 1] > starts[b]; b--) {
				const int x = starts[b];

				starts[b] = starts[b - 1];
				starts[b - 1] = x;
			}
		*seam_out = nst >= 2 ? starts[nst / 2] : 0;
		for (int k = 0; k < nst; k++)
			cbytes[k] = 0;
		for (int idx = 0; idx < VP9_RES_TILES; idx++)
			for (int k = 0; t[idx].mem && k < nst; k++)
				if (starts[k] == t[idx].c0)
					cbytes[k] += t[idx].end - t[idx].start;
		for (int k = 0; k < nst; k++) {
			const int cols = (k + 1 < nst ? starts[k + 1] : sbc) - starts[k];

			cost[k] = 58800ull * (uint64_t)(cols > 0 ? cols : 0) * (uint64_t)d->sbr + 118ull * cbytes[k];
			total += cost[k];
		}
		for (int k = 1; k < nst; k++) {
			uint64_t dd;

			left += cost[k - 1];
			dd = 2 * left > total ? 2 * left - total : total - 2 * left;
			if (dd < best)
				best = dd, *seam_out = starts[k];
		}
	}
	for (int r = 0; r < d->sbr; r++)
		for (int idx = 0; idx < VP9_RES_TILES; idx++) {
			const uint32_t *ro = d->rowoffmem[s] + idx * (VP9_ROWOFF_TILE / 4);
			uint32_t a, b;

			if (!t[idx].mem || r < t[idx].r0 || r >= t[idx].r1 || (side == 0 && t[idx].c0 >= seam) || (side == 1 && t[idx].c0 < seam))
				continue;
			a = ro[r];
			b = r + 1 < t[idx].r1 ? ro[r + 1] : t[idx].end;
			if (a < t[idx].start + 16 || b > t[idx].end || a > b || ((a | b) & 15) || n + 16 + (b - a) > cap)
				return 0;
			if (dst) {
				memcpy(dst + n, t[idx].mem + t[idx].start, 16);
				memcpy(dst + n + 16, t[idx].mem + a, b - a);
			}
			n += 16 + (b - a);
		}
	return n;
}

/* (after rsx_lost or slot_lost) a key frame is taken: it replaces all 8 reference slots, so everything is whole again
   from it on */
static void mute_end(tvp9 *d)
{
	if (!d->mute)
		return;
	d->mute = 0;
	tv9p_log("TEE VP9: pictures again from this key frame on - %d were not handed out", d->muted);
}

/* a shown frame on its way out: its buffer stays until the app releases the picture. fb -1 (0.3.2): a frame that was
   skipped (tvp9_skip_before) - its number is used when it comes to the front, nothing is handed out */
static int show_later(tvp9 *d, int fb, int key, int64_t pts)
{
	if (d->dq_w - d->dq_r >= DQ) {
		fail(d, "too many shown frames wait for their pixels");
		return -1;
	}
	if (key)
		mute_end(d);
	d->dq[d->dq_w % DQ].fb = fb;
	d->dq[d->dq_w % DQ].key = key;
	d->dq[d->dq_w % DQ].bad = fb >= 0 && d->mute;
	d->muted += fb >= 0 && d->mute;
	d->dq[d->dq_w % DQ].pts = pts;
	d->dq_w++;
	if (fb >= 0)
		d->fb[fb].disp++;
	return 0;
}

/* (0.4.0) no picture buffer is free: one that only reference slots hold which a key frame set and no frame has read
   since (struct tvp9: slot_key), with an inter frame taken since that key frame, and that nothing decodes, reads or
   shows now. Its slots are given back (empty, gone) - the frame being taken has marked its own reads already. The
   buffer, or -1 */
static int slot_give_back(tvp9 *d)
{
	const unsigned spare = (unsigned)d->slot_key & ~(unsigned)d->slot_read & 0xFFu;

	if (d->gone_off || d->key_inters < 1 || !spare)
		return -1;
	for (int fb = 0; fb < d->nfb; fb++) {
		unsigned mask = 0;              /* (the slots that hold it) */
		int n = 0;

		if (!d->fb[fb].refs || d->fb[fb].writing || d->fb[fb].readers || d->fb[fb].disp)
			continue;
		for (int k = 0; k < 8; k++)
			if (d->slotfb[k] == fb) {
				mask |= 1u << k;
				n++;
			}
		if (n != d->fb[fb].refs || (mask & ~spare))
			continue;                   /* (a slot another frame set, or one a frame read since the key frame) */
		for (int k = 0; k < 8; k++)
			if (mask >> k & 1)
				d->slotfb[k] = -1;
		d->slot_gone |= (uint8_t)mask;
		d->slot_key &= (uint8_t)~mask;  /* (they hold nothing now: no more searching while frames wait) */
		d->fb[fb].refs = 0;
		d->st_refs_freed++;
		return fb;
	}
	return -1;
}

/* (0.4.0) frame i reads the slots in mask lost, given back by slot_give_back: there is no reference there. decode 1:
   it is decoded or shown - its picture and those of all frames up to the next key frame are not handed out; 0: a
   skipped frame (tvp9_skip_before), nothing to hold back. No buffer is given back any more (until tvp9_close) */
static void slot_lost(tvp9 *d, int i, unsigned lost, int decode)
{
	int s = 0;

	while (s < 7 && !(lost >> s & 1))
		s++;
	d->st_refs_lost++;
	d->gone_off = 1;
	if (decode)
		d->mute = 1;
	tv9p_log("TEE VP9: frame %d reads reference slot %d, whose picture buffer was given back (a key frame's copy no frame "
	         "had read)%s; no more buffers from such slots", i, s,
	         decode ? " - no pictures until the next key frame" : " - a skipped frame, nothing held back");
}

/* the entropy stage is done with frame i (slot i % DEPTH): its pixel job(s). 1 taken, 0 not yet (no frame buffer or no
   records buffer free: one comes with a pixel job's end or a released picture), -1 the decoder stops. (test.c's
   take_frame) */
static int take_frame(tvp9 *d, int i)
{
	const int s = i % DEPTH;
	const vp9_result *er = &d->results[0][s];
	const int64_t pts = d->inq[d->slot_in[s] % INQ].pts;
	int fb, t, refs[3], intra, seam = 0, tiles, store;
	uint32_t n, na = 0, nb = 0, oa = 0, used, at;
	unsigned rd = 0, lost = 0;          /* (0.4.0) the slots it reads; those of them given back (slot_give_back) */
	uint8_t *rec;
	ptask *tk;
	pix_job *j;
	pix_prog *pp;

	for (int k = 0; k < d->nent; k++)
		if (d->results[k][s].status != RES_OK) {
			const vp9_result *e = &d->results[k][s];

			fail(d, "frame %d: the entropy stage reports status %u, error %u (%u, %u)%s", d->st_frames, (unsigned)e->status,
			     (unsigned)e->error, (unsigned)e->error_a, (unsigned)e->error_b,
			     e->status == RES_OUT_FULL ? " - its records do not fit" : e->status == RES_PARSE_ERROR ? " - not a stream it decodes" : "");
			return -1;
		}
	if (er->show_existing) {
		const int x = er->existing_idx & 7;

		fb = d->slotfb[x];
		d->slot_read |= (uint8_t)(1u << x);   /* (0.4.0) */
		if (fb < 0 && (d->slot_gone >> x & 1)) {
			slot_lost(d, i, 1u << x, 1);    /* (0.4.0) its number is used, nothing is handed out */
			d->muted++;
			return show_later(d, -1, 0, pts) == 0 ? 1 : -1;
		}
		if (fb < 0) {
			fail(d, "frame %d shows the empty reference slot %u", d->st_frames, (unsigned)er->existing_idx);
			return -1;
		}
		return show_later(d, fb, 0, pts) == 0 ? 1 : -1;
	}
	intra = er->frame_type == FRAME_KEY || er->intra_only;
	if (!d->geo) {
		if (er->frame_type != FRAME_KEY) {
			fail(d, "the stream does not start with a key frame");
			return -1;
		}
		if (geometry(d, (int)er->width, (int)er->height) != 0)
			return -1;
	}
	if ((int)er->width != d->w || (int)er->height != d->h) {
		fail(d, "frame %d is %u x %u, the stream began with %d x %d (a new size needs tvp9_flush)", d->st_frames, (unsigned)er->width,
		     (unsigned)er->height, d->w, d->h);
		return -1;
	}
	/* (0.4.0) the slots it reads are read from now on (also when it waits below and comes again): slot_give_back
	   leaves them */
	if (!intra) {
		for (int k = 0; k < 3; k++)
			rd |= 1u << (er->ref_frame_idx[k] & 7);
		d->slot_read |= (uint8_t)rd;
		lost = rd & d->slot_gone;
	}
	/* (0.3.2) the player is behind (tvp9_skip_before) and no frame refers to this one: its pixels are not made. The
	   entropy stage has parsed it all the same - its probabilities and motion vectors go on to the next frame - and
	   no reference slot changes, so every later picture stays exact */
	if (er->show_frame && !er->refresh_frame_flags && pts < d->skip_pts) {
		if (lost)
			slot_lost(d, i, lost, 0);   /* (0.4.0: nothing decoded, nothing to hold back) */
		if (!intra)
			d->key_inters++;
		d->st_skipped++;
		return show_later(d, -1, 0, pts) == 0 ? 1 : -1;
	}
	for (fb = 0; fb < d->nfb && (d->fb[fb].refs || d->fb[fb].writing || d->fb[fb].readers || d->fb[fb].disp); fb++)
		;
	for (t = 0; t < d->ntask && d->tasks[t].used; t++)
		;
	if (fb == d->nfb && t < d->ntask) { /* (0.4.0) none free: a buffer only unread key frame slots hold */
		const int g = slot_give_back(d);

		if (g >= 0)
			fb = g;
	}
	if (fb == d->nfb || t == d->ntask) {
		if (fb == d->nfb) {             /* (0.4.0) what it waits for (tvp9_stats) */
			d->held |= 1u << T_BUFFERS;
			if (d->bwait_at != (uint32_t)i + 1) {
				d->bwait_at = (uint32_t)i + 1;
				d->st_buf_waits++;
			}
		}
		if (t == d->ntask)
			d->held |= 1u << T_TASKS;
		return 0;
	}
	for (int k = 0; k < 3; k++) {
		refs[k] = intra ? -1 : d->slotfb[er->ref_frame_idx[k] & 7];
		if (!intra && refs[k] < 0 && !(lost >> (er->ref_frame_idx[k] & 7) & 1)) {
			fail(d, "frame %d: reference slot %u is empty", d->st_frames, (unsigned)er->ref_frame_idx[k]);
			return -1;
		}
	}
	if (lost) {
		/* (0.4.0) a slot it reads was given back: another reference stands in for it - one a frame before this one
		   decodes or decoded, so the job waits for nothing that does not come. The picture is not handed out
		   (slot_lost below), nor those of the frames up to the next key frame that build on it */
		int sub = -1;

		for (int k = 0; k < 3 && sub < 0; k++)
			sub = refs[k];
		for (int k = 0; k < 8 && sub < 0; k++)
			sub = d->slotfb[k];
		if (sub < 0) {
			fail(d, "frame %d: no reference slot holds a picture", d->st_frames);
			return -1;
		}
		for (int k = 0; k < 3; k++)
			if (refs[k] < 0)
				refs[k] = sub;
	}
	tk = &d->tasks[t];
	/* (0.3.1) the records counted first, then copied once into the task's place in the records pool */
	n = rows_order(d, s, NULL, 0xFFFFFFFFu, 0, -1, &seam);
	if (!n) {
		fail(d, "frame %d: its records do not go into superblock-row order (%u + %u bytes)", d->st_frames,
		     (unsigned)d->results[0][s].out_bytes, d->nent > 1 ? (unsigned)d->results[1][s].out_bytes : 0);
		return -1;
	}
	/* split by tile columns: the left half's records first, the right half's after them (the same bytes in all).
	   (0.4.8) Only a key frame, an intra-only frame or a hidden one (an alt-ref: about twice an inter frame's work,
	   the frame after it reads it in every row) is split; a shown inter frame goes to one pixel SPE whole, so that
	   the frames run side by side instead of each pair of halves waiting for the other's rows (the pipeline model of
	   2026-11-28: +4 to +10 % on the pixel-bound clips). Only with at least as many tasks as pixel SPEs, though:
	   fewer tasks hold fewer whole frames than there are SPEs, and every frame is split as before (measured on the
	   console with 3 tasks and 4 pixel SPEs, 4K: whole frames 5 - 16 % slower than halves) */
	tiles = d->npix >= 2 && seam > 0 && (intra || !er->show_frame || d->ntask < d->npix);
	if (tiles) {
		na = rows_order(d, s, NULL, 0xFFFFFFFFu, seam, 0, NULL);
		oa = (na + 127) & ~127u;
		nb = rows_order(d, s, NULL, 0xFFFFFFFFu, seam, 1, NULL);
		if (!na || !nb || na + nb != n) {
			fail(d, "frame %d: its records do not split at superblock column %d (%u + %u of %u bytes)", d->st_frames, seam,
			     (unsigned)na, (unsigned)nb, (unsigned)n);
			return -1;
		}
	}
	used = tiles ? oa + nb : n;
	{
		/* the superblock store 256 bytes behind the records, as in 0.3.0 only when both fit REC_CAP. No room now: the
		   frame waits for a running task's end; none runs and still no room: too large for the pool */
		const uint32_t with = ((used + 256 + 127) & ~127u) + STORE_BYTES, plain = (used + 127) & ~127u;
		const uint32_t home = d->rpool >= (uint32_t)d->ntask * REC_CAP ? (uint32_t)t * REC_CAP : POOL_NO_HOME;
		uint32_t off[NTASK_MAX], len[NTASK_MAX];
		int ord[NTASK_MAX], nl = 0;

		for (int k = 0; k < d->ntask; k++)
			if (d->tasks[k].used) {         /* (oldest first: in decode order) */
				int j = nl++;

				for (; j > 0 && d->tasks[ord[j - 1]].order > d->tasks[k].order; j--) {
					ord[j] = ord[j - 1];
					off[j] = off[j - 1];
					len[j] = len[j - 1];
				}
				ord[j] = k;
				off[j] = d->roff[k];
				len[j] = d->rlen[k];
			}
		if (!d->c.no_store && with <= REC_CAP && pool_place(off, len, nl, d->rpool, home, with, &at))
			store = 1;
		else if ((d->c.no_store || with > REC_CAP || nl == 0) && pool_place(off, len, nl, d->rpool, home, plain, &at))
			store = 0;
		else if (nl > 0) {
			if (d->rwait_at != (uint32_t)i + 1) {
				d->rwait_at = (uint32_t)i + 1;
				d->st_rec_waits++;
			}
			d->held |= 1u << T_POOLS;
			return 0;
		} else {
			fail(d, "frame %d: its records (%u bytes) do not fit the records pool (%u bytes)", d->st_frames, (unsigned)used,
			     (unsigned)d->rpool);
			return -1;
		}
		d->roff[t] = at;
		d->rlen[t] = store ? with : plain;
	}
	if (lost)                           /* (0.4.0: it is taken now - see the stand-in above) */
		slot_lost(d, i, lost, 1);
	rec = d->rmem + at;
	if (tiles ? rows_order(d, s, rec, oa, seam, 0, NULL) != na || rows_order(d, s, rec + oa, nb, seam, 1, NULL) != nb
	          : rows_order(d, s, rec, n, 0, -1, NULL) != n) {
		fail(d, "frame %d: its records changed between counting and copying", d->st_frames);
		return -1;
	}
	tk->tiles = tiles;
	if (tiles) {
		tk->na = na;
		tk->nb = nb;
		tk->oa = oa;
		tk->seam = seam;
	}
	j = &tk->job;
	pp = prog_of(d, fb);
	memset(j, 0, sizeof(*j));
	j->flags = (er->refresh_frame_flags ? PIXJ_BORDERS : 0) | PIXJ_LF_NEW;
	j->width = er->width;
	j->height = er->height;
	j->aw = (uint32_t)d->aw;
	j->ah = (uint32_t)d->ah;
	j->stride_y = (uint32_t)d->sy;
	j->stride_c = (uint32_t)d->sc;
	j->intra_frame = (uint32_t)intra;
	j->lossless = er->lossless;
	j->lf_level = er->lf_level;
	j->lf_sharpness = er->lf_sharpness;
	j->lf_delta_enabled = er->lf_delta_enabled;
	for (int k = 0; k < 4; k++)
		j->lf_ref_deltas[k] = er->lf_ref_deltas[k];
	j->lf_mode_deltas[0] = er->lf_mode_deltas[0];
	j->lf_mode_deltas[1] = er->lf_mode_deltas[1];
	j->records_bytes = n;
	j->records_ea = (uint64_t)tv9p_ea(rec);
	if (store) {                        /* (set before the halves' jobs are copied from this one) */
		j->flags |= PIXJ_SBSTORE;
		j->store_ea = (uint64_t)tv9p_ea(rec + d->rlen[t] - STORE_BYTES);
		j->store_rows = STORE_ROWS;
	}
	j->lfm_ea = (uint64_t)tv9p_ea(d->lfm[t]);
	j->cur = d->fb[fb].pf;
	j->prog_ea = (uint64_t)tv9p_ea(pp);
	for (int k = 0; k < 3; k++) {
		j->ref[k] = d->fb[intra ? fb : refs[k]].pf;
		j->ref_prog_ea[k] = intra ? 0 : (uint64_t)tv9p_ea(prog_of(d, refs[k]));
		tk->refs[k] = refs[k];
		if (refs[k] >= 0)
			d->fb[refs[k]].readers++;
	}
	tk->fb = fb;
	tk->used = 1;
	tk->left = 1 + tk->tiles;
	tk->order = d->order++;
	tk->ticks = 0;
	tk->rsx_slot1 = 0;
	tk->rsx_level = -1;
	tk->rsx_want = d->rsx_started && !d->rsx_lost && !intra;
	tk->rr.mi_rows = ((int)er->height + 7) >> 3;
	tk->rr.mi_cols = ((int)er->width + 7) >> 3;
	tk->rr.parts = 1 + tk->tiles;
	tk->rr.rec[0] = rec;
	tk->rr.bytes[0] = tk->tiles ? tk->na : n;
	tk->rr.rec[1] = rec + tk->oa;
	tk->rr.bytes[1] = tk->nb;
	tk->rr.pos[0] = tk->rr.pos[1] = 0;
	pp->rows = 0;                       /* nothing of this buffer's new frame is final yet */
	pp->lim_y = pp->lim_c = PIX_LIM_NONE;
	d->fb[fb].writing = 1;
	d->q[d->qn++] = t * 2;
	if (tk->tiles) {
		pix_prog *lp = recp_of(d, fb), *rp = halfp_of(d, fb);

		lp->rows = rp->rows = 0;
		lp->lim_y = lp->lim_c = rp->lim_y = rp->lim_c = 0;
		tk->job2 = *j;
		j->flags |= PIXJ_HALF_A;
		j->records_bytes = tk->na;
		j->rec_ea = (uint64_t)tv9p_ea(lp);
		j->peer_ea = (uint64_t)tv9p_ea(rp);
		j->seam = (uint32_t)tk->seam;
		j->prog_ea = 0;                 /* the right half's: it goes last in every row */
		tk->job2.flags |= PIXJ_HALF_B;
		tk->job2.records_ea = j->records_ea + tk->oa;
		tk->job2.records_bytes = tk->nb;
		tk->job2.rec_ea = (uint64_t)tv9p_ea(rp);
		tk->job2.peer_ea = (uint64_t)tv9p_ea(lp);
		tk->job2.seam = (uint32_t)tk->seam;
		d->q[d->qn++] = t * 2 + 1;
	}
	for (int k = 0; k < 8; k++)
		if (er->refresh_frame_flags & (1 << k)) {
			if (d->slotfb[k] >= 0)
				d->fb[d->slotfb[k]].refs--;
			d->slotfb[k] = fb;
			d->fb[fb].refs++;
		}
	{                                   /* (0.4.0) the slots it set hold its picture now: unread, not gone */
		const uint8_t m = er->refresh_frame_flags;

		if (er->frame_type == FRAME_KEY) {
			d->slot_key = m;            /* (0xFF) */
			d->key_inters = 0;
			if (!er->show_frame)
				mute_end(d);            /* (a hidden one; a shown one in show_later) */
		} else {
			d->slot_key &= (uint8_t)~m;
			d->key_inters += !intra;
		}
		d->slot_read &= (uint8_t)~m;
		d->slot_gone &= (uint8_t)~m;
	}
	if (er->show_frame && show_later(d, fb, er->frame_type == FRAME_KEY, pts) != 0)
		return -1;
	return 1;
}

static void pixel_done(tvp9 *d, int p, uint32_t word)
{
	const int e = d->run[p], t = e >> 1, part = e & 1;
	const pix_result *pr = &d->mres[p];
	ptask *tk;

	if (e < 0 || (word >> 8) != ((part ? d->tasks[t].job2.seq : d->tasks[t].job.seq) & 0xFFFF)) {
		fail(d, "an unexpected answer 0x%x from pixel SPE %d", (unsigned)word, p);
		d->hung = 1;
		return;
	}
	tk = &d->tasks[t];
	d->run[p] = -1;
	d->st_pixel_ticks += pr->ticks_total;
	d->st_t[T_RSX] += pr->ticks_wait_rsx;   /* (0.4.0) the SPE's own waits (tvp9_stats) */
	d->st_t[T_HALVES] += pr->ticks_wait_half;
	d->st_t[T_REFS] += pr->ticks_wait_prog;
	tk->ticks += pr->ticks_total;
	if (pr->status == PIX_RSX_TIMEOUT && d->rsx_started)
		rsx_lost(d, "a pixel SPE waited for a row of the RSX in vain");   /* (its frame is not shown; the stream goes on) */
	else if (pr->status != PIX_OK)
		fail(d, "frame %d: pixel SPE %d reports status %u (part %d of %d)", d->st_frames, p, (unsigned)pr->status, part + 1,
		     1 + tk->tiles);
	if (--tk->left > 0)
		return;                         /* the other half still runs */
	d->fb[tk->fb].writing = 0;
	for (int k = 0; k < 3; k++)
		if (tk->refs[k] >= 0)
			d->fb[tk->refs[k]].readers--;
	rsx_task_end(d, tk, 1);
	tk->used = 0;
	d->st_frames++;
}

/* a picture of buffer fb is released (or not handed out): the buffer may come free; one that held a picture of the
   size before a change is cleared then, as geometry() clears the others */
static void undisp(tvp9 *d, int fb)
{
	if (d->fb[fb].disp > 0 && --d->fb[fb].disp == 0 && d->fb[fb].clear) {
		memset(d->fb[fb].mem, 0, d->fb_one);
		d->fb[fb].clear = 0;
	}
}

/* (0.2.2) a key frame of another size is next and every frame before it is through: the stream goes on at the new
   size without a flush. Unlike restart(), the input, the pictures on their way out and those the app holds stay -
   they keep their own planes and size (out_pic) - and only the references go (a key frame replaces them all) */
static int pipeline_idle(const tvp9 *d)
{
	if (d->e_next != d->e_done || d->qn || d->dq_r != d->dq_w)
		return 0;
	for (int k = 0; k < d->ntask; k++)
		if (d->tasks[k].used)
			return 0;
	return 1;
}

static void soft_restart(tvp9 *d)
{
	int held = 0;

	for (int k = 0; k < NFB_MAX; k++) {
		d->fb[k].refs = d->fb[k].writing = d->fb[k].readers = 0;
		held += d->fb[k].disp > 0;
	}
	for (int k = 0; k < 8; k++)
		d->slotfb[k] = -1;
	d->slot_key = d->slot_read = d->slot_gone = 0;   /* (0.4.0: empty, the key frame next fills them all) */
	d->key_inters = 0;
	d->geo = 0;
	d->reset_next = 1;
	d->resizes++;
	tv9p_log("TEE VP9: a key frame of another size after %d frames - changing over without a flush (%d picture buffers "
	         "still the app's)", d->st_frames, held);
}

/* everything that can go on without an answer; returns 1 when something did */
/* (0.4.4) the room a frame's part of the records gets in an entropy SPE's pool: OUT_CAP; a large key frame of a stream
   above 2560 x 1472 the whole pool (by default 10 MB instead of 5). YouTube's 4K key frames have 7.3 - 9.0 bytes of
   records per byte of the frame (yt_forest4k 951 KB -> 7.20 MB, yt_fw4k 716 KB -> 6.17 MB, Norway 1 781 KB -> 6.99 MB),
   and the two SPEs share them by their 8 tile columns as each gets free, not always evenly: with 5 MB a SPE a key
   frame of about 1.2 MB could stop the decoder (RES_OUT_FULL). Such a frame waits until the frames before it are taken
   (no more memory), and that wait costs the pipeline a gap (London 4K, key frames of 330 KB: 58.7 -> 58.0 pictures/s).
   So only a key frame that could need more than OUT_CAP on one SPE takes it - at up to 9 bytes of records a byte and up
   to 3/4 of them on one SPE, one above OUT_CAP * 4 / 27 bytes (776 KB); a smaller one gets OUT_CAP as in 0.4.3.
   (0.4.5) The same up to 2560 x 1472: OUT_CAP is 4.5 MB there and the pool 13.5 MB (its slots of OUT_CAP, 0.3.1), so a
   key frame above 699 KB gets the 13.5 MB (1440p key frames: 7.0 - 8.4 bytes of records a byte, 8 tile columns). The
   slots stay the other frames' first choice; pool_place checks every place against the blocks in use.
   (0.4.6) Every frame above OUT_CAP * 4 / 27 bytes, a key frame or not, gets what it may need: size * 27 / 4 (9 bytes
   of records a byte, 3/4 of them on one SPE), at most the whole pool. Large inter frames have as many records a byte
   as key frames (hidden alt-refs with film grain: 7.4 - 8.3): TEE Vanced's Blackmagic 4K stream has one of 1579296
   bytes with 11630256 bytes of records, and 0.4.5 stopped there (5 MB a SPE). And a large key frame that needs less
   than the whole pool no longer waits for every frame before it, only until its need is free (1440p: one of 1 MB
   needs 6.75 of the 13.5 MB). Smaller frames get OUT_CAP as before */
static uint32_t ent_need(const tvp9 *d, const in_frame *f)
{
	uint64_t need;

	if (d->epool <= OUT_CAP || (uint64_t)f->size * 27 <= (uint64_t)OUT_CAP * 4)
		return OUT_CAP;
	need = ((uint64_t)f->size * 27 / 4 + 127) & ~(uint64_t)127;
	return need < d->epool ? (uint32_t)need : d->epool;
}

/* (0.3.1) room for the next frame (slot) in every entropy SPE's pool: need bytes each (ent_need), beside the frames
   sent and not taken yet. 1 found (at[k]) */
static int ent_place(const tvp9 *d, int slot, uint32_t need, uint32_t *at)
{
	for (int k = 0; k < d->nent; k++) {
		uint32_t off[DEPTH], len[DEPTH];
		int nl = 0;

		for (int i = d->e_done; i < d->e_next && nl < DEPTH; i++) {
			off[nl] = d->eoff[k][i % DEPTH];
			len[nl++] = d->elen[k][i % DEPTH];
		}
		if (!pool_place(off, len, nl, d->epool, need == OUT_CAP && d->epool >= DEPTH * OUT_CAP ? (uint32_t)slot * OUT_CAP : POOL_NO_HOME,
		                need, &at[k]))
			return 0;
	}
	return 1;
}

/* (0.4.8) the queued pixel jobs to the free pixel SPEs, in decode order: from advance before take_frame copies the next
   frame's records (an SPE that came free waited through that copy: 1.5 ms a 4K frame, 9 - 12 ms a 4K alt-ref or key
   frame) and again after it. -1: a mailbox refused a job (the decoder is hung) */
static int pix_dispatch(tvp9 *d, int *moved)
{
	for (int p = 0; p < d->npix && d->qn > 0 && !d->hung; p++)
		if (d->run[p] < 0) {
			const int e = d->q[0];
			ptask *tk = &d->tasks[e >> 1];
			pix_job *j = (e & 1) ? &tk->job2 : &tk->job;

			if (tk->rsx_want && !tk->rsx_slot1) {
				d->held |= 1u << T_SLOTS;   /* (0.4.0) */
				break;                      /* its slot at the RSX comes with another frame's end */
			}

			memmove(d->q, d->q + 1, sizeof(int) * (size_t)(--d->qn));
			j->seq = ++d->seq;
			j->result_ea = (uint64_t)tv9p_ea(&d->mres[p]);
			tv9p_sync();
			if (tv9p_spe_send(d->nent + p, tv9p_ea(j)) != 0) {
				fail(d, "pixel SPE %d's mailbox refused a job", p);
				d->hung = 1;
				return -1;
			}
			d->run[p] = e;
			*moved = 1;
		}
	return 0;
}

static int advance(tvp9 *d)
{
	const int stopping = d->failed || d->cmd_flush || d->cmd_close;
	int moved = 0;

	d->held = 0;                        /* (0.4.0) what holds the pipeline up: as this call leaves it (tvp9_stats) */
	/* pictures the app is done with */
	while (d->rel_r != d->rel_w) {
		const int fb = d->relq[d->rel_r % RELQ].fb, gen = d->relq[d->rel_r % RELQ].gen;

		if (gen == d->gen && fb >= 0 && fb < d->nfb)
			undisp(d, fb);
		d->rel_r++;
		moved = 1;
	}
	if (stopping) {
		/* nothing new starts. A frame whose left half runs must get its right half too (the halves wait for each
		   other's rows); the frames behind it in the queue have not begun and are dropped. Frames a running job
		   reads were sent before it, so they are running or done */
		if (d->qn > 0)
			d->qn = (d->q[0] & 1) ? 1 : 0;
	}
	/* entropy: up to `lead` frames ahead, every SPE its share of the tile columns */
	while (!stopping && d->in_sent != d->in_w && d->e_next - d->e_done < d->lead &&
	       (!d->c.max_pictures || d->st_pictures + (int)(d->dq_w - d->dq_r) < d->c.max_pictures)) {
		const int slot = d->e_next % DEPTH;
		in_frame *const f = &d->inq[d->in_sent % INQ];

		uint32_t at[MAX_ENT], need;

		if (f->newsize) {                   /* (0.2.2) the frames before it go through first, then the size changes */
			if (!pipeline_idle(d))
				break;
			soft_restart(d);
			f->newsize = 0;
		}
		need = ent_need(d, f);              /* (0.4.6: a large frame what it may need, at most the whole pool) */
		if (!ent_place(d, slot, need, at)) {   /* (0.3.1) room comes with an answer or a frame taken */
			if (d->ewait_at != (uint32_t)d->e_next + 1) {
				d->ewait_at = (uint32_t)d->e_next + 1;
				d->st_ent_waits++;
			}
			d->held |= 1u << T_POOLS;
			break;
		}

		d->fseq++;
		for (int k = 0; k < d->nent; k++) {
			vp9_job *j = &d->jobs[k][slot];

			memset(j, 0, sizeof(*j));
			j->seq = ++d->seq;
			j->flags = d->reset_next ? JOB_RESET : 0;
			j->frame_size = f->size;
			j->data_size = f->padded;
			j->data_ea = (uint64_t)tv9p_ea(d->inbuf + f->off);
			d->eoff[k][slot] = at[k];
			d->elen[k][slot] = need;
			j->out_ea = (uint64_t)tv9p_ea(d->emem[k] + at[k]);
			j->out_cap = need;
			j->part = (uint32_t)k;
			j->parts = (uint32_t)d->nent;
			j->fseq = d->fseq;
			j->mv_ea[0] = (uint64_t)tv9p_ea(d->mvmem[0]);
			j->mv_ea[1] = (uint64_t)tv9p_ea(d->mvmem[1]);
			j->xchg_ea = (uint64_t)tv9p_ea(d->xchgmem);
			j->result_ea = (uint64_t)tv9p_ea(&d->results[k][slot]);
			j->mv_bytes = MV_BYTES;
			j->rowoff_ea = (uint64_t)tv9p_ea(d->rowoffmem[slot]);
		}
		d->reset_next = 0;
		d->slot_in[slot] = d->in_sent;
		tv9p_sync();
		for (int k = 0; k < d->nent; k++)
			if (tv9p_spe_send(k, tv9p_ea(&d->jobs[k][slot])) != 0) {
				fail(d, "entropy SPE %d's mailbox refused a job", k);
				d->hung = 1;
				return 1;
			}
		d->e_next++;
		d->in_sent++;
		moved = 1;
	}
	/* (0.4.8) the jobs already queued first: a free pixel SPE does not wait for the next frame's record copy */
	if (!d->rsx_started && pix_dispatch(d, &moved) < 0)
		return 1;
	/* the frames all entropy SPEs have answered, in order */
	while (!stopping && !d->failed && d->e_done < d->e_next && d->e_got[d->e_done % DEPTH] == d->nent) {
		const int rc = take_frame(d, d->e_done);
		double e = 0;

		if (rc <= 0)
			break;
		for (int k = 0; k < d->nent; k++)
			if (d->results[k][d->e_done % DEPTH].ticks_total > e)
				e = d->results[k][d->e_done % DEPTH].ticks_total;
		d->st_entropy_ticks += e;
		d->e_got[d->e_done % DEPTH] = 0;
		d->e_done++;
		tv9p_sync();
		d->in_done++;                   /* the frame's bytes are free (the input goes on in order) */
		moved = 1;
	}
	if (d->rsx_started && !d->rsx_lost && rsx_mc_failed())
		rsx_lost(d, "the RSX did not take its commands");
	if (d->rsx_lost)
		rsx_lost_tick(d);
	if (!stopping && d->rsx_started)
		moved |= rsx_assign(d);
	/* pixel jobs to the free pixel SPEs, in decode order */
	if (pix_dispatch(d, &moved) < 0)
		return 1;
	/* the shown frames whose pixels are done, in order, to the app */
	while (!stopping && d->dq_r != d->dq_w && (d->dq[d->dq_r % DQ].fb < 0 || !d->fb[d->dq[d->dq_r % DQ].fb].writing)) {
		out_pic *o = &d->outq[d->out_w % OUTQ];

		if (d->dq[d->dq_r % DQ].fb < 0 || d->dq[d->dq_r % DQ].bad) {
			/* (rsx_lost) not a picture to show: its buffer is free again, its number is used; (0.3.2) a skipped frame */
			if (d->dq[d->dq_r % DQ].fb >= 0)
				undisp(d, d->dq[d->dq_r % DQ].fb);
			d->pic_index++;
			d->dq_r++;
			moved = 1;
			continue;
		}
		if (d->out_w - d->out_r >= OUTQ)
			break;
		o->fb = d->dq[d->dq_r % DQ].fb;
		o->key = d->dq[d->dq_r % DQ].key;
		o->pts = d->dq[d->dq_r % DQ].pts;
		o->pf = d->fb[o->fb].pf;
		o->w = d->w;
		o->h = d->h;
		o->sy = d->sy;
		o->sc = d->sc;
		o->gen = d->gen;
		o->index = d->pic_index++;
		d->dq_r++;
		tv9p_sync();
		d->out_w++;
		d->st_pictures++;
		moved = 1;
	}
	return moved;
}

/* SPE jobs out and not answered */
static int outstanding(const tvp9 *d)
{
	int n = 0;

	for (int k = 0; k < d->nent; k++)
		n += d->e_next - d->e_ans[k];
	for (int p = 0; p < d->npix; p++)
		n += d->run[p] >= 0;
	return n;
}

/* a flush: everything fed and not shown is gone, the next frame starts a stream */
static void restart(tvp9 *d)
{
	d->in_sent = d->in_w;
	d->in_done = d->in_w;
	d->e_next = d->e_done = 0;
	for (int k = 0; k < MAX_ENT; k++)
		d->e_ans[k] = 0;
	for (int k = 0; k < DEPTH; k++)
		d->e_got[k] = 0;
	for (int k = 0; k < NTASK_MAX; k++) {
		rsx_task_end(d, &d->tasks[k], 0);   /* (a frame given up keeps no slot at the RSX) */
		d->tasks[k].used = 0;
	}
	d->qn = 0;
	for (int k = 0; k < NFB_MAX; k++)
		d->fb[k].refs = d->fb[k].writing = d->fb[k].readers = d->fb[k].disp = 0;
	for (int k = 0; k < 8; k++)
		d->slotfb[k] = -1;
	d->slot_key = d->slot_read = d->slot_gone = 0;   /* (0.4.0; gone_off stays until tvp9_close) */
	d->key_inters = 0;
	d->dq_r = d->dq_w = 0;
	d->pic_index = 0;
	d->geo = 0;
	d->reset_next = 1;
	d->drained = 0;
	d->mute = 0;                        /* (the next stream starts with a key frame; rsx_lost stays) */
	d->muted = 0;
	d->life_frames += d->st_frames;     /* (0.4.0) what came before, for the line at tvp9_close */
	d->life_pictures += d->st_pictures;
	d->life_buf_waits += d->st_buf_waits;
	d->life_refs_freed += d->st_refs_freed;
	d->life_refs_lost += d->st_refs_lost;
	d->st_refs_freed = d->st_refs_lost = 0;
	for (int k = 0; k < T_N; k++) {
		d->life_t[k] += d->st_t[k];
		d->st_t[k] = 0;
	}
	d->st_frames = d->st_pictures = d->st_dropped = d->st_rsx_frames = 0;
	d->st_ent_waits = d->st_rec_waits = 0;
	d->st_skipped = 0;
	d->st_buf_waits = 0;
	d->ewait_at = d->rwait_at = d->bwait_at = 0;
	d->st_entropy_ticks = d->st_pixel_ticks = 0;
	d->gen++;                           /* pictures of before are not the app's any more */
	tv9p_sync();
}

/* (0.4.0) what the decoder's thread waits for now (1 << T_*; tvp9_stats): advance() could not go on. Nothing while it
   stops; the stream's own reasons (idle, input) from its first frame on and up to its end */
static unsigned waits_for(const tvp9 *d, int out)
{
	unsigned w = out ? 1u << T_BUSY : 0;

	if (d->failed || d->cmd_flush || d->cmd_close)
		return w;
	w |= d->held;
	if (d->e_next > 0 && !d->eos) {
		int ent_idle = 1;

		for (int k = 0; k < d->nent; k++)
			ent_idle &= d->e_ans[k] == d->e_next;
		if (!out)
			w |= 1u << T_IDLE;
		if (ent_idle && d->in_sent == d->in_w && d->e_next - d->e_done < d->lead &&
		    (!d->c.max_pictures || d->st_pictures + (int)(d->dq_w - d->dq_r) < d->c.max_pictures))
			w |= 1u << T_INPUT;
	}
	return w;
}

static void decoder_thread(void *arg)
{
	tvp9 *d = arg;
	const int timeout_us = (d->c.timeout_ms > 0 ? d->c.timeout_ms : 10000) * 1000;
	uint64_t t_end = 0;                 /* (0.4.0) when its last wait ended */

	for (;;) {
		int spe = 0, r, out;
		uint32_t word = 0;
		uint64_t t0;
		unsigned why;

		while (advance(d))
			;
		out = outstanding(d);
		if (!out) {
			if (d->cmd_close)
				break;
			if (d->cmd_flush && !d->flush_ack) {
				restart(d);
				d->flushes++;
				d->flush_ack = 1;
				tv9p_sync();
			}
			if (d->eos && !d->drained && !d->cmd_flush && d->in_sent == d->in_w && d->e_done == d->e_next && d->qn == 0 &&
			    d->dq_r == d->dq_w) {
				d->drained = 1;         /* (the pictures in the output queue are still the app's to fetch) */
				tv9p_sync();
			}
		}
		if (d->hung && d->cmd_close)
			break;
		why = waits_for(d, out);
		t0 = tv9p_ticks();
		if (t_end)
			d->st_t[T_PPU] += (double)(t0 - t_end);
		r = tv9p_wait(out && !d->hung ? timeout_us : 20000, &spe, &word);
		t_end = tv9p_ticks();
		for (int k = 0; why; k++, why >>= 1)   /* (0.4.0) the wait to its reasons */
			if (why & 1)
				d->st_t[k] += (double)(t_end - t0);
		if (r == 1) {
			if (spe < d->nent) {
				const int slot = d->e_ans[spe] % DEPTH;

				if (d->e_ans[spe] >= d->e_next || (word >> 8) != (d->jobs[spe][slot].seq & 0xFFFF)) {
					fail(d, "an unexpected answer 0x%x from entropy SPE %d", (unsigned)word, spe);
					d->hung = 1;
				} else {
					const uint32_t ob = d->results[spe][slot].out_bytes, cap = d->jobs[spe][slot].out_cap;

					d->elen[spe][slot] = ob < cap ? (ob + 127) & ~127u : cap;   /* (0.3.1) the rest is free (0.4.4: of its
					                                                               room, ent_need) */
					d->e_got[slot]++;
					d->e_ans[spe]++;
				}
			} else if (spe < d->nent + d->npix)
				pixel_done(d, spe - d->nent, word);
		} else if (r == 0 && out && !d->hung) {
			fail(d, "an SPE did not answer within %d ms (%d jobs out)", timeout_us / 1000, out);
			d->hung = 1;
		} else if (r < 0 && !d->hung) {
			fail(d, "the event queue failed");
			d->hung = 1;
		}
	}
}

/* ---- open, close, flush -------------------------------------------------------------------------------------- */

static void free_all(tvp9 *d)
{
	for (int k = 0; k < MAX_ENT; k++)
		tv9p_free(d->emem[k]);
	tv9p_free(d->rmem);
	for (int s = 0; s < DEPTH; s++)
		tv9p_free(d->rowoffmem[s]);
	for (int k = 0; k < NTASK_MAX; k++)
		tv9p_free(d->lfm[k]);
	tv9p_free(d->mvmem[0]);
	tv9p_free(d->mvmem[1]);
	tv9p_free(d->xchgmem);
	tv9p_free(d->progmem);
	tv9p_free(d->inbuf);
#ifdef TV9_RSX
	if (d->rsx_on)
		rsx_mc_release();               /* (its surfaces; the picture block's mapping) */
#endif
	if (d->pic_own)
		tv9p_free(d->pic_mem);
	tv9p_free(d);
}

tvp9 *tvp9_open(const tvp9_config *c, char *err, int errlen)
{
	tvp9 *d;
	int ok = 1;

#define OPEN_FAIL(...) do { if (err && errlen > 0) snprintf(err, (size_t)errlen, __VA_ARGS__); if (d) free_all(d); return NULL; } while (0)
	d = NULL;
	if (!c || (c->entropy_spes != 1 && c->entropy_spes != 2) || c->pixel_spes < 1 || c->pixel_spes > MAX_PIX ||
	    c->entropy_spes + c->pixel_spes > TV9P_MAX_SPES || c->max_width < 64 || c->max_height < 64 ||
	    c->max_width > 4096 || c->max_height > 2304)
		OPEN_FAIL("the configuration is not one the decoder takes");
	/* (0.4.0) one entropy SPE writes a whole frame's records into its OUT_CAP: above 2560 x 1472 that is 5 MB, and
	   YouTube's 4K key frames need up to 7198608 bytes on one SPE (yt_forest4k's first frame; yt_fw4k's 6169936) -
	   such a stream would stop at its first frame (RES_OUT_FULL). Refused here rather than there */
	if (c->entropy_spes == 1 && cfg_big(c))
		OPEN_FAIL("one entropy SPE takes up to 2560 x 1472 (it has 5 MB for a larger frame's records, a 4K key frame up "
		          "to 7 MB): entropy_spes = 2 for %d x %d", c->max_width, c->max_height);
	d = tv9p_alloc(sizeof(*d), 128);
	if (!d)
		OPEN_FAIL("no memory");
	memset(d, 0, sizeof(*d));
	d->c = *c;
	d->nent = c->entropy_spes;
	d->npix = c->pixel_spes;
	d->lead = cfg_lead(c);
	d->ntask = cfg_tasks(c);
	d->nfb = cfg_pictures(c);
	d->in_cap = c->input_bytes ? (c->input_bytes + 127) & ~127u : 6u << 20;
	d->fb_cap = fb_size(c->max_width, c->max_height, NULL, NULL, NULL, NULL);
	cfg_caps(c, &d->rec_cap, &d->out_cap, &d->mv_bytes, &d->store_cols, &d->epool, &d->rpool);
	d->pic_bytes = tvp9_picture_memory_size(c);
	tv9p_set_log(c->log);
	if (c->picture_memory) {
		if (((uintptr_t)c->picture_memory & 0xFFFFF) || c->picture_memory_bytes < d->pic_bytes)
			OPEN_FAIL("the picture memory must be 1 MB aligned and hold %u bytes", (unsigned)d->pic_bytes);
		d->pic_mem = c->picture_memory;
	} else {
		d->pic_mem = tv9p_alloc(d->pic_bytes, 1 << 20);
		d->pic_own = 1;
	}
	for (int k = 0; k < d->nent; k++)
		ok &= (d->emem[k] = tv9p_alloc(d->epool, 128)) != NULL;
	ok &= (d->rmem = tv9p_alloc(d->rpool, 128)) != NULL;
	for (int s = 0; s < DEPTH; s++)
		ok &= (d->rowoffmem[s] = tv9p_alloc(VP9_ROWOFF_BYTES, 128)) != NULL;
	for (int k = 0; k < d->ntask; k++)
		ok &= (d->lfm[k] = tv9p_alloc(lfm_bytes(c), 128)) != NULL;
	ok &= (d->mvmem[0] = tv9p_alloc(MV_BYTES, 128)) != NULL;
	ok &= (d->mvmem[1] = tv9p_alloc(MV_BYTES, 128)) != NULL;
	ok &= (d->xchgmem = tv9p_alloc(VP9_XCHG_BYTES, 128)) != NULL;
	ok &= (d->progmem = tv9p_alloc((size_t)NFB_MAX * 256, 128)) != NULL;
	ok &= (d->inbuf = tv9p_alloc(d->in_cap, 128)) != NULL;
	if (!ok || !d->pic_mem)
		OPEN_FAIL("no memory: the decoder needs %u MB for its pictures and %u MB beside them",
		          (unsigned)(d->pic_bytes >> 20), (unsigned)(tvp9_memory_size(c) >> 20));
	if (c->rsx) {
#ifdef TV9_RSX
		/* as the test application's timing runs: compact vertices, the fragment program W3T, the surface in cells of
		   192 x 32, no wait of the RSX for its back end, a marker in main memory after every row */
		rsx_mc_compact(1);
		rsx_mc_compound(0);
		rsx_mc_short(2);
		rsx_mc_strips(1);
		rsx_mc_sync(0);
		rsx_mc_row_flush(0);
		rsx_mc_row_marker(1);
		rsx_mc_sizes(0);
		/* (0.3.1; before the surfaces: one a slot) above 2560 x 1472 two: as fast as three on the 4K samples, 12 MB less */
		rsx_mc_slots(c->rsx_slots ? c->rsx_slots : d->rec_cap > (5u << 20) ? 2 : RSX_MC_SLOTS);
		if (rsx_mc_prealloc((c->max_width + 63) & ~63, (c->max_height + 63) & ~63) != 0)
			OPEN_FAIL("no memory for the RSX's prediction surfaces");
		d->rsx_on = 1;
#else
		OPEN_FAIL("this build of the decoder has no RSX part (tvp9_config.rsx)");
#endif
	}
	memset(d->xchgmem, 0, VP9_XCHG_BYTES);
	memset(d->progmem, 0, (size_t)NFB_MAX * 256);
	for (int p = 0; p < MAX_PIX; p++)
		d->run[p] = -1;
	restart(d);
	d->skip_pts = INT64_MIN;
	if (tv9p_init() != 0)
		OPEN_FAIL("the SPU programs or the event queue did not come");
	if (tv9p_spes_start(d->nent, d->npix) != 0) {
		tv9p_shutdown();
		OPEN_FAIL("the SPEs did not start (%d entropy + %d pixel)", d->nent, d->npix);
	}
	d->thread = tv9p_thread_start(decoder_thread, d, 1000, "teevp9");
	if (!d->thread) {
		tv9p_spes_stop(0);
		tv9p_shutdown();
		OPEN_FAIL("the decoder's thread did not start");
	}
#undef OPEN_FAIL
	{
		char m_ep[24], m_rp[24];        /* (0.4.0: integers only, the caller's thread may end - see mib_text) */

		tv9p_log("TEE VP9 %s: %d entropy + %d pixel SPEs, %d picture buffers (%u MB), %u MB beside them (records: %d x %s MB "
		         "entropy, %s MB tasks); %d frames ahead, %d tasks", TEE_VP9_VERSION, d->nent, d->npix, d->nfb,
		         (unsigned)(d->pic_bytes >> 20), (unsigned)(tvp9_memory_size(c) >> 20), d->nent, mib_text(m_ep, d->epool, 1),
		         mib_text(m_rp, d->rpool, 1), d->lead, d->ntask);
	}
	memory_note(d, 0, 0);               /* (0.4.0; the thread touches it only from the first key frame on) */
	return d;
}

/* (0.4.0) the line at tvp9_close (tee_vp9.h): where the time went since tvp9_open - the parts before the flushes and
   since the last one together (tvp9_stats has the last part) */
static void waits_line(const tvp9 *d)
{
	const double mhz = tv9p_tick_mhz();
	char t[T_N][24];                    /* (integers only, also in the app's thread: see mib_text) */

	for (int k = 0; k < T_N; k++)
		ms_text(t[k], d->life_t[k] + d->st_t[k], mhz);
	tv9p_log("tee_vp9 waits: buffers %s ms, input %s ms, rsx %s ms, halves %s ms, idle %s ms; tasks %s ms, pools %s ms, "
	         "rsx slots %s ms, refs %s ms; ppu %s ms, busy %s ms - %d frames (%d waited for a buffer), %d pictures since "
	         "tvp9_open, %d flushes (rsx, halves, refs: the pixel SPEs' time, summed)", t[T_BUFFERS], t[T_INPUT], t[T_RSX],
	         t[T_HALVES], t[T_IDLE], t[T_TASKS], t[T_POOLS], t[T_SLOTS], t[T_REFS], t[T_PPU], t[T_BUSY],
	         d->life_frames + d->st_frames, d->life_buf_waits + d->st_buf_waits, d->life_pictures + d->st_pictures,
	         d->flushes);
}

/* (0.4.0) ... and the picture buffers given back from key frame slots no frame read (slot_give_back), since tvp9_open */
static void refs_line(const tvp9 *d)
{
	tv9p_log("tee_vp9 refs: %d picture buffers given back from key frame slots no frame had read, %d frames read such a "
	         "slot later (their pictures and those up to the next key frame not handed out) since tvp9_open",
	         d->life_refs_freed + d->st_refs_freed, d->life_refs_lost + d->st_refs_lost);
}

void tvp9_close(tvp9 *d)
{
	if (!d)
		return;
	d->cmd_close = 1;
	tv9p_sync();
	tv9p_wake();
	tv9p_thread_join(d->thread);
	waits_line(d);                      /* (0.4.0) */
	refs_line(d);
#ifdef TV9_RSX
	if (d->rsx_on) {
		for (int k = 0; k < NTASK_MAX; k++)
			rsx_task_end(d, &d->tasks[k], 0);
		if (d->rsx_started) {
			rsx_mc_stop();
			rsx_mc_report("tee_vp9");
		}
	}
#endif
	tv9p_spes_stop(d->hung);
	tv9p_shutdown();
	free_all(d);
}

int tvp9_flush(tvp9 *d)
{
	int waited = 0;

	if (!d || d->failed)
		return -1;
	d->flush_ack = 0;
	d->cmd_flush = 1;
	tv9p_sync();
	tv9p_wake();
	while (!d->flush_ack && !d->failed && waited < 15000) {
		tv9p_sleep_us(1000);
		waited++;
		if (!(waited & 15))
			tv9p_wake();
	}
	if (!d->flush_ack) {
		if (!d->failed)
			fail(d, "a flush did not finish");
		return -1;
	}
	d->started = 0;
	d->fed_w = d->fed_h = 0;
	d->ring_w = 0;
	d->eos = 0;
	d->skip_pts = INT64_MIN;            /* (0.3.2) the new position's clock is not known yet */
	d->drained = 0;                     /* (the decoder's thread sets it only while no flush is asked for) */
	tv9p_sync();
	d->cmd_flush = 0;
	tv9p_sync();
	tv9p_wake();
	return 0;
}

/* ---- pictures (the app's display thread) --------------------------------------------------------------------- */

int tvp9_get_picture(tvp9 *d, tvp9_picture *pic)
{
	if (!d || !pic)
		return -1;
	while (d->out_r != d->out_w) {
		const out_pic *o = &d->outq[d->out_r % OUTQ];

		if (o->gen != d->gen) {         /* from before a flush */
			d->out_r++;
			continue;
		}
		pic->y = (const uint8_t *)(uintptr_t)o->pf.y;
		pic->u = (const uint8_t *)(uintptr_t)o->pf.u;
		pic->v = (const uint8_t *)(uintptr_t)o->pf.v;
		pic->stride_y = o->sy;
		pic->stride_c = o->sc;
		pic->width = o->w;
		pic->height = o->h;
		pic->pts = o->pts;
		pic->index = o->index;
		pic->key_frame = o->key;
		pic->offset_y = (uint32_t)(pic->y - d->pic_mem);
		pic->offset_u = (uint32_t)(pic->u - d->pic_mem);
		pic->offset_v = (uint32_t)(pic->v - d->pic_mem);
		pic->out_ = o->fb;
		pic->gen_ = o->gen;
		tv9p_sync();
		d->out_r++;
		tv9p_sync();
		tv9p_wake();                    /* (the output queue has room again) */
		return 1;
	}
	return d->failed || d->drained ? -1 : 0;
}

void tvp9_release_picture(tvp9 *d, const tvp9_picture *pic)
{
	if (!d || !pic || pic->gen_ != d->gen || d->rel_w - d->rel_r >= RELQ)
		return;
	d->relq[d->rel_w % RELQ].fb = pic->out_;
	d->relq[d->rel_w % RELQ].gen = pic->gen_;
	tv9p_sync();
	d->rel_w++;
	tv9p_sync();
	tv9p_wake();
}

void tvp9_copy_i420(const tvp9_picture *pic, uint8_t *dst)
{
	const int cw = (pic->width + 1) / 2, ch = (pic->height + 1) / 2;

	for (int r = 0; r < pic->height; r++, dst += pic->width)
		memcpy(dst, pic->y + (size_t)r * (size_t)pic->stride_y, (size_t)pic->width);
	for (int r = 0; r < ch; r++, dst += cw)
		memcpy(dst, pic->u + (size_t)r * (size_t)pic->stride_c, (size_t)cw);
	for (int r = 0; r < ch; r++, dst += cw)
		memcpy(dst, pic->v + (size_t)r * (size_t)pic->stride_c, (size_t)cw);
}

/* ---- questions ----------------------------------------------------------------------------------------------- */

const char *tvp9_error(const tvp9 *d)
{
	return d && d->failed ? d->err : NULL;
}

void tvp9_picture_memory(const tvp9 *d, void **base, size_t *size)
{
	if (base)
		*base = d->pic_mem;
	if (size)
		*size = d->pic_bytes;
}

int tvp9_size(const tvp9 *d, int *width, int *height)
{
	if (!d || !d->geo)
		return 0;
	if (width)
		*width = d->w;
	if (height)
		*height = d->h;
	return 1;
}

int tvp9_pictures_decoded(const tvp9 *d)
{
	return d ? d->st_pictures : 0;
}

void tvp9_skip_before(tvp9 *d, int64_t pts)
{
	if (d)
		d->skip_pts = pts;              /* (one aligned 64-bit store: the decoder's thread reads it whole) */
}

void tvp9_get_stats(const tvp9 *d, tvp9_stats *s)
{
	const double mhz = tv9p_tick_mhz();

	memset(s, 0, sizeof(*s));
	if (!d)
		return;
	s->frames = d->st_frames;
	s->pictures = d->st_pictures;
	s->dropped = d->st_dropped;
	s->rsx_frames = d->st_rsx_frames;
	s->entropy_waits = d->st_ent_waits;
	s->records_waits = d->st_rec_waits;
	s->skipped = d->st_skipped;
	s->buffer_waits = d->st_buf_waits;
	s->refs_freed = d->st_refs_freed;
	s->refs_lost = d->st_refs_lost;
	if (s->frames > 0 && mhz > 0) {
		/* the SPEs count decrementer ticks, the PPU its timebase: the same 79.8 MHz on the PS3. (0.3.2) The entropy
		   stage parses the skipped frames too */
		s->entropy_ms = d->st_entropy_ticks / (s->frames + s->skipped) / mhz / 1000.0;
		s->pixel_ms = d->st_pixel_ticks / s->frames / mhz / 1000.0;
		if (d->st_t[T_BUSY] > 0)
			s->fps = s->frames / (d->st_t[T_BUSY] / mhz / 1e6);
	}
	if (mhz > 0) {                      /* (0.4.0) where the time went */
		const double f = 1.0 / (mhz * 1000.0);

		s->wait_buffers_ms = d->st_t[T_BUFFERS] * f;
		s->wait_input_ms = d->st_t[T_INPUT] * f;
		s->idle_ms = d->st_t[T_IDLE] * f;
		s->wait_tasks_ms = d->st_t[T_TASKS] * f;
		s->wait_pools_ms = d->st_t[T_POOLS] * f;
		s->wait_slots_ms = d->st_t[T_SLOTS] * f;
		s->busy_ms = d->st_t[T_BUSY] * f;
		s->ppu_ms = d->st_t[T_PPU] * f;
		s->wait_rsx_ms = d->st_t[T_RSX] * f;
		s->wait_halves_ms = d->st_t[T_HALVES] * f;
		s->wait_refs_ms = d->st_t[T_REFS] * f;
	}
}

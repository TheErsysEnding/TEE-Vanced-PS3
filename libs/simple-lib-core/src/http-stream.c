// http-stream - the seekable HTTP(S) streaming engine behind openHttpStream (see http.h).
//
// Each open gets its own 4 MB ring buffer and a background prefetch thread that keeps the ring filled ahead
// of the reader, so a network dip drains the buffer instead of stalling playback; a seek off the buffered
// window makes the prefetch reconnect with a fresh range request. One per-stream stateLock guards the ring
// window and read position. This TU owns all the streaming's malloc + threads and is pulled ONLY when a
// caller references openHttpStream — the light one-shot path in http.c stays free of it (see http-internal.h).

#include "http.h"
#include "http-internal.h"       // DEFAULT_UA, getActiveTransport
#include "thread.h"              // lock + thread helpers
#include "string-utilities.h"    // strCopy
#include "dbg.h"

#include <stdlib.h>
#include <string.h>
#include <sys/sys_time.h>   // sys_time_get_system_time (slow-transfer diagnostics)

#define HTTP_URL_MAX 2048
#define MAX_STREAMS  4

// the ring keeps a window of streamed bytes indexed by file offset % RING_SIZE. the prefetch thread fills
// it forward to PREFETCH_AHEAD past the read position; the rest is history for small back-reads. A read
// position more than FORWARD_RECONNECT past the window is treated as a seek.
#define RING_SIZE         (4 * 1024 * 1024)   // a stream's ring unless its opener allows more (setHttpStreamRingMax)
#define PREFETCH_AHEAD    (2 * 1024 * 1024)   // ... and how far its prefetch may run ahead
// (TEE Vanced V3.1.1 Test 4) a stream whose opener allows more gets a ring for PREFETCH_SECONDS of its media plus
// RING_HISTORY behind the reader: with 2 MB ahead, 1080p60 at 6 Mbit/s had 2.7 s to bridge a dip, and on TEE's WLAN
// (5.6 - 6.4 Mbit/s, 3 at times) the picture starved every few seconds while the sound went on.
#define RING_HISTORY      (2 * 1024 * 1024)
#define LINK_SAMPLE_US    1000000ull   // the download speed is worked out from every second spent receiving
#define PREFETCH_CHUNK    (8 * 1024)   // bytes per recv step; small keeps seek-reconnect reaction snappy
#define FORWARD_RECONNECT (1 * 1024 * 1024)
#define SEEK_COAST_BYTES  (256 * 1024)   // a forward seek gap this small streams through faster than a reconnect
#define PREFETCH_ERROR_RETRIES 3       // reconnects to try on a failed recv/open before latching an error

// a query-range host (see usesQueryRange) serves exactly six requests per address and then refuses every
// one after it, measured on 2026-08-19: the budget does not refill with time, and a freshly resolved
// address will not serve a request that starts part way in. so a refusal is final for that address - the
// stream fails rather than retrying, because retrying can only hammer a server that will never say yes.
// windows are sized in seconds of the stream's own media so those six cover as much as they can.
#define RANGE_WINDOW     (4 * 1024 * 1024)   // upper bound on one request, whatever the byte rate says
#define PREFETCH_SECONDS 20   // media the prefetch may run ahead of the reader
#define WINDOW_SECONDS   10   // media one request asks for

// (TEE Vanced V3.0.0) the next window is opened ahead, on a helper thread (see nextWindowThread)
#define NEXT_IDLE    0   // none asked for
#define NEXT_OPENING 1   // its handshake is under way
#define NEXT_READY   2   // open, waiting for the current window to run out
#define NEXT_FAILED  3   // it did not open: the window's end opens one the usual way
#define PREOPEN_LEFT (1536 * 1024)   // bytes left in the current window when the next one's handshake starts
#define RATE_LOG_US  10000000ull     // a fetching stream's throughput line, every 10 s


// prefetch-thread idle/backoff waits, in milliseconds.
#define ERROR_IDLE_MS        20   // latched failure: idle until the reader closes the stream
#define RECONNECT_BACKOFF_MS 100  // wait after a failed reopen before trying again
#define PREFETCH_IDLE_MS     4    // buffered far enough ahead (or at eof): brief idle
#define READER_WAIT_MS       2    // reader has nothing buffered yet: let the prefetch catch up

struct HttpStream {
   int              inUse;
   char             url[HTTP_URL_MAX];
   uint8_t         *ring;
   uint64_t         position;      // reader's logical read position (guarded by stateLock)
   uint64_t         ringStart;     // lowest file offset still in the ring (prefetch advances it)
   uint64_t         ringEnd;       // one past the highest streamed byte
   uint64_t         size;          // total resource size (0 if unknown)
   void            *conn;          // this stream's transport connection (prefetch-thread owned)
   uint64_t         connEnd;       // one past the last byte the open connection serves (prefetch-thread owned)
   int              rangeInQuery;  // ask for the byte window in the url instead of a Range header (see usesQueryRange)
   uint64_t         bytesPerSecond; // the media's own byte rate, 0 if unknown: paces requests on a query-range host
   int              slot;          // index in streams[], so the log can tell one stream from another
   int              refused;       // the last open was turned down by the server, not broken by the network
   int              emptyWindows;  // consecutive connections that ended without delivering anything
   int              needReconnect; // reader -> prefetch: position moved off the window, reopen there
   int              errorRetries;  // consecutive failed recv/reconnect attempts (reset on progress)
   volatile int     running;       // prefetch thread runs while set
   volatile int     atEof;         // stream reached its end
   volatile int     error;         // a transaction/recv failed beyond retry
   volatile int     cancelled;     // the owner is closing it: a waiting read returns -1 at once (cancelHttpStream)
   int              lockReady;     // stateLock created
   sys_lwmutex_t    stateLock;     // guards ring window + position + flags
   sys_ppu_thread_t prefetchThread;
   int              prefetchActive;
   // (TEE Vanced V3.0.0) every window is a new TLS connection, and its handshake (250 - 450 ms on the PS3) left the
   // reader without a byte between two windows: in the hardest minutes of a 1440p60 VP9 stream (25 Mbit/s) the
   // decoder waited for its input a sixth of the time, and the picture fell behind its sound (TEE, 2026-11-12). So
   // the next window is opened on a helper thread while the current one still has PREOPEN_LEFT to go.
   void            *nextConn;      // the next window's connection once NEXT_READY; the prefetch thread takes it over
   uint64_t         nextStart;     // where it starts: the current window's end when it was asked for
   uint64_t         nextEnd;       // one past its last byte
   volatile int     nextState;     // NEXT_IDLE, NEXT_OPENING, NEXT_READY, NEXT_FAILED
   sys_ppu_thread_t nextThread;
   int              nextActive;    // nextThread spawned and not joined yet
   uint64_t         rateSinceUs;   // the throughput line: since when, what came in, windows taken over
   uint64_t         rateBytes;
   int              rateWindows;
   // (V3.1.1 Test 4) the ring's size and how far ahead the prefetch fills it; the download speed while receiving
   // (prefetch thread: bytes and time of the reads since the last sample, the running estimate in bytes a second);
   // since when the reader has been waiting for bytes (0: it is not); closing: getHttpStreamHealth leaves it be
   uint64_t         ringSize;
   uint64_t         prefetchAhead;
   uint64_t         linkBytes, linkUs;
   volatile uint64_t linkRate;
   volatile uint64_t waitingSinceUs;
   int              closing;
};

static __thread uint64_t threadRingMax;   // (V3.1.1 Test 4) setHttpStreamRingMax, for the streams this thread opens

// (V3.1.1 Test 4) setHttpStreamThrottle: one slow line all streams share, to test with - when it is free again (guarded
// by streamsLock), its rate in kbit/s (0: off) and until when it lasts
static uint64_t        throttleFreeUs;
static volatile uint32_t throttleKbps;
static volatile uint64_t throttleFromUs, throttleUntilUs;

static HttpStream   streams[MAX_STREAMS];
static sys_lwmutex_t streamsLock;         // guards the streams[] slot registry (open/close)
static volatile int streamsLockState;    // 0 uninit, 1 creating, 2 ready

// create the registry lock exactly once, safe against concurrent first opens (video + audio can open at
// once). unlike the transport inits, openHttpStream is not a single-threaded startup hook, so elect one
// creator with a compare-and-swap and let late-comers wait for it.
static void ensureStreamsLock(void)
{
   if (streamsLockState == 2) return;
   if (__sync_bool_compare_and_swap(&streamsLockState, 0, 1)) {
      createLock(&streamsLock);
      __sync_synchronize();
      streamsLockState = 2;
   } else {
      while (streamsLockState != 2) yieldThread();
   }
}

// appends value's decimal digits to out without pulling in libc's snprintf (core stays libc-free).
static void appendNumber(char *out, int cap, int *length, uint64_t value)
{
   char digits[24];
   int digitCount = 0;
   if (value == 0) digits[digitCount++] = '0';
   else for (; value > 0; value /= 10) digits[digitCount++] = (char)('0' + (int)(value % 10));
   for (int i = 0; i < digitCount && *length < cap - 1; i++) out[(*length)++] = digits[digitCount - 1 - i];
}

// writes "bytes=<offset>-" into out.
static void formatRange(char *out, int cap, uint64_t offset)
{
   int length = 0;
   for (const char *prefix = "bytes="; *prefix && length < cap - 1; prefix++) out[length++] = *prefix;
   appendNumber(out, cap, &length, offset);
   if (length < cap - 1) out[length++] = '-';
   out[length] = '\0';
}

// writes url + "&range=<start>-<end>" into out. 0 if it does not fit.
static int formatQueryRange(char *out, int cap, const char *url, uint64_t start, uint64_t end)
{
   int length = 0;
   while (url[length] && length < cap - 1) { out[length] = url[length]; length++; }
   for (const char *parameter = "&range="; *parameter && length < cap - 1; parameter++) out[length++] = *parameter;
   appendNumber(out, cap, &length, start);
   if (length < cap - 1) out[length++] = '-';
   appendNumber(out, cap, &length, end);
   out[length] = '\0';
   return length < cap - 1;
}

// reads the value of a numeric query parameter, e.g. getQueryNumber(url, "clen=") -> the resource size. 0 if absent.
static uint64_t getQueryNumber(const char *url, const char *parameter)
{
   const char *hit = strstr(url, parameter);
   if (!hit) return 0;
   uint64_t value = 0;
   for (const char *digit = hit + strlen(parameter); *digit >= '0' && *digit <= '9'; digit++)
      value = value * 10 + (uint64_t)(*digit - '0');
   return value;
}

// youtube's media hosts stopped serving the Range header on 2026-08-19: a ranged GET comes back as a 302
// whose target then 403s, so nothing plays. their own clients ask for the window as a "&range=start-end"
// query parameter instead and that still works, one bounded window per request, with the resource size
// carried in the url as clen= because the response no longer reports it.
static int usesQueryRange(const char *url) { return strstr(url, "googlevideo.com") != NULL; }

// open a GET at offset via the bound transport: one range window on a query-range host, otherwise everything
// from offset on. returns the connection, or NULL (also on non-2xx); *connEndOut gets one past the last byte it
// serves, *refusedOut whether the server turned it down. It only reads the stream, so the helper thread that opens
// the next window ahead (nextWindowThread) can call it beside the prefetch thread.
static void *openWindow(const HttpStream *stream, uint64_t offset, uint64_t *totalSize, uint64_t *connEndOut,
                        int *refusedOut)
{
   const HttpTransport *transport = getActiveTransport();

   // the request: one window in the query on a query-range host, everything from offset on anywhere else.
   // headers[1] is only sent in the second case, hence the count.
   char request[HTTP_URL_MAX];
   char range[48];
   HttpHeader headers[2] = { { "User-Agent", DEFAULT_UA }, { "Range", range } };
   int headerCount = 1;
   uint64_t connEnd = (uint64_t)-1;

   if (stream->rangeInQuery) {
      uint64_t window = stream->bytesPerSecond ? stream->bytesPerSecond * WINDOW_SECONDS : RANGE_WINDOW;
      if (window > RANGE_WINDOW) window = RANGE_WINDOW;
      uint64_t windowEnd = offset + window - 1;
      if (stream->size && windowEnd >= stream->size) windowEnd = stream->size - 1;   // a range past the end is refused
      if (!formatQueryRange(request, sizeof request, stream->url, offset, windowEnd)) {
         logError("[http] url too long for a query range\n");
         return NULL;
      }
      connEnd = windowEnd + 1;
   } else {
      strCopy(request, sizeof request, stream->url);
      formatRange(range, sizeof range, offset);
      headerCount = 2;
   }

   // send it. a 403 on a query-range host means "you are too far ahead of playback", not a dead url.
   int status = 0;
   void *conn = transport->open("GET", request, headers, headerCount, NULL, 0, &status, totalSize);
   int refused = conn && status == 403 && stream->rangeInQuery;
   if (refusedOut) *refusedOut = refused;

   if (conn && status != 200 && status != 206) {
      if (!refused) {
         // log host + path only: a googlevideo query string runs to ~2 KB and overruns the log line buffer
         char endpoint[128];
         int i = 0;
         while (stream->url[i] && stream->url[i] != '?' && i < (int)sizeof endpoint - 1) { endpoint[i] = stream->url[i]; i++; }
         endpoint[i] = '\0';
         logError("[http] s%d status %d streaming %s at offset %llu\n", stream->slot, status, endpoint, (unsigned long long)offset);
      }
      transport->close(conn);
      conn = NULL;
   }
   if (!conn) return NULL;

   *connEndOut = connEnd;
   return conn;
}

// the prefetch thread's open: sets the stream's connEnd and refused
static void *openConnection(HttpStream *stream, uint64_t offset, uint64_t *totalSize)
{
   uint64_t connEnd = 0;
   int refused = 0;
   void *conn = openWindow(stream, offset, totalSize, &connEnd, &refused);
   stream->refused = refused;
   if (conn) stream->connEnd = connEnd;
   return conn;
}

// (V3.0.0) the helper thread: opens the window at nextStart and hands it to the prefetch thread
static void nextWindowThread(uint64_t arg)
{
   HttpStream *stream = (HttpStream *)(uintptr_t)arg;
   uint64_t end = 0;
   int refused = 0;
   void *conn = openWindow(stream, stream->nextStart, NULL, &end, &refused);
   stream->nextConn = conn;
   stream->nextEnd = end;
   __sync_synchronize();
   stream->nextState = conn ? NEXT_READY : NEXT_FAILED;
   exitThread();
}

// (V3.0.0) a seek, a failure or the close: wait for a next window still opening and close what it opened
static void dropNextWindow(HttpStream *stream)
{
   if (stream->nextActive) { joinThread(stream->nextThread); stream->nextActive = 0; }
   if (stream->nextConn) { getActiveTransport()->close(stream->nextConn); stream->nextConn = NULL; }
   stream->nextState = NEXT_IDLE;
}

// copy n bytes at file offset from the ring into dst (handles the wrap). caller holds stateLock.
static void copyFromRing(const HttpStream *stream, uint64_t offset, void *dst, uint64_t n)
{
   size_t slot = (size_t)(offset % stream->ringSize);
   size_t firstPart = (size_t)stream->ringSize - slot;
   if (firstPart >= n) {
      memcpy(dst, stream->ring + slot, (size_t)n);
   } else {
      memcpy(dst, stream->ring + slot, firstPart);
      memcpy((uint8_t *)dst + firstPart, stream->ring, (size_t)(n - firstPart));
   }
}

static void prefetchThread(uint64_t arg)
{
   HttpStream *stream = (HttpStream *)(uintptr_t)arg;
   const HttpTransport *transport = getActiveTransport();

   while (stream->running) {
      if (stream->error) { sleepMs(ERROR_IDLE_MS); continue; }   // latched failure: idle until the reader closes us

      lock(&stream->stateLock);
      uint64_t position = stream->position, ringStart = stream->ringStart, ringEnd = stream->ringEnd;
      int needReconnect = stream->needReconnect;
      unlock(&stream->stateLock);

      // the last window ended at the end of the resource: nothing left to fetch - unless the reader has gone
      // back since. This used to idle here for good: seek near the end (the last window reaches the end of the
      // file), then back, and the reconnect the reader asked for was never made - the reader waited for ever, and
      // closing the player waited for the reader (TEE's console froze on O, 2026-11-07; Yo! Player had it too).
      int windowSpent = stream->conn && ringEnd >= stream->connEnd;
      if (windowSpent && stream->size && ringEnd >= stream->size && !needReconnect && position >= ringStart) {
         lock(&stream->stateLock);
         if (!stream->needReconnect) stream->atEof = 1;
         unlock(&stream->stateLock);
         sleepMs(PREFETCH_IDLE_MS);
         continue;
      }

      // reopen when the reader seeked off the window, when the window is used up, or when a refusal or a
      // failure left no connection. only a real seek restarts the ring: reopening at the read position after
      // a refusal would throw away what is already buffered and fetch it a second time, which is what the
      // server is counting when it refuses.
      int seeked = needReconnect || position < ringStart || position > ringEnd + FORWARD_RECONNECT;
      if (seeked || windowSpent || !stream->conn) {
         // (V3.0.0) the window ran out and the next one was opened ahead: carry on on it, no handshake in between
         if (!seeked && windowSpent && stream->nextState != NEXT_IDLE) {
            if (stream->nextState == NEXT_OPENING) { sleepMs(1); continue; }   // its handshake is nearly through
            if (stream->nextState == NEXT_READY && stream->nextStart == ringEnd) {
               joinThread(stream->nextThread);
               stream->nextActive = 0;
               transport->close(stream->conn);
               stream->conn = stream->nextConn;
               stream->nextConn = NULL;
               stream->connEnd = stream->nextEnd;
               stream->nextState = NEXT_IDLE;
               stream->rateWindows++;
               lock(&stream->stateLock);
               stream->atEof = 0;
               stream->errorRetries = 0;
               unlock(&stream->stateLock);
               continue;
            }
         }
         dropNextWindow(stream);   // a seek, a failure, or one that does not follow on: open the usual way
         uint64_t offset = seeked ? position : ringEnd;
         if (stream->conn) { transport->close(stream->conn); stream->conn = NULL; }

         uint64_t tReconnect = sys_time_get_system_time();
         void *conn = openConnection(stream, offset, NULL);
         if (conn && seeked) logInfo("[http] s%d reconnect at offset %llu took %llums\n", stream->slot, (unsigned long long)offset,
                                     (unsigned long long)((sys_time_get_system_time() - tReconnect) / 1000));

         // turned down rather than broken: this address has served all six of its requests and will refuse
         // every one after them, so the stream fails here instead of handshaking again for another no.
         if (!conn && stream->refused) {
            logError("[http] s%d refused at offset %llu, this address is spent\n", stream->slot, (unsigned long long)offset);
            lock(&stream->stateLock);
            stream->error = 1;
            unlock(&stream->stateLock);
            continue;
         }

         lock(&stream->stateLock);
         stream->atEof = 0;
         if (conn) {
            stream->conn = conn;
            if (seeked) stream->ringStart = stream->ringEnd = offset;
            stream->needReconnect = 0;
            stream->errorRetries = 0;
         } else if (stream->errorRetries + 1 >= PREFETCH_ERROR_RETRIES) {
            stream->error = 1;
         } else {
            stream->errorRetries++;
            stream->needReconnect = 1;
         }
         unlock(&stream->stateLock);
         if (!conn) sleepMs(RECONNECT_BACKOFF_MS);
         continue;
      }

      // (V3.0.0) the next window's handshake starts while this one still has PREOPEN_LEFT to go - only for streams in
      // full RANGE_WINDOW windows: a slower one has seconds of slack in each window, and needs no second connection
      if (stream->rangeInQuery && stream->nextState == NEXT_IDLE && stream->bytesPerSecond * WINDOW_SECONDS >= RANGE_WINDOW &&
          stream->size && stream->connEnd < stream->size && stream->connEnd - ringEnd <= PREOPEN_LEFT) {
         stream->nextStart = stream->connEnd;
         stream->nextState = NEXT_OPENING;
         stream->nextActive = spawnJoinableThread(&stream->nextThread, nextWindowThread, (uint64_t)(uintptr_t)stream,
                                                  THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "http-next") == 0;
         if (!stream->nextActive) stream->nextState = NEXT_FAILED;   // the window's end opens it the usual way
      }

      // already buffered far enough ahead, or done: idle. (guard the unsigned subtraction)
      uint64_t aheadLimit = stream->bytesPerSecond ? stream->bytesPerSecond * PREFETCH_SECONDS : stream->prefetchAhead;
      if (aheadLimit > stream->prefetchAhead) aheadLimit = stream->prefetchAhead;
      uint64_t ahead = ringEnd > position ? ringEnd - position : 0;
      if (stream->atEof || ahead >= aheadLimit) { sleepMs(PREFETCH_IDLE_MS); continue; }

      // fetch one chunk into the ring just past ringEnd, then publish it under the lock
      size_t slot = (size_t)(ringEnd % stream->ringSize);
      size_t contiguous = (size_t)stream->ringSize - slot;
      size_t chunk = contiguous < PREFETCH_CHUNK ? contiguous : PREFETCH_CHUNK;
      uint64_t windowLeft = stream->connEnd - ringEnd;   // never read past what this connection was asked for
      if (windowLeft < chunk) chunk = (size_t)windowLeft;
      uint64_t tRead = sys_time_get_system_time();
      int64_t got = transport->read(stream->conn, stream->ring + slot, chunk);
      // (V3.1.1 Test 4) a test line: the chunk takes as long as it would on it - inside the read's time, so the speed
      // measured below is the line's
      if (got > 0 && throttleKbps && sys_time_get_system_time() >= throttleFromUs &&
          sys_time_get_system_time() < throttleUntilUs) {
         uint64_t costUs = (uint64_t)got * 8000ull / throttleKbps, nowUs = sys_time_get_system_time();
         lock(&streamsLock);
         uint64_t startUs = throttleFreeUs > nowUs ? throttleFreeUs : nowUs;
         throttleFreeUs = startUs + costUs;
         uint64_t waitUs = throttleFreeUs - nowUs;
         unlock(&streamsLock);
         sleepMs((int)((waitUs + 999) / 1000));
      }
      uint64_t readUs = sys_time_get_system_time() - tRead;
      uint64_t readMs = readUs / 1000;
      if (got > 0) {   // (V3.1.1 Test 4) the download speed: what came in over the time spent waiting for it
         stream->linkBytes += (uint64_t)got;
         stream->linkUs += readUs;
         if (stream->linkUs >= LINK_SAMPLE_US) {
            uint64_t rate = stream->linkBytes * 1000000ull / stream->linkUs;
            stream->linkRate = stream->linkRate ? (stream->linkRate * 2 + rate) / 3 : rate;
            stream->linkBytes = stream->linkUs = 0;
         }
      }
      if (readMs >= 2000)   // a normal chunk arrives in milliseconds; this is the "video stuck loading" shape
         logWarn("[http] slow recv: %llums for a %d-byte chunk at offset %llu\n",
                 (unsigned long long)readMs, (int)chunk, (unsigned long long)ringEnd);

      lock(&stream->stateLock);
      if (got > 0) {
         stream->ringEnd += (uint64_t)got;
         if (stream->ringEnd - stream->ringStart > stream->ringSize) stream->ringStart = stream->ringEnd - stream->ringSize;
         stream->errorRetries = 0;
         stream->emptyWindows = 0;
      } else if (got == -2) {
         // stalled this turn but the connection is alive; just retry
      } else if (got == -1) {
         if (stream->errorRetries < PREFETCH_ERROR_RETRIES) {
            stream->errorRetries++;
            stream->needReconnect = 1;
            logWarn("[http] recv failed, reconnect attempt %d\n", stream->errorRetries);
         } else {
            stream->error = 1;
         }
      } else if (!stream->needReconnect) {
         // got == 0: the connection ended. with more of the resource left, carry on from where its bytes
         // stopped by treating the window as spent - reopening at the read position instead would throw the
         // buffered window away and starve the reader. ignore it when a seek has already asked for a
         // reconnect: the zero was the pre-seek connection's end, not the new position's.
         if (stream->size && stream->ringEnd < stream->size && stream->emptyWindows < PREFETCH_ERROR_RETRIES) {
            stream->emptyWindows++;
            stream->connEnd = stream->ringEnd;
         } else {
            stream->atEof = 1;
         }
      }
      unlock(&stream->stateLock);

      // (V3.0.0) what a big stream really gets, every RATE_LOG_US (idle stretches count, so a full buffer reads low)
      if (got > 0 && stream->bytesPerSecond * WINDOW_SECONDS >= RANGE_WINDOW) {
         uint64_t nowUs = sys_time_get_system_time();
         if (!stream->rateSinceUs) stream->rateSinceUs = nowUs;
         stream->rateBytes += (uint64_t)got;
         uint64_t spanUs = nowUs - stream->rateSinceUs;
         if (spanUs >= RATE_LOG_US) {
            logInfo("[http] s%d fetched %llu KB in %llu ms (%llu KB/s), %d window(s) taken over without a handshake\n",
                    stream->slot, (unsigned long long)(stream->rateBytes / 1024), (unsigned long long)(spanUs / 1000),
                    (unsigned long long)(stream->rateBytes * 1000000ull / spanUs / 1024), stream->rateWindows);
            stream->rateSinceUs = nowUs;
            stream->rateBytes = 0;
            stream->rateWindows = 0;
         }
      }
   }
   exitThread();
}

// (V3.1.1 Test 4) the ring for a stream: RING_SIZE, or - where its opener allows more (setHttpStreamRingMax) and the url
// gives the media's byte rate - enough for PREFETCH_SECONDS of the media ahead and RING_HISTORY behind, in whole MB, up
// to that maximum, and no more than the whole resource needs
static uint64_t ringSizeFor(const char *url)
{
   uint64_t max = threadRingMax;
   if (max <= RING_SIZE || !usesQueryRange(url)) return RING_SIZE;
   uint64_t size = getQueryNumber(url, "clen="), seconds = getQueryNumber(url, "dur=");
   if (!size || !seconds) return RING_SIZE;
   uint64_t want = size / seconds * PREFETCH_SECONDS + RING_HISTORY;
   if (want > size + RING_HISTORY) want = size + RING_HISTORY;
   want = (want + 0xFFFFFull) & ~0xFFFFFull;
   if (want < RING_SIZE) return RING_SIZE;
   return want > max ? max : want;
}

void setHttpStreamRingMax(uint64_t bytes) { threadRingMax = bytes; }

void setHttpStreamThrottle(uint32_t kbps, uint32_t seconds, uint32_t afterSeconds)
{
   throttleFromUs = sys_time_get_system_time() + afterSeconds * 1000000ull;
   throttleUntilUs = kbps ? throttleFromUs + (seconds ? seconds : 86400u) * 1000000ull : 0;
   throttleKbps = kbps;
   if (kbps) logInfo("[http] a test line of %u kbit/s for the streams, for %u s from %u s on\n", kbps,
                     seconds ? seconds : 86400u, afterSeconds);
}

HttpStream *openHttpStream(const char *url)
{
   if (!getActiveTransport()) { logError("[http] no transport bound\n"); return NULL; }

   uint64_t ringSize = ringSizeFor(url);
   uint8_t *ring = malloc((size_t)ringSize);
   if (!ring && ringSize > RING_SIZE) {   // no room for the bigger one: the ring as before
      logWarn("[http] no %llu MB for a stream's ring: %d MB\n", (unsigned long long)(ringSize >> 20), RING_SIZE >> 20);
      ringSize = RING_SIZE;
      ring = malloc(RING_SIZE);
   }
   if (!ring) return NULL;

   ensureStreamsLock();
   lock(&streamsLock);
   HttpStream *stream = NULL;
   for (int i = 0; i < MAX_STREAMS; i++)
      if (!streams[i].inUse) { stream = &streams[i]; break; }
   if (!stream) { unlock(&streamsLock); free(ring); return NULL; }
   memset(stream, 0, sizeof *stream);
   stream->inUse = 1;
   stream->slot = (int)(stream - streams);
   unlock(&streamsLock);

   stream->ring = ring;
   stream->ringSize = ringSize;
   stream->prefetchAhead = ringSize > RING_SIZE ? ringSize - RING_HISTORY : PREFETCH_AHEAD;
   if (ringSize > RING_SIZE) logInfo("[http] s%d: a %llu MB ring, %llu MB of it ahead\n", stream->slot,
                                     (unsigned long long)(ringSize >> 20), (unsigned long long)(stream->prefetchAhead >> 20));
   strCopy(stream->url, sizeof stream->url, url);
   createLock(&stream->stateLock);
   __sync_synchronize();
   stream->lockReady = 1;

   // open synchronously so the size is known on return and the prefetch starts already connected
   uint64_t totalSize = 0;
   stream->rangeInQuery = usesQueryRange(url);
   if (stream->rangeInQuery) {
      stream->size = getQueryNumber(url, "clen=");   // known before the first request, and needed to clamp it
      uint64_t durationSeconds = getQueryNumber(url, "dur=");
      if (durationSeconds) stream->bytesPerSecond = stream->size / durationSeconds;
   }
   stream->conn = openConnection(stream, 0, &totalSize);
   if (!stream->conn) { closeHttpStream(stream); return NULL; }
   if (!stream->size) stream->size = totalSize;

   stream->running = 1;
   stream->prefetchActive = spawnJoinableThread(&stream->prefetchThread, prefetchThread, (uint64_t)(uintptr_t)stream,
                            THREAD_PRIORITY_DEFAULT, THREAD_STACK_SIZE_64KB, "http-stream") == 0;
   if (!stream->prefetchActive) { closeHttpStream(stream); return NULL; }
   return stream;
}

// a read that gets nothing for this long gives up: the stream is dead, and the caller ends playback instead of
// waiting for ever (which also held up every teardown behind it)
#define READER_GIVE_UP_MS 30000

int64_t readHttpStream(HttpStream *stream, void *buffer, uint64_t length)
{
   int starvedMs = 0;   // how long this call has waited on an empty ring (diagnoses a stalled stream)
   int waitedMs = 0;    // the same, not reset by the log line
   for (;;) {
      if (stream->cancelled) { stream->waitingSinceUs = 0; return -1; }
      lock(&stream->stateLock);
      if (!stream->inUse) { unlock(&stream->stateLock); return -1; }

      // reader moved off the buffered window (backward past the history): ask the prefetch to reopen. clear
      // atEof too - it described the old position; the reconnect re-establishes end-of-stream at the new one.
      if (stream->position < stream->ringStart) { stream->needReconnect = 1; stream->atEof = 0; }

      // serve whatever the ring already holds for this position (callers loop on short reads)
      uint64_t available = 0;
      if (stream->position >= stream->ringStart && stream->ringEnd > stream->position)
         available = stream->ringEnd - stream->position;
      int failed = stream->error;
      if ((available > 0 || stream->atEof) && !failed) {
         uint64_t served = available < length ? available : length;
         if (served > 0) copyFromRing(stream, stream->position, buffer, served);
         stream->position += served;
         stream->waitingSinceUs = 0;   // (V3.1.1 Test 4)
         unlock(&stream->stateLock);
         return (int64_t)served;
      }
      unlock(&stream->stateLock);
      if (failed) { stream->waitingSinceUs = 0; return -1; }
      // (V3.1.1 Test 4) the reader waits for bytes from here: the player pauses on it (getHttpStreamHealth)
      if (!stream->waitingSinceUs) stream->waitingSinceUs = sys_time_get_system_time();
      sleepMs(READER_WAIT_MS);   // nothing buffered yet; let the prefetch thread catch up
      starvedMs += READER_WAIT_MS;
      waitedMs += READER_WAIT_MS;
      if (waitedMs >= READER_GIVE_UP_MS) {
         logError("[http] s%d gave up after %d s without data at offset %llu\n", stream->slot, waitedMs / 1000,
                  (unsigned long long)stream->position);
         stream->waitingSinceUs = 0;
         return -1;
      }
      if (starvedMs >= 3000) {   // repeats every 3s while starved, so a long stall leaves a trail in the log
         logWarn("[http] s%d reader starved %dms at offset %llu\n", stream->slot, starvedMs, (unsigned long long)stream->position);
         starvedMs = 0;
      }
   }
}

int seekHttpStream(HttpStream *stream, uint64_t offset)
{
   lock(&stream->stateLock);
   if (!stream->inUse) { unlock(&stream->stateLock); return -1; }
   stream->position = offset;
   // (V3.0.0 Test 12) a stream that gave up (its reconnects all failed) gets a fresh try with every seek: it used to
   // stay dead, so a seek after a network failure played what the ring held and stopped again
   if (stream->error) {
      stream->error = 0;
      stream->errorRetries = 0;
      stream->refused = 0;
      stream->needReconnect = 1;
      stream->atEof = 0;
   }
   // a seek to data not already in the ring: reconnect at the target (a large forward seek would
   // otherwise coast up at the server's throttled bitrate). a SMALL forward gap is the exception -
   // the prefetch streams through it in a few chunks, cheaper than a full https round trip (seeks
   // land the audio stream a couple of seconds short of the target, which is exactly this shape).
   // clear atEof with a reconnect: a stale end flag would return a spurious 0 before it lands.
   if (stream->position < stream->ringStart || (stream->position > stream->ringEnd + SEEK_COAST_BYTES && !stream->atEof)) {
      stream->needReconnect = 1;
      stream->atEof = 0;
   }
   unlock(&stream->stateLock);
   return 0;
}

uint64_t getHttpStreamSize(HttpStream *stream) { return stream ? stream->size : 0; }

void cancelHttpStream(HttpStream *stream)
{
   if (stream && stream->inUse) stream->cancelled = 1;
}

void closeHttpStream(HttpStream *stream)
{
   if (!stream || !stream->inUse) return;
   lock(&streamsLock);   // (V3.1.1 Test 4) getHttpStreamHealth leaves it alone from here: its lock is about to go
   stream->closing = 1;
   unlock(&streamsLock);
   stream->running = 0;
   if (stream->prefetchActive) { joinThread(stream->prefetchThread); stream->prefetchActive = 0; }
   dropNextWindow(stream);   // (V3.0.0) a next window still opening, or opened and not taken over
   if (stream->lockReady) { destroyLock(&stream->stateLock); stream->lockReady = 0; }
   if (stream->conn) { getActiveTransport()->close(stream->conn); stream->conn = NULL; }
   free(stream->ring);
   stream->ring = NULL;

   lock(&streamsLock);
   stream->inUse = 0;
   stream->closing = 0;
   unlock(&streamsLock);
}

// (V3.1.1 Test 4) see http.h. Only the streams whose url gives their media's rate (googlevideo's clen= and dur=) count:
// ahead in ms needs it, and they are the ones a picture and its sound come from.
void getHttpStreamHealth(HttpStreamHealth *out)
{
   memset(out, 0, sizeof *out);
   out->aheadMs = -1;
   if (streamsLockState != 2) return;
   uint64_t nowUs = sys_time_get_system_time(), mainRate = 0;
   int open = 0, complete = 0;
   lock(&streamsLock);
   for (int i = 0; i < MAX_STREAMS; i++) {
      HttpStream *stream = &streams[i];
      if (!stream->inUse || stream->closing || !stream->lockReady || !stream->bytesPerSecond) continue;
      lock(&stream->stateLock);
      uint64_t ahead = stream->ringEnd > stream->position && stream->position >= stream->ringStart
                       ? stream->ringEnd - stream->position : 0;
      int whole = stream->atEof || (stream->size && stream->ringEnd >= stream->size);
      uint64_t waitingSince = stream->waitingSinceUs;
      unlock(&stream->stateLock);
      uint64_t rate = stream->bytesPerSecond, limit = rate * PREFETCH_SECONDS;
      if (limit > stream->prefetchAhead) limit = stream->prefetchAhead;
      open++;
      if (waitingSince && nowUs > waitingSince) {
         int waited = (int)((nowUs - waitingSince) / 1000);
         if (waited > out->waitingMs) out->waitingMs = waited;
      }
      if (rate > mainRate) {   // the stream with the most media a second: the picture's
         mainRate = rate;
         uint64_t link = stream->linkRate;
         out->speedPercent = link ? (int)(link * 100 / rate) : 0;
         out->linkKbps = (int)(link * 8 / 1000);
         out->mediaKbps = (int)(rate * 8 / 1000);
      }
      if (whole) { complete++; continue; }   // all its bytes are in: it cannot run dry
      int aheadMs = (int)(ahead * 1000 / rate), fullMs = (int)(limit * 1000 / rate);
      if (out->aheadMs < 0 || aheadMs < out->aheadMs) { out->aheadMs = aheadMs; out->aheadFullMs = fullMs; }
   }
   unlock(&streamsLock);
   out->streams = open;
   out->complete = open > 0 && complete == open;
}

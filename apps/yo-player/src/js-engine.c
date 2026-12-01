// js-engine - (V4.0.1 Age) see js-engine.h
#include "js-engine.h"
#include "quickjs/quickjs.h"
#include "thread.h"             // spawnJoinableThread, joinThread
#include "dbg.h"
#include <sys/sys_time.h>       // sys_time_get_system_time
#include <sys/memory.h>         // sys_memory_allocate: the run's own pages
#include <mspace.h>             // ... and the SDK's dlmalloc on them
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The thread's stack. QuickJS's parser and its interpreter recurse; JS_SetMaxStackSize keeps them a margin short of
// the end, so a script nested too deep is a RangeError, not a crash.
#define JS_THREAD_STACK  (2 * 1024 * 1024)
#define JS_STACK_MARGIN  (128 * 1024)
#define JS_PAGE          (64 * 1024)          // sys_memory_allocate's 64 KB pages
#define JS_MIN_LIMIT     (8u * 1024 * 1024)

// ---- the heap: an mspace of its own, with the size in front of each block ----
//
// The console's malloc keeps what it was given once: a run's 60-100 MB stayed away from everything else (in RPCS3
// 190 MB free before two runs, 85 MB after). So each run gets memory pages of its own (sys_memory_allocate), an
// mspace on them (the SDK's dlmalloc), and gives the pages back at its end. The size in front of each block keeps
// QuickJS's accounting - and its cap, a little short of the pages - true.
// Right after a video, though, the pages are not there (RPCS3, 1080p: 35 MB free of 213) - the player's memory is
// in malloc's keeping, free for malloc's next blocks. The run then takes its blocks from malloc too (space NULL).

#define HEAD 16   // keeps the mspace's 16-byte alignment for what QuickJS gets

typedef struct { mspace space; size_t peak; } Heap;

static void *blockAlloc(Heap *heap, size_t size) { return heap->space ? mspace_malloc(heap->space, size) : malloc(size); }
static void  blockFree(Heap *heap, void *block)  { if (heap->space) mspace_free(heap->space, block); else free(block); }
static void *blockRealloc(Heap *heap, void *block, size_t size)
{
   return heap->space ? mspace_realloc(heap->space, block, size) : realloc(block, size);
}

static void noteSize(JSMallocState *s)
{
   Heap *heap = (Heap *)s->opaque;
   if (s->malloc_size > heap->peak) heap->peak = s->malloc_size;
}

static void *heapMalloc(JSMallocState *s, size_t size)
{
   if (s->malloc_size + size + HEAD > s->malloc_limit) return NULL;
   size_t *block = (size_t *)blockAlloc((Heap *)s->opaque, size + HEAD);
   if (!block) return NULL;
   block[0] = size;
   s->malloc_count++;
   s->malloc_size += size + HEAD;
   noteSize(s);
   return (char *)block + HEAD;
}

static void heapFree(JSMallocState *s, void *ptr)
{
   if (!ptr) return;
   size_t *block = (size_t *)((char *)ptr - HEAD);
   s->malloc_count--;
   s->malloc_size -= block[0] + HEAD;
   blockFree((Heap *)s->opaque, block);
}

static void *heapRealloc(JSMallocState *s, void *ptr, size_t size)
{
   if (!ptr) return size ? heapMalloc(s, size) : NULL;
   size_t *block = (size_t *)((char *)ptr - HEAD);
   size_t old = block[0];
   if (size == 0) { heapFree(s, ptr); return NULL; }
   if (s->malloc_size - old + size > s->malloc_limit) return NULL;
   size_t *moved = (size_t *)blockRealloc((Heap *)s->opaque, block, size + HEAD);
   if (!moved) return NULL;
   moved[0] = size;
   s->malloc_size = s->malloc_size - old + size;
   noteSize(s);
   return (char *)moved + HEAD;
}

static size_t heapUsableSize(const void *ptr)
{
   return ptr ? ((const size_t *)((const char *)ptr - HEAD))[0] : 0;
}

static const JSMallocFunctions HEAP = { heapMalloc, heapFree, heapRealloc, heapUsableSize };

// ---- a run ----

typedef struct {
   const char *script, *input;
   size_t length, inputLength, limitBytes;
   mspace space;
   volatile int *stop;
   char *output;
   int result;
   JsRunInfo *info;
} JsJob;

// QuickJS asks this between instructions: non-zero ends the script with an "interrupted" exception
static int interruptAsked(JSRuntime *rt, void *opaque)
{
   (void)rt;
   volatile int *stop = (volatile int *)opaque;
   return stop && *stop;
}

static uint64_t nowUs(void) { return sys_time_get_system_time(); }

// the pending exception, as "message" and the first lines of its stack, into info->error
static void takeException(JSContext *ctx, JsRunInfo *info)
{
   JSValue exception = JS_GetException(ctx);
   const char *text = JS_ToCString(ctx, exception);
   int at = snprintf(info->error, sizeof info->error, "%s", text ? text : "(an exception without a text)");
   if (text) JS_FreeCString(ctx, text);
   if (JS_IsObject(exception)) {
      JSValue stack = JS_GetPropertyStr(ctx, exception, "stack");
      const char *lines = JS_IsString(stack) ? JS_ToCString(ctx, stack) : NULL;
      if (lines && at >= 0 && at < (int)sizeof info->error - 2)
         snprintf(info->error + at, sizeof info->error - (size_t)at, " | %s", lines);
      if (lines) JS_FreeCString(ctx, lines);
      JS_FreeValue(ctx, stack);
   }
   JS_FreeValue(ctx, exception);
   for (char *c = info->error; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
}

static void jsThread(uint64_t arg)
{
   JsJob *job = (JsJob *)(uintptr_t)arg;
   JsRunInfo *info = job->info;
   Heap heap = { job->space, 0 };
   job->result = -1;
   JSRuntime *rt = JS_NewRuntime2(&HEAP, &heap);
   if (!rt) { snprintf(info->error, sizeof info->error, "no QuickJS runtime (out of memory)"); exitThread(); return; }
   JS_SetMemoryLimit(rt, job->limitBytes);
   JS_SetMaxStackSize(rt, JS_THREAD_STACK - JS_STACK_MARGIN);
   if (job->stop) JS_SetInterruptHandler(rt, interruptAsked, (void *)job->stop);
   JSContext *ctx = JS_NewContext(rt);
   if (!ctx) {
      snprintf(info->error, sizeof info->error, "no QuickJS context (out of memory)");
   } else {
      JSValue global = JS_GetGlobalObject(ctx);
      JS_SetPropertyStr(ctx, global, "__input", JS_NewStringLen(ctx, job->input ? job->input : "", job->inputLength));
      JS_FreeValue(ctx, global);
      JSValue value = JS_Eval(ctx, job->script, job->length, "solver.js", JS_EVAL_TYPE_GLOBAL);
      if (JS_IsException(value)) {
         takeException(ctx, info);
      } else {
         size_t length = 0;
         const char *text = JS_ToCStringLen(ctx, &length, value);
         if (!text) {
            takeException(ctx, info);
         } else {
            job->output = (char *)malloc(length + 1);
            if (job->output) {
               memcpy(job->output, text, length);
               job->output[length] = 0;
               job->result = 0;
            } else {
               snprintf(info->error, sizeof info->error, "no room for the %u-byte answer", (unsigned)length);
            }
            JS_FreeCString(ctx, text);
         }
      }
      JS_FreeValue(ctx, value);
      JSMemoryUsage usage;
      JS_ComputeMemoryUsage(rt, &usage);
      info->endBytes = (size_t)usage.malloc_size;
      JS_FreeContext(ctx);
   }
   JS_FreeRuntime(rt);
   info->peakBytes = heap.peak;
   exitThread();
}

int runJs(const char *script, size_t length, const char *input, size_t inputLength, size_t limitBytes,
          volatile int *stop, char **output, JsRunInfo *info)
{
   JsRunInfo spare;
   if (!info) info = &spare;
   memset(info, 0, sizeof *info);
   if (output) *output = NULL;
   if (!script) { snprintf(info->error, sizeof info->error, "no script"); return -1; }
   if (limitBytes < JS_MIN_LIMIT) limitBytes = JS_MIN_LIMIT;
   // the pages: the cap, an eighth more for the mspace's own and for what lies between the blocks, whole 64 KBs -
   // or, when the console has not that much free, malloc's blocks (see Heap)
   size_t pages = (limitBytes + limitBytes / 8 + JS_PAGE - 1) / JS_PAGE * JS_PAGE;
   sys_addr_t address = 0;
   mspace space = NULL;
   if (sys_memory_allocate(pages, SYS_MEMORY_PAGE_SIZE_64K, &address) == CELL_OK && address) {
      space = mspace_create((void *)(uintptr_t)address, pages);
      if (!space) { sys_memory_free(address); address = 0; }
   } else {
      address = 0;
   }
   if (!space) logInfo("[js] no %u MB of pages free: the script takes malloc's blocks\n", (unsigned)(pages >> 20));
   JsJob job;
   memset(&job, 0, sizeof job);
   job.script = script;
   job.length = length;
   job.input = input;
   job.inputLength = inputLength;
   job.limitBytes = limitBytes;
   job.space = space;
   job.stop = stop;
   job.info = info;
   uint64_t start = nowUs();
   sys_ppu_thread_t tid;
   int spawned = spawnJoinableThread(&tid, jsThread, (uint64_t)(uintptr_t)&job, THREAD_PRIORITY_LOW, JS_THREAD_STACK, "js") == 0;
   if (spawned) joinThread(tid);
   if (space) {
      mspace_destroy(space);
      sys_memory_free(address);
   }
   if (!spawned) {
      snprintf(info->error, sizeof info->error, "no thread for the script (%u KB of stack)", JS_THREAD_STACK / 1024);
      return -1;
   }
   info->ms = (unsigned)((nowUs() - start) / 1000);
   if (job.result != 0) { free(job.output); return -1; }
   if (output) *output = job.output; else free(job.output);
   return 0;
}

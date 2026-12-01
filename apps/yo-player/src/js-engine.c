// js-engine - (V4.0.1 Age) see js-engine.h
#include "js-engine.h"
#include "quickjs/quickjs.h"
#include "thread.h"             // spawnJoinableThread, joinThread
#include "dbg.h"
#include <sys/sys_time.h>       // sys_time_get_system_time
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The thread's stack. QuickJS's parser and its interpreter recurse; JS_SetMaxStackSize keeps them a margin short of
// the end, so a script nested too deep is a RangeError, not a crash.
#define JS_THREAD_STACK  (2 * 1024 * 1024)
#define JS_STACK_MARGIN  (128 * 1024)

// ---- the heap: malloc with the size in front, so QuickJS's accounting (and its cap) holds ----

#define HEAD 16   // keeps malloc's 16-byte alignment for what QuickJS gets

typedef struct { size_t peak; } HeapCount;

static void noteSize(JSMallocState *s)
{
   HeapCount *count = (HeapCount *)s->opaque;
   if (count && s->malloc_size > count->peak) count->peak = s->malloc_size;
}

static void *heapMalloc(JSMallocState *s, size_t size)
{
   if (s->malloc_size + size + HEAD > s->malloc_limit) return NULL;
   size_t *block = (size_t *)malloc(size + HEAD);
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
   free(block);
}

static void *heapRealloc(JSMallocState *s, void *ptr, size_t size)
{
   if (!ptr) return size ? heapMalloc(s, size) : NULL;
   size_t *block = (size_t *)((char *)ptr - HEAD);
   size_t old = block[0];
   if (size == 0) { heapFree(s, ptr); return NULL; }
   if (s->malloc_size - old + size > s->malloc_limit) return NULL;
   size_t *moved = (size_t *)realloc(block, size + HEAD);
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
   char *output;
   int result;
   JsRunInfo *info;
} JsJob;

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
   HeapCount count = { 0 };
   job->result = -1;
   JSRuntime *rt = JS_NewRuntime2(&HEAP, &count);
   if (!rt) { snprintf(info->error, sizeof info->error, "no QuickJS runtime (out of memory)"); exitThread(); return; }
   if (job->limitBytes) JS_SetMemoryLimit(rt, job->limitBytes);
   JS_SetMaxStackSize(rt, JS_THREAD_STACK - JS_STACK_MARGIN);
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
   info->peakBytes = count.peak;
   exitThread();
}

int runJs(const char *script, size_t length, const char *input, size_t inputLength, size_t limitBytes,
          char **output, JsRunInfo *info)
{
   JsRunInfo spare;
   if (!info) info = &spare;
   memset(info, 0, sizeof *info);
   if (output) *output = NULL;
   if (!script) { snprintf(info->error, sizeof info->error, "no script"); return -1; }
   JsJob job;
   memset(&job, 0, sizeof job);
   job.script = script;
   job.length = length;
   job.input = input;
   job.inputLength = inputLength;
   job.limitBytes = limitBytes;
   job.info = info;
   uint64_t start = nowUs();
   sys_ppu_thread_t tid;
   if (spawnJoinableThread(&tid, jsThread, (uint64_t)(uintptr_t)&job, THREAD_PRIORITY_LOW, JS_THREAD_STACK, "js") != 0) {
      snprintf(info->error, sizeof info->error, "no thread for the script (%u KB of stack)", JS_THREAD_STACK / 1024);
      return -1;
   }
   joinThread(tid);
   info->ms = (unsigned)((nowUs() - start) / 1000);
   if (job.result != 0) { free(job.output); return -1; }
   if (output) *output = job.output; else free(job.output);
   return 0;
}

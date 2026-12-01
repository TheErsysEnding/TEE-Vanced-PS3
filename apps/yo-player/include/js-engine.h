// js-engine - (V4.0.1 Age) a JavaScript run, for the stream urls of YouTube's TV client: its formats come with an "n"
// (and often a scrambled signature) that only the player's own script turns into the values googlevideo accepts.
// QuickJS (src/quickjs, Fabrice Bellard, MIT) does the running, in a runtime of its own each time.
#ifndef JS_ENGINE_H
#define JS_ENGINE_H

#include <stddef.h>

typedef struct {
   unsigned ms;           // the whole run, from the runtime's start to its end
   size_t   peakBytes;    // QuickJS's heap at its highest
   size_t   endBytes;     // ... and what it held when the script was done (before the runtime went)
   char     error[512];   // when the run failed: the exception (its message and the first lines of its stack)
} JsRunInfo;

// Runs `script` (`length` bytes of global code, with a 0 right after them) on a thread of its own - the parser
// recurses, deeper than the app's threads have stack for. The string `input` (inputLength bytes) is the global
// __input. The script's completion value, as a string, comes back in *output (malloc'd, 0-terminated; NULL when the
// run failed). limitBytes caps QuickJS's heap (at least 8 MB): the run takes that much and an eighth more of the
// console's free memory as pages of its own while it lasts, and gives them all back - or, when there is not that
// much free (right after a video), it takes malloc's blocks. A `stop` that turns non-zero
// ends the script where it is (QuickJS asks between its instructions; not while it parses). Returns 0, or -1 with
// info->error said.
int runJs(const char *script, size_t length, const char *input, size_t inputLength, size_t limitBytes,
          volatile int *stop, char **output, JsRunInfo *info);

#endif

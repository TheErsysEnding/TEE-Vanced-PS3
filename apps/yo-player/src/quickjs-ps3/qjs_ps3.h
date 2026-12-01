// qjs_ps3.h - (V4.0.1 Age) what QuickJS (src/quickjs, vendored unchanged) wants from a POSIX C library and the Cell
// SDK's does not have. genbuild.py force-includes this file (-include) into QuickJS's own sources only, so they stay
// byte for byte the release's (src/quickjs/quickjs.sha256); the functions are in qjs_ps3.c.
//
// QuickJS runs in TEE Vanced only to solve YouTube's stream-url challenges (js-engine.c): nothing of the time or the
// atomics below is on that path, they only have to build and be harmless.
#ifndef QJS_PS3_H
#define QJS_PS3_H

#include <stddef.h>
#include <sys/time.h>      // struct timeval - but no gettimeofday
#include <time.h>          // time_t, struct tm, clockid_t - but no localtime_r, clock_gettime
#include <pthread_types.h> // struct timespec
#include <alloca.h>

#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#endif

int gettimeofday(struct timeval *tv, void *tz);
struct tm *localtime_r(const time_t *t, struct tm *out);
int clock_gettime(clockid_t id, struct timespec *ts);
size_t malloc_usable_size(void *ptr);   // in the SDK's libc, only not declared (js-engine.c brings its own allocator)

// The SDK's struct tm has no tm_gmtoff (a BSD/glibc field). Its one reader, getTimezoneOffset, then counts the
// console's clock as UTC: `-tm.tm_gmtoff / 60` becomes `-tm.tm_sec * 0 / 60`.
#define tm_gmtoff tm_sec * 0

#endif

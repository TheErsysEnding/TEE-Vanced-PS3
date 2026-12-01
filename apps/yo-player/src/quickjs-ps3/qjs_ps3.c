// qjs_ps3.c - (V4.0.1 Age) the POSIX functions qjs_ps3.h declares for QuickJS.
#include "qjs_ps3.h"

#include <sys/sys_time.h>   // sys_time_get_current_time

int gettimeofday(struct timeval *tv, void *tz)
{
   (void)tz;
   sys_time_sec_t sec = 0;
   sys_time_nsec_t nsec = 0;
   sys_time_get_current_time(&sec, &nsec);
   tv->tv_sec = (int64_t)sec;
   tv->tv_usec = (int64_t)(nsec / 1000);
   return 0;
}

struct tm *localtime_r(const time_t *t, struct tm *out)
{
   struct tm *shared = localtime(t);   // QuickJS asks from its one thread
   if (!shared) return NULL;
   *out = *shared;
   return out;
}

int clock_gettime(clockid_t id, struct timespec *ts)
{
   (void)id;
   sys_time_sec_t sec = 0;
   sys_time_nsec_t nsec = 0;
   sys_time_get_current_time(&sec, &nsec);
   ts->tv_sec = (time_t)sec;
   ts->tv_nsec = (long)nsec;
   return 0;
}

size_t malloc_usable_size(void *ptr)
{
   (void)ptr;
   return 0;
}

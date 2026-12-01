// qjs_ps3.c - (V4.0.1 Age) the POSIX functions qjs_ps3.h declares for QuickJS.
#include "qjs_ps3.h"

#include <sys/sys_time.h>   // sys_time_get_current_time
#include <pthread.h>
#include <errno.h>          // ETIMEDOUT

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

// The SDK declares POSIX threads (pthread.h) but links no library with them. QuickJS's only use is Atomics.wait and
// Atomics.notify, for SharedArrayBuffers between workers - neither of which TEE Vanced has: with one thread there is
// nothing to lock or to wake, and a wait would never end, so it says it timed out.
int pthread_mutex_lock(pthread_mutex_t *mutex) { (void)mutex; return 0; }
int pthread_mutex_unlock(pthread_mutex_t *mutex) { (void)mutex; return 0; }
int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) { (void)cond; (void)attr; return 0; }
int pthread_cond_destroy(pthread_cond_t *cond) { (void)cond; return 0; }
int pthread_cond_signal(pthread_cond_t *cond) { (void)cond; return 0; }
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) { (void)cond; (void)mutex; return ETIMEDOUT; }
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *at)
{
   (void)cond; (void)mutex; (void)at;
   return ETIMEDOUT;
}

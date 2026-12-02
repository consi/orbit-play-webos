// SPDX-License-Identifier: AGPL-3.0-only
// The webOS SDK links against glibc 2.12 so one binary runs on every TV.
// libchiaki uses two later additions; provide them here (force-included into
// the chiaki target only) instead of patching chiaki-ng's sources.
#ifndef ORBIT_COMPAT_GLIBC_H
#define ORBIT_COMPAT_GLIBC_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdlib.h>
#include <time.h>

#if !defined(__GLIBC_PREREQ) || !__GLIBC_PREREQ(2, 31)
static inline int orbit_pthread_clockjoin_np(pthread_t thread, void **retval, clockid_t clock,
                                             const struct timespec *abstime)
{
	// Convert the deadline on `clock` into a CLOCK_REALTIME deadline.
	struct timespec now_clock, now_real, real;
	clock_gettime(clock, &now_clock);
	clock_gettime(CLOCK_REALTIME, &now_real);
	long long delta_ns = (long long)(abstime->tv_sec - now_clock.tv_sec) * 1000000000LL
		+ (abstime->tv_nsec - now_clock.tv_nsec);
	if(delta_ns < 0)
		delta_ns = 0;
	long long total = (long long)now_real.tv_nsec + delta_ns % 1000000000LL;
	real.tv_sec = now_real.tv_sec + (time_t)(delta_ns / 1000000000LL) + (time_t)(total / 1000000000LL);
	real.tv_nsec = (long)(total % 1000000000LL);
	return pthread_timedjoin_np(thread, retval, &real);
}
#define pthread_clockjoin_np orbit_pthread_clockjoin_np
#endif

#if !defined(__GLIBC_PREREQ) || !__GLIBC_PREREQ(2, 16)
static inline void *orbit_aligned_alloc(size_t alignment, size_t size)
{
	void *p = NULL;
	return posix_memalign(&p, alignment, size) == 0 ? p : NULL;
}
#define aligned_alloc orbit_aligned_alloc
#endif

#endif

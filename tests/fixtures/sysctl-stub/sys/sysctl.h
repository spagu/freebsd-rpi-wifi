/*
 * Host stand-in for <sys/sysctl.h>: only what tools/sysctl-read.c uses.
 * tests/fixtures/sysctl-stub.c supplies sysctlbyname().
 */
#ifndef CYWFM_SYSCTL_STUB_H
#define	CYWFM_SYSCTL_STUB_H

#include <stddef.h>

int sysctlbyname(const char *name, void *oldp, size_t *oldlenp,
    const void *newp, size_t newlen);

#endif

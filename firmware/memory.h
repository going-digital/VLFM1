#ifndef FMPM_MEMORY_H
#define FMPM_MEMORY_H

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
/* Felucca's freestanding C library uses unsigned byte counts on PI32v2. */
void *memcpy(void *destination, const void *source, unsigned bytes);
void *memset(void *destination, int value, unsigned bytes);
int memcmp(const void *left, const void *right, unsigned bytes);
#else
#include <string.h>
#endif

#endif

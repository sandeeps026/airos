#ifndef AIROS_TYPES_H
#define AIROS_TYPES_H

/* Freestanding fixed-width integer types (no libc available in kernel!) */
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

/* Freestanding memory helpers (also exported for compiler-generated calls) */
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int val, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

#endif

#ifndef EPUB_HOST_TEST_STRING_EXTRA_H
#define EPUB_HOST_TEST_STRING_EXTRA_H

#include <stddef.h>
#include <string.h>

/* -std=c11 hides the glibc declaration on Linux hosts. */
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
size_t strlcpy(char *destination, const char *source, size_t size);
#endif

#endif

#ifndef EPUB_HOST_TEST_CONFIG_H
#define EPUB_HOST_TEST_CONFIG_H

/* Host tests compile with -std=c11; expose POSIX/BSD
 * declarations (DT_DIR, fstatat, strlcpy) on Linux. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#define IPOD_6G 1
#define MAX_PATH 1024
#define HAVE_LCD_COLOR 1

#endif

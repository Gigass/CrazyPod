#ifndef CRAZYPOD_BOOK_COVER_TEST_JPEG_LOAD_H
#define CRAZYPOD_BOOK_COVER_TEST_JPEG_LOAD_H
#include "bmp.h"
int read_jpeg_file(const char *filename, struct bitmap *bm,
                   int maxsize, int format,
                   const struct custom_format *cformat);
#endif

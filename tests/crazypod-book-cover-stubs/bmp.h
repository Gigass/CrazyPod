#ifndef CRAZYPOD_BOOK_COVER_TEST_BMP_H
#define CRAZYPOD_BOOK_COVER_TEST_BMP_H
#define FORMAT_NATIVE 1
#define FORMAT_RESIZE 2
#define FORMAT_KEEP_ASPECT 4
struct bitmap {
    int width;
    int height;
    unsigned char *data;
};
struct custom_format {
    int unused;
};
extern const struct custom_format format_native;
int read_bmp_file(const char *filename, struct bitmap *bm,
                  int maxsize, int format,
                  const struct custom_format *cformat);
#endif

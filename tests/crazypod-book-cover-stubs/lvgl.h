#ifndef CRAZYPOD_BOOK_COVER_TEST_LVGL_H
#define CRAZYPOD_BOOK_COVER_TEST_LVGL_H
#include <stddef.h>
#include <stdint.h>
#define LV_IMAGE_HEADER_MAGIC 0x19
#define LV_COLOR_FORMAT_RGB565 0x12
typedef struct {
    struct {
        uint32_t magic;
        uint32_t cf;
        uint32_t flags;
        uint32_t w;
        uint32_t h;
        uint32_t stride;
    } header;
    size_t data_size;
    const uint8_t *data;
} lv_image_dsc_t;
#endif

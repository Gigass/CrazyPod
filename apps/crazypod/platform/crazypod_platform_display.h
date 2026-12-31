#ifndef CRAZYPOD_PLATFORM_DISPLAY_H
#define CRAZYPOD_PLATFORM_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

struct crazypod_platform_display_host {
    bool (*home_native_active)(void);
    int home_native_top;
    int home_native_bottom;
    bool (*capture_desktop_native)(const lv_area_t *area);
    void (*capture_flush)(const lv_area_t *area);
    bool (*coverflow_active)(void);
    void (*coverflow_invalidate)(void);
    void (*coverflow_capture_flush)(
        int x, int y, int width, int height);
    void (*queue_present)(
        int x, int y, int width, int height);
};

lv_display_t *crazypod_platform_display_init(
    uint32_t (*tick_ms)(void),
    const struct crazypod_platform_display_host *host);
void *crazypod_platform_display_framebuffer(void);

#endif

#ifndef CRAZYPOD_EMPTY_STATE_H
#define CRAZYPOD_EMPTY_STATE_H

#include "lvgl.h"

void crazypod_empty_state_render(
    lv_obj_t *parent, const char *symbol,
    const char *title, const char *message);
void crazypod_empty_state_render_area(
    lv_obj_t *parent, int area_x, int area_width,
    const char *symbol, const char *title,
    const char *message);

#endif

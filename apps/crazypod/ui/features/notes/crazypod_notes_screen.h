#ifndef CRAZYPOD_NOTES_SCREEN_H
#define CRAZYPOD_NOTES_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

void crazypod_notes_screen_render_reader(
    lv_obj_t *content, uint32_t note_id, int first_line,
    int lines, bool dark);

#endif

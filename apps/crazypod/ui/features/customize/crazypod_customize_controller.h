#ifndef CRAZYPOD_CUSTOMIZE_CONTROLLER_H
#define CRAZYPOD_CUSTOMIZE_CONTROLLER_H

#include <stdbool.h>

#include "../../navigation/crazypod_ui_routes.h"

enum crazypod_customize_command_action {
    CRAZYPOD_CUSTOMIZE_COMMAND_NONE = 0,
    CRAZYPOD_CUSTOMIZE_COMMAND_RENDER,
    CRAZYPOD_CUSTOMIZE_COMMAND_APPEARANCE_CHANGED,
    CRAZYPOD_CUSTOMIZE_COMMAND_PUSH_ROUTE,
    CRAZYPOD_CUSTOMIZE_COMMAND_SHOW_ICON_CHOICES,
    CRAZYPOD_CUSTOMIZE_COMMAND_SHOW_APPEARANCE_CHOICES,
    CRAZYPOD_CUSTOMIZE_COMMAND_SHOW_BACKGROUND_CHOICES,
};

struct crazypod_customize_command_result {
    enum crazypod_customize_command_action action;
    enum crazypod_route route;
    int group;
    int selected;
};

bool crazypod_customize_controller_handles(enum crazypod_route route);
struct crazypod_customize_command_result
crazypod_customize_controller_select(
    enum crazypod_route route, int selected, int group);

#endif

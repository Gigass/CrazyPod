#include "config.h"

#include "../../../crazypod_l10n.h"

#include <stdio.h>

#ifdef IPOD_6G

#include "kernel.h"

#include "../../../crazypod_photos.h"
#include "../../../crazypod_videos.h"
#include "../../presentation/crazypod_glass_slots.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_media_activation.h"
#include "crazypod_photo_controller.h"
#include "crazypod_photo_screen.h"
#include "crazypod_photos_feature.h"
#include "crazypod_photos_preview.h"

static unsigned photo_generation_seen;
static unsigned photo_thumbnail_generation_seen;
static unsigned photo_view_generation_seen;
static unsigned video_generation_seen;

int crazypod_photos_feature_item_count(
    const struct route_state *state)
{
    switch(state->route) {
    case PHOTOS_ROUTE_MENU:
        return 4;
    case PHOTOS_ROUTE_LIBRARY:
    case PHOTOS_ROUTE_DELETE_PHOTOS:
        return crazypod_photo_count();
    case PHOTOS_ROUTE_VIDEOS:
    case PHOTOS_ROUTE_DELETE_VIDEOS:
        return crazypod_video_count();
    case PHOTOS_ROUTE_FAVORITES:
        return crazypod_photo_favorite_count();
    case PHOTOS_ROUTE_DELETE_MENU:
        return 2;
    case PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM:
    case PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM:
        return 1;
    case PHOTOS_ROUTE_DETAIL:
        return 2;
    default:
        return 0;
    }
}

const char *crazypod_photos_feature_title(
    const struct route_state *state)
{
    switch(state->route) {
    case PHOTOS_ROUTE_MENU:
        return CP_TR("MEDIA");
    case PHOTOS_ROUTE_LIBRARY:
        return CP_TR("PHOTOS");
    case PHOTOS_ROUTE_VIDEOS:
        return CP_TR("VIDEOS");
    case PHOTOS_ROUTE_FAVORITES:
        return CP_TR("FAVORITES");
    case PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM:
    case PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM: {
        static char delete_title[128];
        const char *name =
            state->route == PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM
                ? crazypod_photo_name(state->group)
                : crazypod_video_name(state->group);

        snprintf(delete_title, sizeof(delete_title),
                 "%s: %s", CP_TR("DELETE"),
                 name != NULL && name[0] != '\0' ? name : "");
        return delete_title;
    }
    case PHOTOS_ROUTE_DELETE_MENU:
    case PHOTOS_ROUTE_DELETE_PHOTOS:
    case PHOTOS_ROUTE_DELETE_VIDEOS:
        return CP_TR("DELETE");
    case PHOTOS_ROUTE_DETAIL:
        return CP_TR("PHOTO");
    default:
        return "";
    }
}

bool crazypod_photos_feature_item_detail(
    const struct route_state *state, int index,
    const char **detail)
{
    static char buffer[48];
    int count;

    *detail = NULL;
    if(state->route == PHOTOS_ROUTE_VIDEOS ||
       state->route == PHOTOS_ROUTE_DELETE_VIDEOS) {
        uint32_t duration =
            crazypod_video_duration_seconds(index);
        uint32_t resume =
            crazypod_video_resume_seconds(index);

        if(duration == 0 && resume == 0)
            return true;
        if(resume > 0)
            snprintf(buffer, sizeof(buffer),
                     "%u:%02u / %u:%02u",
                     (unsigned)(resume / 60),
                     (unsigned)(resume % 60),
                     (unsigned)(duration / 60),
                     (unsigned)(duration % 60));
        else
            snprintf(buffer, sizeof(buffer),
                     "%u:%02u",
                     (unsigned)(duration / 60),
                     (unsigned)(duration % 60));
        *detail = buffer;
        return true;
    }
    if(state->route != PHOTOS_ROUTE_MENU ||
       index < 0 || index > 3)
        return true;
    count = index == 0 ? crazypod_photo_count()
        : index == 1 ? crazypod_video_count()
        : index == 2 ? crazypod_photo_favorite_count()
        : crazypod_photo_count() + crazypod_video_count();
    if(index == 3)
        snprintf(buffer, sizeof(buffer),
                 CP_FMT("%d"), count);
    else
        snprintf(buffer, sizeof(buffer),
                 index == 1
                    ? (count == 1 ? CP_FMT("%d video")
                                  : CP_FMT("%d videos"))
                    : (count == 1 ? CP_FMT("%d photo")
                                  : CP_FMT("%d photos")),
                 count);
    *detail = buffer;
    return true;
}

bool crazypod_photos_feature_item_title(
    const struct route_state *state, int index,
    const char **title)
{
    switch(state->route) {
    case PHOTOS_ROUTE_MENU: {
        static const char *const titles[] = {
            CP_TR("Photos"), CP_TR("Videos"), CP_TR("Favorites"),
            CP_TR("Delete")
        };

        *title = index >= 0 && index < 4 ? titles[index] : "";
        return true;
    }
    case PHOTOS_ROUTE_LIBRARY:
    case PHOTOS_ROUTE_DELETE_PHOTOS:
        *title = crazypod_photo_name(index);
        return true;
    case PHOTOS_ROUTE_VIDEOS:
    case PHOTOS_ROUTE_DELETE_VIDEOS:
        *title = crazypod_video_name(index);
        return true;
    case PHOTOS_ROUTE_FAVORITES:
        *title = crazypod_photo_name(
            crazypod_photo_favorite_index(index));
        return true;
    case PHOTOS_ROUTE_DETAIL:
        *title = index == 0 ? CP_TR("Fit") : "2x";
        return true;
    case PHOTOS_ROUTE_DELETE_MENU:
        *title = index == 0 ? CP_TR("Photos") : CP_TR("Videos");
        return true;
    case PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM:
    case PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM:
        *title = CP_TR("Hold Center to Delete");
        return true;
    default:
        return false;
    }
}

enum crazypod_menu_icon crazypod_photos_feature_item_icon(
    const struct route_state *state, int index)
{
    static const enum crazypod_menu_icon root_icons[] = {
        CRAZYPOD_MENU_ICON_PHOTO,
        CRAZYPOD_MENU_ICON_VIDEO,
        CRAZYPOD_MENU_ICON_FAVORITE,
        CRAZYPOD_MENU_ICON_TRASH,
    };

    if(index < 0)
        return CRAZYPOD_MENU_ICON_NONE;
    switch(state->route) {
    case PHOTOS_ROUTE_MENU:
        return index < (int)(sizeof(root_icons) / sizeof(root_icons[0]))
            ? root_icons[index] : CRAZYPOD_MENU_ICON_NONE;
    case PHOTOS_ROUTE_LIBRARY:
    case PHOTOS_ROUTE_FAVORITES:
    case PHOTOS_ROUTE_DELETE_PHOTOS:
        return CRAZYPOD_MENU_ICON_PHOTO;
    case PHOTOS_ROUTE_VIDEOS:
    case PHOTOS_ROUTE_DELETE_VIDEOS:
        return CRAZYPOD_MENU_ICON_VIDEO;
    case PHOTOS_ROUTE_DELETE_MENU:
        return index == 0 ? CRAZYPOD_MENU_ICON_PHOTO :
            index == 1 ? CRAZYPOD_MENU_ICON_VIDEO :
            CRAZYPOD_MENU_ICON_NONE;
    case PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM:
    case PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM:
        return CRAZYPOD_MENU_ICON_TRASH;
    case PHOTOS_ROUTE_DETAIL:
        return CRAZYPOD_MENU_ICON_DISPLAY;
    default:
        return CRAZYPOD_MENU_ICON_NONE;
    }
}

int crazypod_photos_feature_route_index(
    const struct route_state *state, int position)
{
    if(state->route == PHOTOS_ROUTE_FAVORITES)
        return crazypod_photo_favorite_index(position);
    if(state->route == PHOTOS_ROUTE_LIBRARY ||
       state->route == PHOTOS_ROUTE_DELETE_PHOTOS)
        return position;
    return -1;
}

void crazypod_photos_feature_initialize_media(void)
{
    photo_generation_seen = crazypod_photo_generation();
    photo_thumbnail_generation_seen =
        crazypod_photo_thumbnail_generation();
    photo_view_generation_seen =
        crazypod_photo_view_generation();
    video_generation_seen = crazypod_video_generation();
}

void crazypod_photos_feature_note_video_generation(
    unsigned generation)
{
    video_generation_seen = generation;
}

enum crazypod_feature_media_update
crazypod_photos_feature_poll_media(
    enum crazypod_route route, bool blocked,
    bool preview_motion_active)
{
    enum crazypod_feature_media_update update =
        CRAZYPOD_FEATURE_MEDIA_NONE;
    unsigned generation;

    if(blocked)
        return update;
    if(route == PHOTOS_ROUTE_DETAIL) {
        generation = crazypod_photo_view_generation();
        if(generation != photo_view_generation_seen) {
            photo_view_generation_seen = generation;
            update = CRAZYPOD_FEATURE_MEDIA_ROUTE;
        }
    }
    else {
        generation = crazypod_photo_thumbnail_generation();
        if(generation != photo_thumbnail_generation_seen) {
            if(route == PHOTOS_ROUTE_MENU &&
               preview_motion_active)
                return update;
            photo_thumbnail_generation_seen = generation;
            if(route == PHOTOS_ROUTE_MENU)
                update = CRAZYPOD_FEATURE_MEDIA_PREVIEW;
            else if(route == PHOTOS_ROUTE_LIBRARY ||
                    route == PHOTOS_ROUTE_FAVORITES ||
                    route == PHOTOS_ROUTE_DELETE_PHOTOS)
                crazypod_photo_screen_refresh_grid_media();
            else if(route ==
                    PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM)
                update = CRAZYPOD_FEATURE_MEDIA_ROUTE;
        }
        generation = crazypod_photo_generation();
        if(generation != photo_generation_seen) {
            if(route == PHOTOS_ROUTE_MENU &&
               preview_motion_active)
                return update;
            photo_generation_seen = generation;
            if(route == PHOTOS_ROUTE_MENU)
                update = CRAZYPOD_FEATURE_MEDIA_PREVIEW;
            else if(route == PHOTOS_ROUTE_LIBRARY ||
                    route == PHOTOS_ROUTE_FAVORITES ||
                    route == PHOTOS_ROUTE_DELETE_PHOTOS ||
                    route == PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM)
                update = CRAZYPOD_FEATURE_MEDIA_ROUTE;
        }
    }

    generation = crazypod_video_generation();
    if(generation != video_generation_seen) {
        if((route == PHOTOS_ROUTE_MENU ||
            route == PHOTOS_ROUTE_VIDEOS ||
            route == PHOTOS_ROUTE_DELETE_MENU ||
            route == PHOTOS_ROUTE_DELETE_VIDEOS) &&
           preview_motion_active)
            return update;
        video_generation_seen = generation;
        if(route == PHOTOS_ROUTE_MENU ||
           route == PHOTOS_ROUTE_VIDEOS ||
           route == PHOTOS_ROUTE_DELETE_MENU ||
           route == PHOTOS_ROUTE_DELETE_VIDEOS)
            update = CRAZYPOD_FEATURE_MEDIA_PREVIEW;
        else if(route == PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM)
            update = CRAZYPOD_FEATURE_MEDIA_ROUTE;
    }
    return update;
}

bool crazypod_photos_feature_activate(
    struct route_state *state,
    const struct crazypod_photos_activation_host *host)
{
    const struct crazypod_media_activation_result action =
        crazypod_media_activation_execute(state);

    if(action.kind == CRAZYPOD_MEDIA_ACTIVATION_UNHANDLED)
        return false;
    if(action.kind == CRAZYPOD_MEDIA_ACTIVATION_PUSH)
        host->push(action.route, action.group);
    else if(action.kind ==
            CRAZYPOD_MEDIA_ACTIVATION_PUSH_SELECTED)
        host->push_selected(
            action.route, action.group, action.selected);
    else if(action.kind == CRAZYPOD_MEDIA_ACTIVATION_RENDER) {
        if(action.video_generation != 0)
            crazypod_photos_feature_note_video_generation(
                action.video_generation);
        host->render(false);
    }
    return true;
}

static lv_obj_t *create_detail_info_panel(
    lv_obj_t *parent, int x, int y, int width, int height,
    int radius, void *context)
{
    (void)context;
    return crazypod_glass_slot_panel(
        CRAZYPOD_GLASS_SLOT_INFO_BAR,
        crazypod_glass_slot_prepare_frame(
            CRAZYPOD_GLASS_SLOT_INFO_BAR,
            x, y, width, height,
            CRAZYPOD_GLASS_TEXT_PANEL),
        parent, x, y, width, height, radius,
        CRAZYPOD_GLASS_TEXT_PANEL);
}

bool crazypod_photos_feature_render(
    const struct route_state *state,
    const struct crazypod_photos_render_context *context)
{
    enum crazypod_photo_grid_mode mode;
    int photo_index;

    if(state->route == PHOTOS_ROUTE_LIBRARY ||
       state->route == PHOTOS_ROUTE_FAVORITES ||
       state->route == PHOTOS_ROUTE_DELETE_PHOTOS) {
        mode = state->route == PHOTOS_ROUTE_FAVORITES
            ? CRAZYPOD_PHOTO_GRID_FAVORITES
            : state->route == PHOTOS_ROUTE_DELETE_PHOTOS
                ? CRAZYPOD_PHOTO_GRID_DELETE
            : CRAZYPOD_PHOTO_GRID_LIBRARY;
        crazypod_photo_screen_render_grid(
            context->parent, mode, state->selected,
            crazypod_photos_feature_title(state),
            context->metadata_font, context->primary_color,
            context->panel_color);
        photo_index = crazypod_photo_screen_grid_index(
            mode, state->selected);
        if(state->route != PHOTOS_ROUTE_DELETE_PHOTOS)
            crazypod_photo_screen_render_favorite_status(
                context->parent, photo_index,
                context->foreground_color);
        return true;
    }
    if(state->route == PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM ||
       state->route == PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM) {
        bool video = state->route ==
            PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM;
        const lv_image_dsc_t *descriptor = video
            ? crazypod_video_poster(state->group)
            : crazypod_photo_thumbnail(0, state->group);

        crazypod_photo_screen_render_delete_confirmation(
            context->parent,
            video ? crazypod_video_name(state->group)
                  : crazypod_photo_name(state->group),
            descriptor, video,
            context->foreground_color,
            context->muted_color);
        return true;
    }
    if(state->route != PHOTOS_ROUTE_DETAIL)
        return false;
    crazypod_photo_screen_render_detail(
        context->parent, state->group,
        context->foreground_color,
        create_detail_info_panel, NULL);
    crazypod_photo_screen_render_favorite_status(
        context->parent, state->group,
        context->foreground_color);
    return true;
}

struct crazypod_photos_confirmation_result
crazypod_photos_feature_confirm(
    const struct route_state *state)
{
    struct crazypod_photos_confirmation_result result = { 0 };
    int count;

    if(state->route != PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM &&
       state->route != PHOTOS_ROUTE_DELETE_VIDEO_CONFIRM)
        return result;
    result.handled = true;
    result.return_route = state->route ==
        PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM
            ? PHOTOS_ROUTE_DELETE_PHOTOS
            : PHOTOS_ROUTE_DELETE_VIDEOS;
    result.deleted = state->route ==
        PHOTOS_ROUTE_DELETE_PHOTO_CONFIRM
            ? crazypod_photo_delete(state->group)
            : crazypod_video_delete(state->group);
    count = result.return_route == PHOTOS_ROUTE_DELETE_PHOTOS
        ? crazypod_photo_count() : crazypod_video_count();
    result.selected = state->group;
    if(result.selected >= count)
        result.selected = count > 0 ? count - 1 : 0;
    return result;
}

lv_obj_t *crazypod_photos_feature_render_image(
    lv_obj_t *parent, const lv_image_dsc_t *descriptor,
    int x, int y, int width, int height)
{
    return crazypod_photo_screen_render_image(
        parent, descriptor, x, y, width, height);
}

void crazypod_photos_feature_render_wallpaper_grid(
    lv_obj_t *parent, int selected, const char *title,
    const lv_font_t *title_font,
    uint32_t primary_color, uint32_t panel_color)
{
    crazypod_photo_screen_render_grid(
        parent, CRAZYPOD_PHOTO_GRID_WALLPAPER,
        selected, title, title_font,
        primary_color, panel_color);
}

void crazypod_photos_feature_refresh_grid_media(void)
{
    crazypod_photo_screen_refresh_grid_media();
}

void crazypod_photos_feature_note_direction(long now)
{
    crazypod_photo_controller_note_direction(now);
}

void crazypod_photos_feature_render_preview(
    const struct route_state *state, lv_obj_t *parent,
    bool videos, bool defer_media,
    bool *media_deferred)
{
    const struct crazypod_photos_preview_context context = {
        .parent = parent,
        .defer_media = defer_media,
        .media_deferred = media_deferred,
    };

    if(videos)
        crazypod_videos_preview_render(state, &context);
    else
        crazypod_photos_preview_render(state, &context);
}

void crazypod_photos_feature_prefetch_preview(
    const struct route_state *state)
{
    int count;
    int index;

    if(state == NULL)
        return;
    if(state->route == PHOTOS_ROUTE_MENU) {
        if(state->selected == 0) {
            count = crazypod_photo_count();
            for(index = 0; index < count && index < 3; ++index)
                (void)crazypod_photo_thumbnail(index, index);
        }
        else if(state->selected == 1 && crazypod_video_count() > 0)
            (void)crazypod_video_poster(0);
        else if(state->selected == 2) {
            index = crazypod_photo_favorite_index(0);
            if(index >= 0)
                (void)crazypod_photo_thumbnail(0, index);
        }
        return;
    }
    if(state->route == PHOTOS_ROUTE_DELETE_MENU) {
        if(state->selected == 0 && crazypod_photo_count() > 0)
            (void)crazypod_photo_thumbnail(0, 0);
        else if(state->selected == 1 && crazypod_video_count() > 0)
            (void)crazypod_video_poster(0);
        return;
    }
    if((state->route == PHOTOS_ROUTE_VIDEOS ||
        state->route == PHOTOS_ROUTE_DELETE_VIDEOS) &&
       state->selected >= 0 &&
       state->selected < crazypod_video_count())
        (void)crazypod_video_poster(state->selected);
}

void crazypod_photos_feature_reset_controller(void)
{
    crazypod_photo_controller_reset();
}

void crazypod_photos_feature_open_detail(int zoom_percent)
{
    crazypod_photo_controller_open_detail(zoom_percent);
}

void crazypod_photos_feature_reset_view(void)
{
    crazypod_photo_screen_reset_transient();
}

#endif

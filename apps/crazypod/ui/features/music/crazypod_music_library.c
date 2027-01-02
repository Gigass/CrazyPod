#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>

#include "kernel.h"
#include "lvgl.h"

#include "../../../crazypod_artwork.h"
#include "../../../crazypod_music.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_music_feature.h"

#define COLOR_DETAIL 0x08080D
#define COLOR_WHITE 0xFFFFFF
#define COLOR_CYAN 0x26CFF5

struct music_library_state {
    struct crazypod_music_library_host host;
    lv_obj_t *loading_detail;
    bool loaded;
    bool loading;
    bool scan_start_failed;
    enum crazypod_music_scan_failure scan_failure;
    bool artwork_cache_failed;
    bool scan_pending;
    bool artwork_preparing;
    unsigned scan_generation_seen;
    long scan_not_before;
    long loading_since;
    int loading_elapsed_shown;
    int artwork_completed_shown;
    int artwork_total_shown;
    char loading_detail_base[64];
};

static struct music_library_state library;

static const char *scan_failure_detail(void)
{
    switch(library.scan_failure) {
    case CRAZYPOD_MUSIC_SCAN_NO_MEMORY:
        return CP_FMT("Not enough memory to build the music library");
    case CRAZYPOD_MUSIC_SCAN_LIBRARY_CHANGED:
        return CP_FMT("Music files changed during the library scan");
    case CRAZYPOD_MUSIC_SCAN_OK:
    default:
        return CP_FMT("No background thread was available");
    }
}

static bool loading_failed(void)
{
    return library.artwork_cache_failed ||
        library.scan_start_failed ||
        library.scan_failure != CRAZYPOD_MUSIC_SCAN_OK;
}

static int loading_elapsed_seconds(void)
{
    long elapsed;

    if(library.loading_since == 0)
        return 0;
    elapsed = (long)(current_tick - library.loading_since);
    if(elapsed < 0)
        return 0;
    return (int)(elapsed / HZ);
}

static void render_loading(void)
{
    lv_obj_t *symbol;
    lv_obj_t *title;
    lv_obj_t *detail_label;
    char detail[64];

    if(library.host.parent == NULL ||
       library.host.prepare_loading_surface == NULL)
        return;
    library.host.prepare_loading_surface();
    symbol = crazypod_ui_widget_label(
        library.host.parent, LV_SYMBOL_REFRESH,
        &lv_font_montserrat_24, COLOR_CYAN, LV_OPA_COVER);
    lv_obj_set_pos(symbol, 148, 91);
    title = crazypod_ui_widget_label(
        library.host.parent,
        library.artwork_cache_failed
            ? CP_TR("Artwork Cache Failed")
            : library.scan_start_failed ||
                library.scan_failure != CRAZYPOD_MUSIC_SCAN_OK
                ? CP_TR("Library Scan Failed")
                : library.artwork_preparing
                    ? CP_TR("Preparing Album Artwork")
                    : crazypod_music_catalog_validation() ==
                        CRAZYPOD_MUSIC_VALIDATION_RUNNING
                        ? CP_TR("Checking Music Library")
                        : CP_TR("Building Music Library"),
        &lv_font_montserrat_12, COLOR_WHITE, LV_OPA_COVER);
    lv_obj_set_width(title, 260);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(title, 30, 132);
    library.artwork_completed_shown = -1;
    library.artwork_total_shown = -1;
    if(library.artwork_preparing) {
        library.artwork_completed_shown =
            crazypod_artwork_library_prime_completed();
        library.artwork_total_shown =
            crazypod_artwork_library_prime_total();
        snprintf(detail, sizeof(detail), CP_FMT("%d / %d albums"),
                 library.artwork_completed_shown,
                 library.artwork_total_shown);
    }
    else {
        snprintf(
            detail, sizeof(detail), "%s",
            library.artwork_cache_failed
                ? CP_FMT("Could not commit the album artwork cache")
                : library.scan_start_failed ||
                    library.scan_failure != CRAZYPOD_MUSIC_SCAN_OK
                    ? scan_failure_detail()
                    : crazypod_music_catalog_validation() ==
                        CRAZYPOD_MUSIC_VALIDATION_RUNNING
                        ? CP_FMT("Checking local file names, sizes and dates")
                        : CP_FMT("Reading local files and metadata"));
    }
    snprintf(library.loading_detail_base,
             sizeof(library.loading_detail_base), "%s", detail);
    library.loading_elapsed_shown = -1;
    if(!library.artwork_preparing && !loading_failed()) {
        int elapsed = loading_elapsed_seconds();
        char timed[96];

        library.loading_elapsed_shown = elapsed;
        snprintf(timed, sizeof(timed), CP_FMT("%s · %ds"),
                 detail, elapsed);
        snprintf(detail, sizeof(detail), "%s", timed);
    }
    detail_label = crazypod_ui_widget_label(
        library.host.parent, detail, &lv_font_montserrat_10,
        COLOR_WHITE, 185);
    library.loading_detail = detail_label;
    lv_obj_set_width(detail_label, 260);
    lv_obj_set_style_text_align(
        detail_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(detail_label, 30, 155);
    if(loading_failed()) {
        lv_obj_t *hint = crazypod_ui_widget_label(
            library.host.parent,
            CP_TR("Press MENU to go back. "
                  "Re-entering will retry."),
            &lv_font_montserrat_10, COLOR_WHITE, 185);

        lv_obj_set_width(hint, 260);
        lv_obj_set_style_text_align(
            hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(hint, 30, 182);
    }
}

static void finish_loading(void)
{
    library.loading = false;
    library.loading_since = 0;
    library.loading_detail = NULL;
    if(library.host.route_visible != NULL &&
       library.host.route_visible() &&
       library.host.render_route != NULL)
        library.host.render_route(true);
}

static void begin_artwork_preparation(void)
{
    if(crazypod_music_album_count() == 0 ||
       crazypod_artwork_library_cache_ready()) {
        library.loaded = true;
        library.artwork_preparing = false;
        library.artwork_cache_failed = false;
        if(library.loading)
            finish_loading();
        else if(library.host.route_visible != NULL &&
                library.host.route_visible() &&
                library.host.render_route != NULL)
            library.host.render_route(true);
        return;
    }

    library.loaded = false;
    library.loading = true;
    library.artwork_preparing = true;
    library.artwork_cache_failed = false;
    crazypod_artwork_prime_library();
    render_loading();
    lv_refr_now(NULL);
}

void crazypod_music_library_configure(
    const struct crazypod_music_library_host *host)
{
    if(host != NULL)
        library.host = *host;
}

void crazypod_music_library_initialize(long now)
{
    bool catalog_ready = crazypod_music_catalog_ready();

    library.loading_detail = NULL;
    library.scan_generation_seen = crazypod_music_scan_generation();
    library.loaded = false;
    library.loading = false;
    library.scan_start_failed = false;
    library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
    library.artwork_cache_failed = false;
    library.artwork_preparing = false;
    library.scan_pending = !catalog_ready ||
        crazypod_music_library_needs_validation(
            catalog_ready, crazypod_music_catalog_validation());
    library.scan_not_before = now + HZ;
}

void crazypod_music_library_begin(long now)
{
    /* The deferred boot catalog load may have completed
     * after initialize recorded scan_pending against the
     * not-yet-loaded catalog. A ready, current catalog
     * needs no scan and no loading page. */
    if(library.scan_pending &&
       crazypod_music_catalog_ready() &&
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_CURRENT)
        library.scan_pending = false;
    if(crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_RUNNING ||
       library.scan_pending ||
       crazypod_music_is_scanning() ||
       library.artwork_preparing ||
       crazypod_music_scan_generation() !=
           library.scan_generation_seen) {
        library.loaded = false;
        library.loading = true;
        if(library.loading_since == 0)
            library.loading_since = now;
        library.scan_start_failed = false;
        library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
        render_loading();
        lv_refr_now(NULL);
        return;
    }
    if(crazypod_music_catalog_ready()) {
        begin_artwork_preparation();
        return;
    }

    library.loaded = false;
    library.loading = true;
    library.loading_since = now;
    library.scan_start_failed = false;
    library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
    library.artwork_cache_failed = false;
    library.scan_generation_seen = crazypod_music_scan_generation();
    library.scan_pending = true;
    library.scan_not_before = now;
    render_loading();
    lv_refr_now(NULL);
}

void crazypod_music_library_leave(long now)
{
    bool pending = library.scan_pending;

    crazypod_music_cancel_scan();
    crazypod_artwork_cancel_library_prime();
    library.loading = false;
    library.loading_since = 0;
    library.loading_detail = NULL;
    library.scan_start_failed = false;
    library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
    library.artwork_cache_failed = false;
    library.artwork_preparing = false;
    library.scan_generation_seen =
        crazypod_music_scan_generation();
    library.scan_pending =
        pending || !crazypod_music_catalog_ready();
    library.scan_not_before = now;
    library.loaded = false;
}

void crazypod_music_library_service(long now, bool storage_active)
{
    if(library.scan_pending && !library.loading &&
       crazypod_music_catalog_ready() &&
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_CURRENT)
        library.scan_pending = false;
    if(!storage_active &&
       crazypod_music_take_catalog_stale()) {
        crazypod_artwork_invalidate_library_cache();
        crazypod_music_library_schedule_rescan(now);
    }
    if(!library.scan_pending || storage_active ||
       !library.loading ||
       crazypod_music_is_scanning() ||
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_RUNNING ||
       TIME_BEFORE(now, library.scan_not_before))
        return;

    if(crazypod_music_catalog_ready() &&
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_UNCHECKED) {
        library.scan_pending = false;
        if(!crazypod_music_validate_catalog_async()) {
            library.scan_start_failed = true;
            if(library.loading)
                render_loading();
        }
        return;
    }
    if(crazypod_music_catalog_ready() &&
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_CURRENT) {
        library.scan_pending = false;
        begin_artwork_preparation();
        return;
    }

    library.scan_pending = false;
    library.scan_generation_seen = crazypod_music_scan_generation();
    library.artwork_preparing = false;
    library.artwork_cache_failed = false;
    library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
    crazypod_artwork_cancel_library_prime();
    if(!crazypod_music_scan_async()) {
        library.scan_start_failed = true;
        if(library.loading)
            render_loading();
    }
}

bool crazypod_music_library_update(void)
{
    enum crazypod_music_catalog_validation validation =
        crazypod_music_catalog_validation();

    if(!crazypod_music_is_scanning() &&
       crazypod_music_scan_generation() !=
           library.scan_generation_seen) {
        library.scan_generation_seen =
            crazypod_music_scan_generation();
        if(crazypod_music_catalog_ready())
            begin_artwork_preparation();
        else {
            library.scan_failure =
                crazypod_music_scan_failure_reason();
            if(library.scan_failure != CRAZYPOD_MUSIC_SCAN_OK &&
               library.loading)
                render_loading();
        }
    }
    if(!library.artwork_preparing &&
       !library.artwork_cache_failed &&
       library.loading && !library.scan_pending &&
       !crazypod_music_is_scanning() &&
       crazypod_music_catalog_ready() &&
       (validation == CRAZYPOD_MUSIC_VALIDATION_CURRENT ||
        validation == CRAZYPOD_MUSIC_VALIDATION_FAILED)) {
        begin_artwork_preparation();
    }
    if(library.loading && !library.artwork_preparing &&
       !loading_failed() && library.loading_detail != NULL) {
        int elapsed = loading_elapsed_seconds();

        if(elapsed != library.loading_elapsed_shown) {
            char timed[96];

            library.loading_elapsed_shown = elapsed;
            snprintf(timed, sizeof(timed),
                     CP_FMT("%s · %ds"),
                     library.loading_detail_base, elapsed);
            CP_LV_LABEL_SET_TEXT(
                library.loading_detail, timed);
        }
    }
    if(library.artwork_preparing) {
        if(library.loading_detail != NULL) {
            int completed =
                crazypod_artwork_library_prime_completed();
            int total = crazypod_artwork_library_prime_total();

            /* The 250 ms playback tick lands here while
             * priming; an album takes far longer than one
             * tick, and set_text reallocates and
             * invalidates the label even when the counts
             * have not moved. */
            if(completed != library.artwork_completed_shown ||
               total != library.artwork_total_shown) {
                char progress[48];

                library.artwork_completed_shown = completed;
                library.artwork_total_shown = total;
                snprintf(progress, sizeof(progress),
                         CP_FMT("%d / %d albums"),
                         completed, total);
                CP_LV_LABEL_SET_TEXT(
                    library.loading_detail, progress);
            }
        }
        if(crazypod_artwork_library_prime_failed()) {
            library.artwork_preparing = false;
            library.artwork_cache_failed = true;
            if(library.loading)
                render_loading();
            return true;
        }
        if(!crazypod_artwork_library_priming()) {
            library.artwork_preparing = false;
            library.loaded =
                crazypod_artwork_library_cache_ready();
            if(library.loaded && library.loading)
                finish_loading();
            else if(!library.loaded) {
                library.artwork_cache_failed = true;
                if(library.loading)
                    render_loading();
            }
        }
    }
    return library.loading;
}

void crazypod_music_library_schedule_rescan(long not_before)
{
    library.scan_pending = true;
    library.scan_not_before = not_before;
    library.loaded = false;
    library.artwork_preparing = false;
    library.scan_failure = CRAZYPOD_MUSIC_SCAN_OK;
    crazypod_artwork_cancel_library_prime();
    if(library.host.route_visible != NULL &&
       library.host.route_visible()) {
        library.loading = true;
        library.loading_since = current_tick;
        library.scan_start_failed = false;
        render_loading();
        lv_refr_now(NULL);
    }
}

bool crazypod_music_library_loaded(void)
{
    return library.loaded;
}

bool crazypod_music_library_loading(void)
{
    return library.loading;
}

bool crazypod_music_library_preparing_artwork(void)
{
    return library.artwork_preparing;
}

#endif

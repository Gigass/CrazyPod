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
    lv_obj_t *fill;
    lv_obj_t *percent;
    struct crazypod_music_progress last;
    bool loaded;
    bool loading;
    bool scan_start_failed;
    enum crazypod_music_scan_failure scan_failure;
    bool artwork_cache_failed;
    bool scan_pending;
    bool artwork_preparing;
    unsigned scan_generation_seen;
    long scan_not_before;
};

static struct music_library_state library;

static const char *scan_failure_detail(void)
{
    switch(library.scan_failure) {
    case CRAZYPOD_MUSIC_SCAN_NO_MEMORY:
        return CP_FMT("Not enough memory to build the music library");
    case CRAZYPOD_MUSIC_SCAN_SAVE_FAILED:
        return CP_FMT("Could not save the library cache");
    case CRAZYPOD_MUSIC_SCAN_LIBRARY_CHANGED:
        return CP_FMT("Music files changed during the library scan");
    case CRAZYPOD_MUSIC_SCAN_OK:
    default:
        return CP_FMT("No background thread was available");
    }
}

#define PROGRESS_LEFT 46
#define PROGRESS_WIDTH 228

static bool has_failure(void)
{
    return library.artwork_cache_failed || library.scan_start_failed ||
        library.scan_failure != CRAZYPOD_MUSIC_SCAN_OK;
}

static struct crazypod_music_progress current_progress(void)
{
    struct crazypod_music_progress p = { CP_MUSIC_WAIT, 0, 0 };

    if(has_failure())
        return p;
    if(library.artwork_preparing) {
        p.phase = CP_MUSIC_ART;
        p.done = crazypod_artwork_library_prime_completed();
        p.total = crazypod_artwork_library_prime_total();
        return p;
    }
    if(crazypod_music_is_scanning() ||
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_RUNNING)
        return crazypod_music_progress_snapshot();
    return p;
}

static const char *phase_title(enum crazypod_music_phase phase)
{
    if(library.artwork_cache_failed)
        return CP_TR("Artwork Cache Failed");
    if(library.scan_failure == CRAZYPOD_MUSIC_SCAN_SAVE_FAILED)
        return CP_TR("Library Save Failed");
    if(has_failure())
        return CP_TR("Library Scan Failed");
    switch(phase) {
    case CP_MUSIC_COUNT: return CP_TR("Counting Music Files");
    case CP_MUSIC_READ:  return CP_TR("Reading Song Tags");
    case CP_MUSIC_INDEX: return CP_TR("Organizing Music");
    case CP_MUSIC_WRITE: return CP_TR("Saving Music Library");
    case CP_MUSIC_SYNC:  return CP_TR("Finishing Library Save");
    case CP_MUSIC_CHECK: return CP_TR("Checking Music Library");
    case CP_MUSIC_ART:   return CP_TR("Preparing Album Artwork");
    default:             return CP_TR("Building Music Library");
    }
}

static const char *phase_icon(enum crazypod_music_phase phase)
{
    if(has_failure())
        return LV_SYMBOL_WARNING;
    switch(phase) {
    case CP_MUSIC_READ:  return LV_SYMBOL_AUDIO;
    case CP_MUSIC_INDEX: return LV_SYMBOL_LIST;
    case CP_MUSIC_WRITE:
    case CP_MUSIC_SYNC:  return LV_SYMBOL_SAVE;
    case CP_MUSIC_ART:   return LV_SYMBOL_IMAGE;
    default:             return LV_SYMBOL_REFRESH;
    }
}

static void describe(char *text, size_t size,
                     struct crazypod_music_progress p)
{
    if(has_failure()) {
        if(library.scan_failure == CRAZYPOD_MUSIC_SCAN_SAVE_FAILED) {
            uint32_t error = crazypod_music_io_failure();
            if(error) {
                snprintf(text, size, "%s\nCP35 ATA %08lx",
                         scan_failure_detail(), (unsigned long)error);
                return;
            }
        }
        snprintf(text, size, "%s", library.artwork_cache_failed
            ? CP_FMT("Could not commit the album artwork cache")
            : scan_failure_detail());
    }
    else if(p.phase == CP_MUSIC_SYNC)
        snprintf(text, size, "%s", CP_FMT("Keep the player on"));
    else if(p.phase == CP_MUSIC_WAIT)
        snprintf(text, size, "%s", CP_FMT("Reading local files and metadata"));
    else if(p.phase == CP_MUSIC_CHECK && p.done == 0)
        snprintf(text, size, "%s",
                 CP_FMT("Checking local file names, sizes and dates"));
    else if(!crazypod_music_has_total(p)) {
        const char *format = p.phase == CP_MUSIC_CHECK
            ? CP_FMT("%lu files checked") : CP_FMT("%lu files found");
        snprintf(text, size, format, (unsigned long)p.done);
    }
    else if(p.phase == CP_MUSIC_ART)
        snprintf(text, size, CP_FMT("%d / %d albums"),
                 (int)p.done, (int)p.total);
    else if(p.phase == CP_MUSIC_WRITE)
        snprintf(text, size, CP_FMT("%lu / %lu KiB"),
                 (unsigned long)(p.done / 1024),
                 (unsigned long)(1 + (p.total - 1) / 1024));
    else
        snprintf(text, size, "%lu / %lu", (unsigned long)p.done,
                 (unsigned long)p.total);
}

static void draw_progress(struct crazypod_music_progress p)
{
    unsigned percent = crazypod_music_percent(p);
    char text[128];

    describe(text, sizeof(text), p);
    CP_LV_LABEL_SET_TEXT(library.loading_detail, text);
    if(library.fill != NULL) {
        char value[16];
        unsigned width = (uint64_t)p.done * PROGRESS_WIDTH / p.total;
        if(p.done && !width)
            width = 1;
        if(p.phase == CP_MUSIC_WRITE && width == PROGRESS_WIDTH)
            --width;
        lv_obj_set_width(library.fill, (int)width);
        snprintf(value, sizeof(value), "%u%%", percent);
        lv_label_set_text(library.percent, value);
    }
    library.last = p;
}

static void loading_deleted(lv_event_t *e)
{
    if(lv_event_get_target(e) == library.loading_detail) {
        library.loading_detail = NULL;
        library.fill = NULL;
        library.percent = NULL;
    }
}

static void render_loading(void)
{
    struct crazypod_music_progress p = current_progress();
    bool bar = crazypod_music_has_total(p);
    lv_obj_t *parent = library.host.parent;
    lv_obj_t *symbol;
    lv_obj_t *title;
    lv_obj_t *detail;

    if(parent == NULL || library.host.prepare_loading_surface == NULL)
        return;
    library.host.prepare_loading_surface();
    library.fill = NULL;
    library.percent = NULL;
    symbol = crazypod_ui_widget_label(
        parent, phase_icon(p.phase), &lv_font_montserrat_24,
        has_failure() ? 0xFF766A : COLOR_CYAN, LV_OPA_COVER);
    lv_obj_set_width(symbol, 60);
    lv_obj_set_style_text_align(symbol, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(symbol, 130, bar ? 51 : 66);
    title = crazypod_ui_widget_label(
        parent, phase_title(p.phase), &lv_font_montserrat_12,
        COLOR_WHITE, LV_OPA_COVER);
    lv_obj_set_width(title, 300);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(title, 10, bar ? 90 : 108);
    detail = crazypod_ui_widget_label(
        parent, "", bar ? &lv_font_montserrat_16 :
            &lv_font_montserrat_10, COLOR_WHITE, 220);
    library.loading_detail = detail;
    lv_obj_add_event_cb(detail, loading_deleted, LV_EVENT_DELETE, NULL);
    if(bar) {
        crazypod_ui_widget_box(parent, PROGRESS_LEFT, 131,
            PROGRESS_WIDTH, 7, 4, COLOR_WHITE, 42);
        library.fill = crazypod_ui_widget_box(
            parent, PROGRESS_LEFT, 131, 0, 7, 4, COLOR_CYAN, LV_OPA_COVER);
        lv_obj_set_width(detail, PROGRESS_WIDTH - 52);
        lv_obj_set_pos(detail, PROGRESS_LEFT, 151);
        library.percent = crazypod_ui_widget_label(
            parent, "0%", &lv_font_montserrat_16, COLOR_CYAN, LV_OPA_COVER);
        lv_obj_set_width(library.percent, 54);
        lv_obj_set_style_text_align(library.percent, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(library.percent, PROGRESS_LEFT + PROGRESS_WIDTH - 54,
                       151);
    }
    else {
        lv_obj_set_width(detail, 292);
        lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(detail, 14, 142);
    }
    draw_progress(p);
}

/* Only the UI timer touches LVGL. No disk polling or logging. */
static void refresh_progress(void)
{
    if(!library.loading || has_failure())
        return;
    struct crazypod_music_progress p = current_progress();

    if(library.loading_detail == NULL) {
        if(library.host.route_visible && library.host.route_visible())
            render_loading();
        return;
    }
    if(p.phase != library.last.phase ||
       crazypod_music_has_total(p) != (library.fill != NULL))
        render_loading();
    else if(crazypod_music_progress_changed(library.last, p))
        draw_progress(p);
}


static void finish_loading(void)
{
    library.loading = false;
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
    if(crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_RUNNING ||
       library.scan_pending ||
       crazypod_music_is_scanning() ||
       library.artwork_preparing ||
       crazypod_music_scan_generation() !=
           library.scan_generation_seen) {
        library.loaded = false;
        library.loading = true;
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
    if(library.artwork_preparing) {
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
    refresh_progress();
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

#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "file.h"
#include "kernel.h"

#include "../../../crazypod_books.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_book_session.h"
#include "crazypod_books_workflow.h"

static struct crazypod_books_workflow_host workflow_host;
static bool metadata_ready;
static lv_obj_t *progress_fill;
static lv_obj_t *progress_label;
static lv_obj_t *percent_label;
static int progress_floor;
enum opening_stage {
    OPENING_IDLE = 0,
    OPENING_METADATA,
    OPENING_FIRST_PAGES,
};

static enum opening_stage opening_stage;

void crazypod_books_workflow_configure(
    const struct crazypod_books_workflow_host *host)
{
    memset(&workflow_host, 0, sizeof(workflow_host));
    if(host != NULL)
        workflow_host = *host;
}

void crazypod_books_workflow_reset_view(void)
{
    progress_fill = NULL;
    progress_label = NULL;
    percent_label = NULL;
}

void crazypod_books_workflow_invalidate_metadata(void)
{
    metadata_ready = false;
    opening_stage = OPENING_IDLE;
    crazypod_book_session_reset();
}

static void render_loading(
    const struct crazypod_book *book,
    const char *title, const char *detail)
{
    int theme = crazypod_books_theme();
    uint32_t page_color = workflow_host.page_colors[theme];

    progress_floor = 0;
    uint32_t ink_color = workflow_host.ink_colors[theme];
    lv_obj_t *label;
    lv_obj_t *track;

    /* A scene-transition snapshot overlay sits above the
     * product content. If its final present was refused,
     * it can cover this loading page indefinitely while
     * opening slices keep running underneath -- the panel
     * stays on the transition's first strip. Finish any
     * transition before rendering the loading page. */
    if(workflow_host.finish_transition != NULL)
        workflow_host.finish_transition();
    lv_obj_clean(workflow_host.parent);
    lv_obj_set_style_bg_color(
        workflow_host.parent, lv_color_hex(page_color), 0);
    lv_obj_set_style_bg_opa(
        workflow_host.parent, LV_OPA_COVER, 0);
    crazypod_ui_widget_box(
        workflow_host.parent, 0, 0, LCD_WIDTH, LCD_HEIGHT,
        0, page_color, LV_OPA_COVER);
    workflow_host.set_status_palette(ink_color, page_color);

    label = crazypod_ui_widget_label(
        workflow_host.parent,
        title != NULL ? title : CP_TR("Preparing Book"),
        &lv_font_montserrat_16, ink_color, LV_OPA_COVER);
    lv_obj_set_width(label, 280);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, 20, 57);

    label = crazypod_ui_widget_label(
        workflow_host.parent,
        book != NULL && book->title[0] != '\0'
            ? book->title : CP_TR("Reading local book data"),
        workflow_host.metadata_font, ink_color, 215);
    lv_obj_set_width(label, 260);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, 30, 88);

    /* Track at 32 opacity was nearly invisible on the light
     * themes, so the filled fraction had no visible whole. */
    track = crazypod_ui_widget_box(
        workflow_host.parent, 40, 126, 240, 7,
        LV_RADIUS_CIRCLE, ink_color, 72);
    progress_fill = crazypod_ui_widget_box(
        track, 0, 0, 2, 7,
        LV_RADIUS_CIRCLE, ink_color, LV_OPA_COVER);
    progress_label = crazypod_ui_widget_label(
        workflow_host.parent, CP_TR("Starting"),
        &lv_font_montserrat_10, ink_color, 230);
    lv_obj_set_width(progress_label, 220);
    lv_label_set_long_mode(
        progress_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(progress_label, 40, 145);
    percent_label = crazypod_ui_widget_label(
        workflow_host.parent, "0%",
        &lv_font_montserrat_10, ink_color, 230);
    lv_obj_set_width(percent_label, 42);
    lv_obj_set_style_text_align(
        percent_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(percent_label, 238, 145);
    /* Detail at 105 opacity was about 2.2:1 on light themes. */
    label = crazypod_ui_widget_label(
        workflow_host.parent, detail != NULL ? detail : "",
        &lv_font_montserrat_8, ink_color, 205);
    lv_obj_set_width(label, 280);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(label, 20, 181);
    workflow_host.status_foreground();
    lv_refr_now(NULL);
    /* The host present drains pending + deferred frames:
     * a synchronized band can own the first submit while
     * this full loading frame waits deferred, and one
     * plain present only pushed the band strip, freezing
     * the panel on "a little yellow" for the whole
     * synchronous preparation that followed. */
    workflow_host.present();
}

static void update_progress(
    int percent, const char *stage, void *context)
{
    char value[16];
    int width;

    (void)context;
    if(progress_fill == NULL ||
       progress_label == NULL || percent_label == NULL)
        return;
    if(percent < 0)
        percent = 0;
    if(percent > 100)
        percent = 100;
    /* Stages report on different scales (prepare maps
     * to 92, first pages start at 72); never go back. */
    if(percent < progress_floor)
        percent = progress_floor;
    progress_floor = percent;
    width = percent * 240 / 100;
    if(width < 2)
        width = 2;
    lv_obj_set_width(progress_fill, width);
    CP_LV_LABEL_SET_TEXT(
        progress_label, stage != NULL ? stage : CP_TR("Preparing"));
    snprintf(value, sizeof(value), CP_FMT("%d%%"), percent);
    CP_LV_LABEL_SET_TEXT(percent_label, value);
    lv_refr_now(NULL);
    workflow_host.present();
}

void crazypod_books_workflow_ensure_metadata(void)
{
    bool scan_needed = crazypod_books_scan_needed();

    if(metadata_ready && !scan_needed)
        return;
    if(!scan_needed) {
        metadata_ready = true;
        return;
    }
    /* First entry after boot: the persisted catalog load
     * was deferred off the boot path. It is one file
     * read, so complete it synchronously here and only
     * show the scanning page when it cannot be used. */
    if(crazypod_books_ensure_catalog()) {
        metadata_ready = true;
        return;
    }
    render_loading(
        NULL, CP_TR("Loading Library"),
        CP_TR("Scanning Books folder"));
    update_progress(12, CP_TR("Scanning Books folder"), NULL);
    crazypod_books_scan();
    metadata_ready = true;
    update_progress(100, CP_TR("Library ready"), NULL);
}

bool crazypod_books_workflow_apply_font_size(int value)
{
    const struct crazypod_book *book =
        crazypod_book_get(crazypod_book_session_index());
    bool needs_reflow =
        book != NULL && crazypod_book_session_has_text();

    if(value == crazypod_books_font_size()) {
        workflow_host.render_route(false);
        return true;
    }
    if(needs_reflow) {
        render_loading(
            book, CP_TR("Reflowing Text"),
            CP_TR("Keeping your current reading position"));
        update_progress(20, CP_TR("Applying text size"), NULL);
    }
    if(!crazypod_books_set_font_size(value)) {
        workflow_host.render_route(false);
        return false;
    }
    if(needs_reflow) {
        bool loaded;
        int index = crazypod_book_session_index();
        uint32_t offset = crazypod_book_session_offset();

        update_progress(62, CP_TR("Rebuilding current page"), NULL);
        crazypod_book_session_begin(index);
        loaded = crazypod_book_session_load(index, offset);
        update_progress(
            100, loaded ? CP_TR("Text ready")
                        : CP_TR("Could not reload page"), NULL);
        workflow_host.render_route(false);
        return loaded;
    }
    workflow_host.render_route(false);
    return true;
}

bool crazypod_books_workflow_prepare_book(int index)
{
    const struct crazypod_book *book = crazypod_book_get(index);
    bool ready;

    if(book == NULL)
        return false;
    if(book->format != CRAZYPOD_BOOK_EPUB ||
       crazypod_book_is_prepared(index))
        return crazypod_book_prepare(index);
    /* Chapter browsing needs the extracted chapter table;
     * prepare it behind the loading page instead of inside
     * list rendering, where it froze the previous frame. */
    render_loading(
        book, CP_TR("Preparing Book"),
        CP_TR("Preparing first pages"));
    ready = crazypod_book_prepare_with_progress(
        index, update_progress, NULL);
    update_progress(
        100, ready ? CP_TR("Book ready")
                   : CP_TR("Could not prepare book"), NULL);
    return ready;
}

/*
 * Asynchronous opening.
 *
 * Device evidence (cache timestamps): opening a
 * complete-series directory book took ~14 s of
 * synchronous work (cover copy, package parse, metadata
 * save, then chapter extraction batches ~2 s apart)
 * while the panel stayed on the loading page's first
 * strip. Even lazy extraction is far too much
 * synchronous HDD work for one UI-thread call.
 *
 * So begin_reader only renders the loading page (and
 * flushes it onto the panel) and returns. The runtime
 * tick then runs one slice at a time: package metadata,
 * then one chapter per tick toward the first pages,
 * updating progress between slices. The main loop keeps
 * presenting and handling input throughout, so the
 * loading page is visibly alive and the first screen
 * arrives in seconds instead of freezing.
 */
static int opening_index;
static uint32_t opening_offset;
static bool opening_ready;
static long opening_started_tick;
static long background_last_tick;
static long last_input_tick;
static bool input_seen;

/* Background chapter slices are paced half a second apart;
 * the main loop sleeps until the next slice is due. */
#define BACKGROUND_SLICE_INTERVAL_TICKS \
    ((HZ / 2) > 0 ? (HZ / 2) : 1)

/* After a page turn or list scroll the reader owns the
 * disk: background slices wait out this quiet period so
 * extraction never queues ahead of the next flip. */
#define BACKGROUND_INPUT_QUIET_TICKS \
    ((HZ * 3 / 2) > 0 ? (HZ * 3 / 2) : 1)

void crazypod_books_workflow_note_input(long now)
{
    last_input_tick = now;
    input_seen = true;
}

/* Opening diagnostics write one line per slice to the
 * mechanical disk; that is useful while debugging the
 * reader but pure overhead in production, so the log is
 * compiled out unless CRAZYPOD_BOOKS_DIAGNOSTICS is set
 * (build-hw.sh CRAZYPOD_BOOKS_DIAGNOSTICS=1). */
static void opening_log(const char *stage, long value)
{
#ifdef CRAZYPOD_BOOKS_DIAGNOSTICS
    char line[96];
    int fd;
    int length;

    if(workflow_host.now == NULL)
        return;
    fd = open("/.crazypod/books-open.log",
              O_WRONLY | O_CREAT | O_APPEND, 0666);
    if(fd < 0)
        return;
    length = snprintf(
        line, sizeof(line), "%ld %s %ld\n",
        workflow_host.now() - opening_started_tick,
        stage, value);
    if(length > 0)
        (void)write(fd, line, (size_t)length);
    close(fd);
#else
    (void)stage;
    (void)value;
#endif
}

static void opening_log_reset(void)
{
#ifdef CRAZYPOD_BOOKS_DIAGNOSTICS
    remove("/.crazypod/books-open.log");
#endif
}

static void opening_finish(void)
{
    const struct crazypod_book *book =
        crazypod_book_get(opening_index);
    uint32_t offset = opening_offset;
    bool loaded = false;

    opening_stage = OPENING_IDLE;
    if(book == NULL)
        return;
    if(book->content_size > 0 && offset >= book->content_size)
        offset = 0;
    crazypod_book_session_begin(opening_index);
    update_progress(
        94, opening_ready ? CP_TR("Loading first page")
                          : CP_TR("Preparing error details"),
        NULL);
    if(opening_ready)
        loaded = crazypod_book_session_load(
            opening_index, offset);
    opening_log("first-page", loaded ? 1 : 0);
    if(!loaded) {
        crazypod_book_session_set_error(
            book->format == CRAZYPOD_BOOK_EPUB
                ? CP_TR("This EPUB is damaged, encrypted, or unsupported.")
                : CP_TR("Unable to open this book."));
    }
    update_progress(
        100, loaded ? CP_TR("Opening reader")
                    : CP_TR("Showing book error"), NULL);
    background_last_tick =
        workflow_host.now != NULL ? workflow_host.now() : 0;
    opening_log("push-reader", opening_index);
    opening_log("reader-render-begin", opening_index);
    if(loaded && workflow_host.push_reader(opening_index))
        crazypod_book_set_progress(opening_index, offset);
    else if(!loaded)
        (void)workflow_host.push_reader(opening_index);
    /* The reader first frame must reach the panel now,
     * not queue behind a refused synchronized submit or
     * a scene-transition overlay waiting on the present
     * sequence. Drain pending + deferred frames. */
    workflow_host.present();
    opening_log("reader-presented", opening_index);
    opening_log("first-frame-done", opening_index);
}

bool crazypod_books_workflow_input_quiet(long now)
{
    return !input_seen ||
        now - last_input_tick >=
            BACKGROUND_INPUT_QUIET_TICKS;
}

int crazypod_books_workflow_input_quiet_wait_ticks(long now)
{
    long remaining;

    if(!input_seen)
        return 0;
    remaining = last_input_tick +
        BACKGROUND_INPUT_QUIET_TICKS - now;
    if(remaining <= 0)
        return 0;
    if(remaining > BACKGROUND_INPUT_QUIET_TICKS)
        remaining = BACKGROUND_INPUT_QUIET_TICKS;
    return (int)remaining;
}

bool crazypod_books_workflow_background_due(void)
{
    long now;

    if(workflow_host.now == NULL)
        return true;
    now = workflow_host.now();
    if(!crazypod_books_workflow_input_quiet(now))
        return false;
    /* One chapter slice can take a noticeable fraction
     * of a second on the mechanical disk. Pace slices
     * half a second apart so page turns and wheel input
     * always get the main loop back between slices;
     * reaching unprepared content still extracts that
     * chapter immediately on the priority path. */
    if(background_last_tick != 0 &&
       now - background_last_tick <
           BACKGROUND_SLICE_INTERVAL_TICKS)
        return false;
    background_last_tick = now;
    return true;
}

int crazypod_books_workflow_background_wait_ticks(long now)
{
    long remaining = 1;
    long quiet;

    if(background_last_tick != 0) {
        remaining = background_last_tick +
            BACKGROUND_SLICE_INTERVAL_TICKS - now;
        if(remaining < 1)
            remaining = 1;
        if(remaining > BACKGROUND_SLICE_INTERVAL_TICKS)
            remaining = BACKGROUND_SLICE_INTERVAL_TICKS;
    }
    if(input_seen) {
        quiet = last_input_tick +
            BACKGROUND_INPUT_QUIET_TICKS - now;
        if(quiet > remaining)
            remaining = quiet;
    }
    return (int)remaining;
}

bool crazypod_books_workflow_opening_pending(void)
{
    return opening_stage != OPENING_IDLE;
}

void crazypod_books_workflow_service_opening(void)
{
    uint32_t ready_bytes = 0;
    bool done = false;
    int percent;

    if(opening_stage == OPENING_METADATA) {
        opening_ready = crazypod_book_prepare_with_progress(
            opening_index, update_progress, NULL);
        opening_log("metadata", opening_ready ? 1 : 0);
        if(!opening_ready) {
            opening_finish();
            return;
        }
        opening_stage = OPENING_FIRST_PAGES;
        update_progress(
            72, CP_TR("Preparing first pages"), NULL);
        return;
    }
    if(opening_stage != OPENING_FIRST_PAGES)
        return;
    (void)crazypod_book_first_pages_step(
        opening_offset, &ready_bytes, &done);
    opening_log("chapter-slice", (long)ready_bytes);
    percent = 72 + (ready_bytes >= 2048
        ? 20 : (int)(ready_bytes * 20 / 2048));
    update_progress(
        percent, CP_TR("Preparing first pages"), NULL);
    if(done)
        opening_finish();
}

void crazypod_books_workflow_begin_reader(
    int index, uint32_t offset)
{
    const struct crazypod_book *book;
    bool loaded = false;

    if(opening_stage != OPENING_IDLE)
        return;
    book = crazypod_book_get(index);
    if(book == NULL)
        return;
    if(book->content_size > 0 &&
       offset >= book->content_size)
        offset = 0;
    if(crazypod_book_offset_ready(index, offset)) {
        /* Fast path: plain text, or the EPUB chapter
         * at the offset is already extracted. A
         * prepared book jumped to an unextracted
         * chapter used to extract ~20 KB of chapters
         * synchronously here, freezing the chapter
         * list with no loading page; that now takes
         * the sliced opening below, and prefetch plus
         * the background pass warm what follows. */
        bool ready;

        opening_started_tick =
            workflow_host.now != NULL ? workflow_host.now() : 0;
        opening_log_reset();
        opening_log("begin", index);
        ready = crazypod_book_prepare(index);

        book = crazypod_book_get(index);
        if(book == NULL)
            return;
        if(book->content_size > 0 &&
           offset >= book->content_size)
            offset = 0;
        crazypod_book_session_begin(index);
        if(ready)
            loaded = crazypod_book_session_load(index, offset);
        if(!loaded)
            crazypod_book_session_set_error(
                book->format == CRAZYPOD_BOOK_EPUB
                    ? CP_TR("This EPUB is damaged, encrypted, or unsupported.")
                    : CP_TR("Unable to open this book."));
        opening_log("reader-render-begin", index);
        if(workflow_host.push_reader(index) && loaded)
            crazypod_book_set_progress(index, offset);
        workflow_host.present();
        opening_log("reader-presented", index);
        opening_log("first-frame-done", index);
        return;
    }
    opening_index = index;
    opening_offset = offset;
    opening_ready = false;
    opening_started_tick =
        workflow_host.now != NULL ? workflow_host.now() : 0;
    opening_log_reset();
    opening_log("begin", index);
    render_loading(
        book, CP_TR("Preparing Book"),
        CP_TR("Preparing first pages"));
    opening_log("loading-presented", 0);
    update_progress(5, CP_TR("Checking book cache"), NULL);
    opening_stage = OPENING_METADATA;
}

#endif

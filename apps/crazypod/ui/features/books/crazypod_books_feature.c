#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include "kernel.h"
#include <stdio.h>
#include <string.h>

#include "../../../crazypod_book_image.h"
#include "../../../crazypod_books.h"
#include "../../../crazypod_epub.h"
#include "../../../crazypod_state.h"
#include "crazypod_book_session.h"
#include "crazypod_book_reader_input.h"
#include "crazypod_books_actions.h"
#include "crazypod_books_catalog_service.h"
#include "crazypod_books_screen.h"
#include "crazypod_books_text.h"
#include "crazypod_books_workflow.h"
#include "crazypod_books_feature.h"

static const uint32_t page_colors[] = {
    0xE8D5A4, 0xF8F8F4, 0xDDEFE3, 0x17181D
};

static const uint32_t ink_colors[] = {
    0x302A22, 0x252525, 0x24382D, 0xECECF1
};

static struct {
    bool toolbar_visible;
    long toolbar_hide_tick;
    long progress_flush_tick;
} reader_view;

#define READER_TOOLBAR_VISIBLE_TICKS (2 * HZ)
/* Checkpoint soon after a page turn so a crash or forced
 * restart loses at most a page or two; lock, screen-off,
 * leaving the reader, shutdown and USB flush immediately.
 * Reading progress is never deferred for power saving:
 * a due checkpoint writes at once even if the disk is
 * asleep. Only rebuildable writes (catalog, state) may
 * piggyback a later natural wake. */
#define READER_PROGRESS_FLUSH_TICKS (2 * HZ)
/* Scroll must settle this long before the selected book
 * is probed; probing inside row/preview rendering used
 * to unzip and copy on the UI thread mid-scroll. */
#define PROBE_SETTLE_TICKS ((HZ * 2 / 5) > 0 ? (HZ * 2 / 5) : 1)

/* Reader illustration decode settles briefly after
 * the last input, so fast page flipping only ever
 * draws the placeholder box and never queues a decode
 * per page; the next page's image waits for the
 * longer input-quiet period the workflow defines.
 * The previous page's image is not pre-decoded: it
 * reloads on demand if the reader turns back. */
#define IMAGE_CURRENT_SETTLE_TICKS \
    ((HZ / 8) > 0 ? (HZ / 8) : 1)
static void reader_image_retain(void);
static long image_input_tick;
static bool image_input_seen;

static int probe_pending_index = -1;
static int probe_seen_index = -1;
static long probe_due_tick;

void crazypod_books_feature_request_probe(int index)
{
    const struct crazypod_book *book =
        crazypod_book_get(index);

    if(book == NULL || book->details_loaded ||
       book->probe_failed ||
       book->format != CRAZYPOD_BOOK_EPUB)
        return;
    /* Cheap store only; the disk work happens in
     * service_background once scrolling settles. */
    probe_pending_index = index;
}

int crazypod_books_feature_item_count(
    const struct route_state *state)
{
    switch(state->route) {
    case BOOKS_ROUTE_MENU:
        return crazypod_books_has_continue() ? 6 : 5;
    case BOOKS_ROUTE_RECENTS:
        return crazypod_books_recent_count();
    case BOOKS_ROUTE_LIBRARY:
        return crazypod_books_count();
    case BOOKS_ROUTE_FAVORITES:
        return crazypod_books_favorite_count();
    case BOOKS_ROUTE_READER:
    case BOOKS_ROUTE_STATS:
    case BOOKS_ROUTE_INFO:
    case BOOKS_ROUTE_DELETE_CONFIRM:
        return 1;
    case BOOKS_ROUTE_ACTIONS:
        return 6;
    case BOOKS_ROUTE_CHAPTERS:
        return crazypod_book_chapter_count(state->group);
    case BOOKS_ROUTE_BOOKMARKS: {
        const struct crazypod_book *book =
            crazypod_book_get(state->group);

        return book != NULL ? book->bookmark_count : 0;
    }
    case BOOKS_ROUTE_READING_SETTINGS:
        return 2;
    default:
        return 0;
    }
}

const char *crazypod_books_feature_title(
    const struct route_state *state)
{
    switch(state->route) {
    case BOOKS_ROUTE_MENU:
        return CP_TR("BOOKS");
    case BOOKS_ROUTE_RECENTS:
        return CP_TR("RECENTS");
    case BOOKS_ROUTE_LIBRARY:
        return CP_TR("BOOKS");
    case BOOKS_ROUTE_FAVORITES:
        return CP_TR("FAVORITES");
    case BOOKS_ROUTE_READER: {
        const struct crazypod_book *book =
            crazypod_book_get(state->group);

        return book != NULL ? book->title : CP_TR("BOOK");
    }
    case BOOKS_ROUTE_ACTIONS:
        return CP_TR("BOOK ACTIONS");
    case BOOKS_ROUTE_CHAPTERS:
        return CP_TR("CHAPTERS");
    case BOOKS_ROUTE_BOOKMARKS:
        return CP_TR("BOOKMARKS");
    case BOOKS_ROUTE_DELETE_CONFIRM: {
        static char delete_title[128];
        const struct crazypod_book *book =
            crazypod_book_get(state->group);

        snprintf(delete_title, sizeof(delete_title),
                 "%s: %s", CP_TR("DELETE"),
                 book != NULL ? book->title : CP_TR("BOOK"));
        return delete_title;
    }
    case BOOKS_ROUTE_STATS:
        return CP_TR("READING STATS");
    case BOOKS_ROUTE_READING_SETTINGS:
        return CP_TR("READING");
    case BOOKS_ROUTE_INFO:
        return CP_TR("BOOK INFO");
    default:
        return "";
    }
}

static int book_index(
    const struct route_state *state, int position)
{
    if(state->route == BOOKS_ROUTE_LIBRARY)
        return position;
    if(state->route == BOOKS_ROUTE_RECENTS)
        return crazypod_books_recent_at(position);
    if(state->route == BOOKS_ROUTE_FAVORITES)
        return crazypod_books_favorite_at(position);
    return state->group;
}

static char books_detail_buffer[112];

/* Copy a title/author prefix without splitting a
 * UTF-8 sequence, so the reading-position part of
 * the subtitle always survives in the buffer. */
static void copy_detail_prefix(char *dst, size_t capacity,
                               const char *src)
{
    size_t length = strlen(src);
    size_t cut = length < capacity - 1
        ? length : capacity - 1;

    while(cut > 0 && cut < length &&
          ((unsigned char)src[cut] & 0xC0u) == 0x80u)
        --cut;
    memcpy(dst, src, cut);
    dst[cut] = '\0';
}

/* Subtitle for one book: optional prefix (author in
 * the library, title on Continue), then where the
 * reader left off. The chapter number comes from
 * the stored offset alone; plain text has no
 * chapters, so it shows the percent. A book never
 * opened says so instead of showing 0%. */
static void format_book_detail(const char *prefix,
                               const struct crazypod_book *book,
                               int book_position)
{
    char position[64];
    char head[40];
    int percent = crazypod_book_progress_percent(
        book_position, book->progress);

    if(book->progress == 0)
        snprintf(position, sizeof(position), "%s",
                 CP_FMT("Not started yet"));
    else if(book->format == CRAZYPOD_BOOK_EPUB &&
            percent > 0)
        snprintf(position, sizeof(position),
                 CP_FMT("Last read chapter %u · %d%%"),
                 crazypod_books_text_chapter_number(
                     book->progress,
                     CRAZYPOD_EPUB_CHAPTER_STRIDE),
                 percent);
    else if(book->format == CRAZYPOD_BOOK_EPUB)
        /* Percent is unknown until the book has
         * been prepared once; chapter alone beats
         * a contradictory 0%. */
        snprintf(position, sizeof(position),
                 CP_FMT("Last read chapter %u"),
                 crazypod_books_text_chapter_number(
                     book->progress,
                     CRAZYPOD_EPUB_CHAPTER_STRIDE));
    else
        snprintf(position, sizeof(position),
                 CP_FMT("Last read %d%%"), percent);
    if(prefix == NULL || prefix[0] == '\0') {
        snprintf(books_detail_buffer,
                 sizeof(books_detail_buffer),
                 "%s", position);
        return;
    }
    copy_detail_prefix(head, sizeof(head), prefix);
    snprintf(books_detail_buffer,
             sizeof(books_detail_buffer),
             "%s · %s", head, position);
}

bool crazypod_books_feature_item_detail(
    const struct route_state *state, int index,
    const char **detail)
{
    const struct crazypod_book *book;

    switch(state->route) {
    case BOOKS_ROUTE_MENU: {
        bool can_continue = crazypod_books_has_continue();

        *detail = NULL;
        if(can_continue && index == 0) {
            int position = crazypod_books_recent_at(0);

            book = crazypod_book_get(position);
            if(book == NULL || book->title[0] == '\0')
                return true;
            format_book_detail(book->title, book, position);
            *detail = books_detail_buffer;
            return true;
        }
        {
            int logical = index - (can_continue ? 1 : 0);

            *detail = logical == 0
                ? (crazypod_books_recent_count() > 0
                    ? CP_TR("Latest reading activity")
                    : CP_TR("No recent reading"))
                : logical == 1
                ? (crazypod_books_count() > 0
                    ? CP_TR("Browse the local library")
                    : CP_TR("Add EPUB, TXT or Markdown "
                            "files to /Books."))
                : logical == 2
                ? (crazypod_books_favorite_count() > 0
                    ? CP_TR("Your favorite books")
                    : CP_TR("No favorites yet"))
                : logical == 3
                ? CP_TR("Library and progress totals")
                : logical == 4
                ? CP_TR("Font, size and page theme")
                : NULL;
        }
        return true;
    }
    case BOOKS_ROUTE_RECENTS:
    case BOOKS_ROUTE_LIBRARY:
    case BOOKS_ROUTE_FAVORITES: {
        int resolved_index = book_index(state, index);

        *detail = NULL;
        book = crazypod_book_get(resolved_index);
        if(book == NULL)
            return true;
        format_book_detail(book->author, book,
                           resolved_index);
        *detail = books_detail_buffer;
        return true;
    }
    case BOOKS_ROUTE_BOOKMARKS: {
        book = crazypod_book_get(state->group);
        *detail = NULL;
        if(book == NULL || index < 0 ||
           index >= book->bookmark_count)
            return true;
        {
            char chapter[64];
            uint32_t chapter_offset;
            uint32_t offset = book->bookmarks[index];
            int percent = crazypod_book_progress_percent(
                state->group, offset);

            if(book->format == CRAZYPOD_BOOK_EPUB &&
               crazypod_book_chapter_get(
                   state->group,
                   (int)(offset /
                         CRAZYPOD_EPUB_CHAPTER_STRIDE),
                   chapter, sizeof(chapter),
                   &chapter_offset) &&
               chapter[0] != '\0')
                snprintf(books_detail_buffer,
                         sizeof(books_detail_buffer),
                         "%s · %d%%", chapter, percent);
            else
                snprintf(books_detail_buffer,
                         sizeof(books_detail_buffer),
                         "%d%%", percent);
        }
        *detail = books_detail_buffer;
        return true;
    }
    default:
        *detail = NULL;
        return true;
    }
}

bool crazypod_books_feature_item_title(
    const struct route_state *state, int index,
    const char **title)
{
    switch(state->route) {
    case BOOKS_ROUTE_MENU: {
        static const char *const titles[] = {
            CP_TR("Recents"), CP_TR("Books"), CP_TR("Favorites"), CP_TR("Stats"), CP_TR("Reading")
        };
        bool can_continue = crazypod_books_has_continue();
        int logical;

        if(can_continue && index == 0)
            *title = CP_TR("Continue Reading");
        else {
            logical = index - (can_continue ? 1 : 0);
            *title = logical >= 0 && logical < 5
                ? titles[logical] : "";
        }
        return true;
    }
    case BOOKS_ROUTE_RECENTS:
    case BOOKS_ROUTE_LIBRARY:
    case BOOKS_ROUTE_FAVORITES: {
        int resolved_index = book_index(state, index);
        const struct crazypod_book *book =
            crazypod_book_get(resolved_index);

        if(index == state->selected)
            crazypod_books_feature_request_probe(
                resolved_index);

        *title = book != NULL ? book->title : "";
        return true;
    }
    case BOOKS_ROUTE_ACTIONS: {
        const struct crazypod_book *book =
            crazypod_book_get(state->group);

        *title = index == 0 ? CP_TR("Read") :
            index == 1 ? CP_TR("Bookmarks") :
            index == 2 ? CP_TR("Chapters") :
            index == 3
                ? (book != NULL && book->favorite
                    ? CP_TR("Remove Favorite") : CP_TR("Favorite")) :
            index == 4 ? CP_TR("Info") :
            index == 5 ? CP_TR("Delete") : "";
        return true;
    }
    case BOOKS_ROUTE_CHAPTERS: {
        static char chapter_title[96];
        uint32_t offset;

        *title = crazypod_book_chapter_get(
            state->group, index, chapter_title,
            sizeof(chapter_title), &offset)
                ? chapter_title : "";
        return true;
    }
    case BOOKS_ROUTE_BOOKMARKS: {
        static char bookmark_title[64];

        snprintf(bookmark_title, sizeof(bookmark_title),
                 "%s %d", CP_FMT("Saved Page"), index + 1);
        *title = bookmark_title;
        return true;
    }
    case BOOKS_ROUTE_DELETE_CONFIRM:
        *title = CP_TR("Hold Center to Delete");
        return true;
    case BOOKS_ROUTE_READING_SETTINGS:
        if(index == 0) {
            static const char *const sizes[] = {
                CP_TR("Text Size: Small"), CP_TR("Text Size: Medium"),
                CP_TR("Text Size: Large")
            };

            *title = sizes[crazypod_books_font_size()];
        }
        else if(index == 1) {
            static const char *const themes[] = {
                CP_TR("Page: Parchment"), CP_TR("Page: Light"),
                CP_TR("Page: Mint"), CP_TR("Page: Dark")
            };

            *title = themes[crazypod_books_theme()];
        }
        else
            *title = "";
        return true;
    case BOOKS_ROUTE_STATS:
        *title = CP_TR("Library Summary");
        return true;
    case BOOKS_ROUTE_INFO:
        *title = CP_TR("Book Details");
        return true;
    case BOOKS_ROUTE_READER:
        *title = CP_TR("Reader");
        return true;
    default:
        return false;
    }
}

enum crazypod_menu_icon crazypod_books_feature_item_icon(
    const struct route_state *state, int index)
{
    static const enum crazypod_menu_icon root_icons[] = {
        CRAZYPOD_MENU_ICON_RECENTS,
        CRAZYPOD_MENU_ICON_BOOK,
        CRAZYPOD_MENU_ICON_FAVORITE,
        CRAZYPOD_MENU_ICON_STATS,
        CRAZYPOD_MENU_ICON_READING,
    };
    int logical;

    if(index < 0)
        return CRAZYPOD_MENU_ICON_NONE;
    switch(state->route) {
    case BOOKS_ROUTE_MENU:
        if(crazypod_books_has_continue() && index == 0)
            return CRAZYPOD_MENU_ICON_READING;
        logical = index - (crazypod_books_has_continue() ? 1 : 0);
        return logical >= 0 &&
            logical < (int)(sizeof(root_icons) / sizeof(root_icons[0]))
                ? root_icons[logical] : CRAZYPOD_MENU_ICON_NONE;
    case BOOKS_ROUTE_RECENTS:
    case BOOKS_ROUTE_LIBRARY:
        return CRAZYPOD_MENU_ICON_BOOK;
    case BOOKS_ROUTE_FAVORITES:
        return CRAZYPOD_MENU_ICON_FAVORITE;
    case BOOKS_ROUTE_ACTIONS:
        return index == 0 ? CRAZYPOD_MENU_ICON_READING :
            index == 1 ? CRAZYPOD_MENU_ICON_BOOKMARK :
            index == 2 ? CRAZYPOD_MENU_ICON_CHAPTERS :
            index == 3 ? CRAZYPOD_MENU_ICON_FAVORITE :
            index == 4 ? CRAZYPOD_MENU_ICON_DETAILS :
            index == 5 ? CRAZYPOD_MENU_ICON_TRASH :
            CRAZYPOD_MENU_ICON_NONE;
    case BOOKS_ROUTE_CHAPTERS:
        return CRAZYPOD_MENU_ICON_CHAPTERS;
    case BOOKS_ROUTE_BOOKMARKS:
        return CRAZYPOD_MENU_ICON_BOOKMARK;
    case BOOKS_ROUTE_READING_SETTINGS:
        return index == 0 ? CRAZYPOD_MENU_ICON_TEXT_SIZE :
            index == 1 ? CRAZYPOD_MENU_ICON_PAGE_THEME :
            CRAZYPOD_MENU_ICON_NONE;
    case BOOKS_ROUTE_DELETE_CONFIRM:
        return CRAZYPOD_MENU_ICON_TRASH;
    case BOOKS_ROUTE_STATS:
        return CRAZYPOD_MENU_ICON_STATS;
    case BOOKS_ROUTE_INFO:
        return CRAZYPOD_MENU_ICON_DETAILS;
    case BOOKS_ROUTE_READER:
        return CRAZYPOD_MENU_ICON_READING;
    default:
        return CRAZYPOD_MENU_ICON_NONE;
    }
}

bool crazypod_books_feature_item_is_current(
    const struct route_state *state, int index)
{
    const struct crazypod_book *book;

    if(state == NULL || index < 0)
        return false;
    /* Continue Reading stays pinned at the top of
     * the Books menu; the current marker gives it
     * the extra weight over the plain menu rows. */
    if(state->route == BOOKS_ROUTE_MENU)
        return index == 0 && crazypod_books_has_continue();
    if(state->route != BOOKS_ROUTE_CHAPTERS)
        return false;
    book = crazypod_book_get(state->group);
    if(book == NULL || book->format != CRAZYPOD_BOOK_EPUB)
        return false;
    return index == (int)(book->progress /
                          CRAZYPOD_EPUB_CHAPTER_STRIDE);
}

bool crazypod_books_feature_activate(
    const struct route_state *state,
    const struct crazypod_books_activation_host *host)
{
    const struct crazypod_books_action action =
        crazypod_books_actions_activate(state);

    if(action.kind == CRAZYPOD_BOOKS_ACTION_UNHANDLED)
        return false;
    switch(action.kind) {
    case CRAZYPOD_BOOKS_ACTION_RENDER:
        host->render(false);
        break;
    case CRAZYPOD_BOOKS_ACTION_FAILED:
        host->operation_failed();
        break;
    case CRAZYPOD_BOOKS_ACTION_PUSH:
        if(action.route == BOOKS_ROUTE_CHAPTERS)
            crazypod_books_workflow_prepare_book(action.group);
        host->push(action.route, action.group);
        break;
    case CRAZYPOD_BOOKS_ACTION_POP:
        host->pop();
        break;
    case CRAZYPOD_BOOKS_ACTION_BEGIN_READER:
        crazypod_books_workflow_begin_reader(
            action.book_index, action.offset);
        break;
    case CRAZYPOD_BOOKS_ACTION_SHOW_FONT_SIZE:
        host->show_font_size(crazypod_books_font_size());
        break;
    case CRAZYPOD_BOOKS_ACTION_SHOW_THEME:
        host->show_theme(crazypod_books_theme());
        break;
    case CRAZYPOD_BOOKS_ACTION_NONE:
    case CRAZYPOD_BOOKS_ACTION_UNHANDLED:
    default:
        break;
    }
    return true;
}

bool crazypod_books_feature_render(
    const struct route_state *state, lv_obj_t *parent)
{
    if(state->route == BOOKS_ROUTE_READER) {
        int theme = crazypod_books_theme();
        const struct crazypod_book_page_image *image =
            crazypod_book_session_image();

        /* Cache-only: a miss draws the placeholder box
         * and the background service decodes the image
         * and re-renders, like covers. */
        reader_image_retain();
        crazypod_books_screen_render_reader(
            parent, state->group,
            crazypod_book_session_offset(),
            crazypod_book_session_text(), image,
            image != NULL && image->present
                ? crazypod_book_image_get(
                      state->group, image->offset)
                : NULL,
            image != NULL && image->present &&
                crazypod_book_image_failed(
                    state->group, image->offset),
            page_colors[theme], ink_colors[theme],
            reader_view.toolbar_visible);
        return true;
    }
    if(state->route == BOOKS_ROUTE_STATS) {
        crazypod_books_screen_render_stats(parent);
        return true;
    }
    if(state->route != BOOKS_ROUTE_INFO)
        return false;
    crazypod_books_feature_request_probe(state->group);
    crazypod_books_screen_render_info(parent, state->group);
    return true;
}

void crazypod_books_feature_enter_reader(long now)
{
    reader_view.toolbar_visible = true;
    reader_view.toolbar_hide_tick =
        now + READER_TOOLBAR_VISIBLE_TICKS;
}

int crazypod_books_feature_reader_wait_ticks(
    const struct route_state *state, long now, int maximum)
{
    long remaining;

    if(state == NULL || state->route != BOOKS_ROUTE_READER)
        return maximum;
    if(reader_view.toolbar_visible &&
       reader_view.toolbar_hide_tick != 0) {
        remaining = reader_view.toolbar_hide_tick - now;
        if(remaining <= 0)
            return 1;
        if(remaining < maximum)
            maximum = (int)remaining;
    }
    if(reader_view.progress_flush_tick != 0) {
        remaining = reader_view.progress_flush_tick - now;
        if(remaining <= 0)
            return 1;
        if(remaining < maximum)
            maximum = (int)remaining;
    }
    return maximum;
}

bool crazypod_books_feature_service_reader(
    const struct route_state *state, long now)
{
    if(state == NULL || state->route != BOOKS_ROUTE_READER)
        return false;
    /* Page turns only mark progress dirty; checkpoint it
     * here (rotation without fsync) instead of syncing on
     * every page. Lock/shutdown/exit flush durably. */
    if(!crazypod_books_progress_dirty())
        reader_view.progress_flush_tick = 0;
    else if(reader_view.progress_flush_tick == 0)
        reader_view.progress_flush_tick =
            now + READER_PROGRESS_FLUSH_TICKS;
    else if(!TIME_BEFORE(now, reader_view.progress_flush_tick)) {
        (void)crazypod_books_checkpoint_progress();
        reader_view.progress_flush_tick =
            crazypod_books_progress_dirty()
                ? now + READER_PROGRESS_FLUSH_TICKS : 0;
    }
    if(!reader_view.toolbar_visible ||
       reader_view.toolbar_hide_tick == 0 ||
       TIME_BEFORE(now, reader_view.toolbar_hide_tick))
        return false;
    reader_view.toolbar_visible = false;
    reader_view.toolbar_hide_tick = 0;
    return true;
}

/* Pin the current/next page images in the two-slot
 * cache. Cheap stores only; safe in render and in
 * the background service. */
static void reader_image_retain(void)
{
    const struct crazypod_book_page_image *images[2];
    uint32_t offsets[2];
    int count = 0;
    int i;

    images[0] = crazypod_book_session_image();
    images[1] = crazypod_book_session_next_image();
    for(i = 0; i < 2; ++i) {
        if(images[i] != NULL && images[i]->present)
            offsets[count++] = images[i]->offset;
    }
    crazypod_book_image_retain(
        crazypod_book_session_index(), offsets, count);
}

static bool reader_image_needs_load(
    const struct crazypod_book_page_image *image)
{
    /* The image list belongs to the prepared book.
     * After leaving the reader and preparing another
     * book (its chapter list), the session image
     * cannot decode against that book's sidecar:
     * report no work instead of pending forever,
     * waking the main loop every tick to retry a
     * validation that cannot pass. Reopening the
     * reader prepares its book again. */
    return image != NULL && image->present &&
        crazypod_book_is_prepared(
            crazypod_book_session_index()) &&
        crazypod_book_image_needs_load(
            crazypod_book_session_index(), image->offset);
}

static bool reader_image_pending(void)
{
    return reader_image_needs_load(
               crazypod_book_session_image()) ||
        reader_image_needs_load(
            crazypod_book_session_next_image());
}

/* One illustration decode slice. The current page
 * loads after the short settle and asks for a
 * re-render; the next page loads only once input is
 * quiet and never re-renders. True when the slice is
 * spent (including waiting out the settle, so lower
 * priorities do not queue disk work ahead of it). */
static bool reader_image_service(long now, bool *rerender)
{
    const struct crazypod_book_page_image *current =
        crazypod_book_session_image();
    const struct crazypod_book_page_image *next;
    int index = crazypod_book_session_index();

    *rerender = false;
    if(index < 0)
        return false;
    reader_image_retain();
    if(reader_image_needs_load(current)) {
        if(image_input_seen &&
           now - image_input_tick <
               IMAGE_CURRENT_SETTLE_TICKS)
            return true;
        *rerender = crazypod_book_image_load(index, current);
        reader_image_retain();
        return true;
    }
    if(!crazypod_books_workflow_input_quiet(now))
        return false;
    next = crazypod_book_session_next_image();
    if(!reader_image_needs_load(next))
        return false;
    (void)crazypod_book_image_load(index, next);
    reader_image_retain();
    return true;
}

bool crazypod_books_feature_service_background(long now)
{
    bool probe_settling = false;

    if(crazypod_books_workflow_opening_pending()) {
        crazypod_books_workflow_service_opening();
        return false;
    }
    /* Priority: probe, illustration decode, page-prefetch
     * batch, catalog flush, chapter extraction. Merely
     * due rebuildable writes (catalog, state) piggyback
     * the prefetch batch's wake below instead of waking
     * the disk on their own timers; reading progress
     * checkpoints on its own 2 s timer regardless. */
    if(probe_pending_index >= 0) {
        const struct crazypod_book *book =
            crazypod_book_get(probe_pending_index);

        if(book == NULL || book->details_loaded ||
           book->probe_failed) {
            probe_pending_index = -1;
            probe_seen_index = -1;
        }
        else {
            if(probe_seen_index != probe_pending_index) {
                probe_seen_index = probe_pending_index;
                probe_due_tick = now + PROBE_SETTLE_TICKS;
            }
            if(TIME_BEFORE(now, probe_due_tick))
                probe_settling = true;
            else {
                /* Re-render with the probed title and
                 * author; lower priorities wait a tick. */
                (void)crazypod_book_probe(
                    probe_pending_index);
                probe_pending_index = -1;
                probe_seen_index = -1;
                return true;
            }
        }
    }
    if(probe_settling)
        return false;
    {
        bool rerender = false;

        if(reader_image_service(now, &rerender))
            return rerender;
    }
    if(crazypod_book_session_prefetch_pending() &&
       crazypod_books_workflow_input_quiet(now)) {
        /* Fill the whole queue in this wake: each page is
         * one small sequential read, and splitting the
         * batch across ticks risks the disk sleeping
         * between slices. The tick budget only bites when
         * pages cross into unextracted chapters, where one
         * read can extract a whole chapter; the refill
         * then continues next tick, disk still spinning.
         * Check the budget before each prefetch so an
         * exhausted budget never starts another read,
         * possibly a whole chapter extraction.
         * Then carry every due write on the same wake. */
        long batch_start = current_tick;

        while(current_tick - batch_start < HZ / 2 &&
              crazypod_book_session_prefetch_next()) {
        }
        (void)crazypod_books_catalog_service_flush(now);
        if(crazypod_books_progress_dirty()) {
            (void)crazypod_books_checkpoint_progress();
            reader_view.progress_flush_tick = 0;
        }
        crazypod_state_save(false);
        return false;
    }
    if(crazypod_books_catalog_service_flush(now))
        return false;
    if(crazypod_books_background_pending() &&
       crazypod_books_workflow_background_due())
        (void)crazypod_books_background_step();
    return false;
}

bool crazypod_books_feature_opening_pending(void)
{
    return crazypod_books_workflow_opening_pending();
}

bool crazypod_books_feature_background_pending(void)
{
    return crazypod_books_workflow_opening_pending() ||
        probe_pending_index >= 0 ||
        crazypod_books_catalog_service_pending() ||
        crazypod_books_background_pending() ||
        reader_image_pending() ||
        crazypod_book_session_prefetch_pending();
}

int crazypod_books_feature_background_wait_ticks(
    long now, int opening_wait_ticks)
{
    int wait;

    if(crazypod_books_workflow_opening_pending())
        return opening_wait_ticks;
    /* Only chapter extraction is paced by the workflow
     * slice interval. Seeding the wait with it pinned
     * the main loop to a one-tick spin (100 wakes/s)
     * whenever a slower deadline was the only pending
     * work: a catalog flush coalescing for seconds, a
     * probe settling, or an illustration settle. Each
     * pending kind below contributes its own deadline;
     * the caller takes the minimum with its other waits,
     * so an untouched sentinel never lengthens sleep. */
    wait = 60 * HZ;
    if(crazypod_books_background_pending()) {
        int extraction_wait =
            crazypod_books_workflow_background_wait_ticks(now);

        if(extraction_wait < wait)
            wait = extraction_wait;
    }
    if(crazypod_book_session_prefetch_pending() ||
       (reader_image_pending() &&
        !reader_image_needs_load(
            crazypod_book_session_image()))) {
        /* Next-page prefetch and the next page's
         * illustration run once input is quiet. */
        int quiet_wait =
            crazypod_books_workflow_input_quiet_wait_ticks(now);

        if(quiet_wait < 1)
            quiet_wait = 1;
        if(quiet_wait < wait)
            wait = quiet_wait;
    }
    if(crazypod_books_catalog_service_pending()) {
        int catalog_wait =
            crazypod_books_catalog_service_wait_ticks(now);

        if(catalog_wait < wait)
            wait = catalog_wait;
    }
    if(reader_image_needs_load(
           crazypod_book_session_image())) {
        long remaining = image_input_seen
            ? image_input_tick +
                  IMAGE_CURRENT_SETTLE_TICKS - now
            : 1;

        if(remaining < 1)
            remaining = 1;
        if(remaining < wait)
            wait = (int)remaining;
    }
    if(probe_pending_index >= 0) {
        long remaining = probe_seen_index ==
                probe_pending_index
            ? probe_due_tick - now : 1;

        if(remaining < 1)
            remaining = 1;
        if(remaining < wait)
            wait = (int)remaining;
    }
    return wait;
}

void crazypod_books_feature_note_input(long now)
{
    image_input_tick = now;
    image_input_seen = true;
    crazypod_books_workflow_note_input(now);
    crazypod_books_catalog_service_note_input(now);
}

void crazypod_books_feature_flush_progress(void)
{
    reader_view.progress_flush_tick = 0;
    (void)crazypod_books_flush_progress();
}

const uint32_t *crazypod_books_feature_page_colors(void)
{
    return page_colors;
}

const uint32_t *crazypod_books_feature_ink_colors(void)
{
    return ink_colors;
}

void crazypod_books_feature_reset_view(void)
{
    crazypod_books_workflow_reset_view();
    crazypod_books_screen_reset_reader();
}

bool crazypod_books_feature_surface_attached(lv_obj_t *parent)
{
    return crazypod_books_screen_reader_attached(parent);
}

static struct crazypod_feature_input_context book_input_context;

static void refresh_reader(void)
{
    book_input_context.render(false);
}

static bool turn_reader_page(int direction)
{
    bool turned = crazypod_book_session_turn(direction);

    if(turned) {
        /* Page turns do not resurrect the toolbar. */
        reader_view.toolbar_visible = false;
        reader_view.toolbar_hide_tick = 0;
    }
    return turned;
}

static bool turn_reader_pages(int direction, int count)
{
    bool turned =
        crazypod_book_session_turn_pages(direction, count);

    if(turned) {
        reader_view.toolbar_visible = false;
        reader_view.toolbar_hide_tick = 0;
    }
    return turned;
}

static void toggle_bookmark(void)
{
    bool bookmarked =
        crazypod_books_feature_reader_page_bookmarked();
    bool saved =
        crazypod_books_feature_toggle_reader_bookmark();
    /* A failed add on a page that is not bookmarked
     * while the list is at the cap is the full case,
     * not a save failure: say so with the count. */
    bool full = !saved && !bookmarked &&
        crazypod_books_feature_reader_bookmark_count() >=
            CRAZYPOD_BOOK_BOOKMARKS_MAX;
    static char full_label[64];

    if(full)
        snprintf(full_label, sizeof(full_label),
                 "%s %d/%d", CP_FMT("Bookmarks"),
                 CRAZYPOD_BOOK_BOOKMARKS_MAX,
                 CRAZYPOD_BOOK_BOOKMARKS_MAX);
    book_input_context.render(false);
    if(book_input_context.notify != NULL)
        book_input_context.notify(
            saved ? (bookmarked
                         ? CP_TR("Bookmark removed")
                         : CP_TR("Bookmark saved"))
                  : full ? full_label
                  : CP_TR("Failed"),
            saved);
}

static void show_reader_actions(void)
{
    crazypod_books_feature_enter_reader(book_input_context.now);
    book_input_context.render(false);
    book_input_context.activate();
}

bool crazypod_books_feature_reader_page_bookmarked(void)
{
    return crazypod_book_has_bookmark(
        crazypod_book_session_index(),
        crazypod_book_session_offset());
}

int crazypod_books_feature_reader_bookmark_count(void)
{
    const struct crazypod_book *book =
        crazypod_book_get(crazypod_book_session_index());

    return book != NULL ? book->bookmark_count : 0;
}

bool crazypod_books_feature_toggle_reader_bookmark(void)
{
    return crazypod_book_toggle_bookmark(
        crazypod_book_session_index(),
        crazypod_book_session_offset());
}

bool crazypod_books_feature_handle_input(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    const struct crazypod_feature_input_context *context)
{
    const struct crazypod_book_reader_input_actions actions = {
        .turn_page = turn_reader_page,
        .turn_pages = turn_reader_pages,
        .refresh = refresh_reader,
        .show_actions = show_reader_actions,
        .toggle_bookmark = toggle_bookmark,
        .leave = context->pop,
    };

    if(state->route != BOOKS_ROUTE_READER)
        return false;
    book_input_context = *context;
    crazypod_book_reader_input_handle(event, &actions);
    return true;
}

void crazypod_books_feature_configure_runtime(
    const struct crazypod_books_runtime_host *host)
{
    const struct crazypod_books_workflow_host internal = {
        .parent = host->parent,
        .metadata_font = host->metadata_font,
        .page_colors = host->page_colors,
        .ink_colors = host->ink_colors,
        .set_status_palette = host->set_status_palette,
        .status_foreground = host->status_foreground,
        .present = host->present,
        .finish_transition = host->finish_transition,
        .render_route = host->render_route,
        .push_reader = host->push_reader,
        .now = host->now,
    };

    crazypod_books_workflow_configure(&internal);
}

void crazypod_books_feature_ensure_metadata(void)
{
    crazypod_books_workflow_ensure_metadata();
}

void crazypod_books_feature_invalidate_metadata(void)
{
    crazypod_books_workflow_invalidate_metadata();
}

bool crazypod_books_feature_apply_font_size(int value)
{
    return crazypod_books_workflow_apply_font_size(value);
}

void crazypod_books_feature_begin_reader(
    int index, uint32_t offset)
{
    crazypod_books_workflow_begin_reader(index, offset);
}

void crazypod_books_feature_turn_page(int direction)
{
    crazypod_book_session_turn(direction);
}

struct crazypod_books_confirmation_result
crazypod_books_feature_confirm(
    const struct route_state *state)
{
    struct crazypod_books_confirmation_result result = { 0 };

    if(state->route != BOOKS_ROUTE_DELETE_CONFIRM)
        return result;
    result.handled = true;
    result.deleted = crazypod_book_delete(state->group);
    return result;
}

#endif

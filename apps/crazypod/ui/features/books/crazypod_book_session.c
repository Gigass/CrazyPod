#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "../../../crazypod_books.h"
#include "../../../crazypod_state.h"
#include "crazypod_book_session.h"

#define HISTORY_CAPACITY 64

static int selected_index = -1;
static uint32_t page_offset;
static uint32_t next_offset;
static uint32_t history[HISTORY_CAPACITY];
static int history_count;
static char page_text[2048];
/* Prefetched pages ahead of the current one, in reading
 * order. Keyed by book index + page offset; any load that
 * is not an exact hit drops the queue, so a font-size
 * reflow or a jump can never serve text paginated for
 * another position.
 *
 * One page at a time meant one HDD spin-up per page at
 * normal reading pace: the flip hit the buffer, then the
 * refill for the following page woke the disk again, and
 * it idled out the spindown timeout after every page.
 * Batching a queue of pages into one wake, refilled only
 * once it runs low (hysteresis, not topped up per flip),
 * cuts wakes and idle spin per page by roughly the queue
 * depth. 12 KB of text is the whole cost. */
#define PREFETCH_CAPACITY 6
#define PREFETCH_REFILL_LOW 1
struct prefetch_page {
    char text[2048];
    struct crazypod_book_page_image image;
    uint32_t offset;
    uint32_t next;
};
/* Ring buffer: consuming the head page used to memmove
 * the whole queue (up to five 2 KiB pages) on every
 * flip. Logical index i lives at (head + i) % capacity. */
static struct prefetch_page prefetch_pages[PREFETCH_CAPACITY];
static int prefetch_head;
static int prefetch_count;
static int prefetch_index = -1;
static bool prefetch_refilling;
/* Page illustrations: current and prefetched next.
 * The previous page's image is not retained; turning
 * back reloads it on demand. */
static struct crazypod_book_page_image page_image;
/* A failed prefetch is not retried until the page
 * changes: the flip itself retries the read then. */
static int prefetch_failed_index = -1;
static uint32_t prefetch_failed_offset;

static struct prefetch_page *prefetch_at(int index)
{
    return &prefetch_pages[(prefetch_head + index) %
                           PREFETCH_CAPACITY];
}

static void prefetch_drop(void)
{
    prefetch_head = 0;
    prefetch_count = 0;
    prefetch_index = -1;
    prefetch_refilling = false;
}

static int prefetch_find(int book_index, uint32_t offset)
{
    int i;

    if(prefetch_index != book_index)
        return -1;
    for(i = 0; i < prefetch_count; ++i) {
        if(prefetch_at(i)->offset == offset)
            return i;
    }
    return -1;
}

/* Offset the next refill would read, or 0 when the queue
 * already reaches a page that does not advance. */
static uint32_t prefetch_tail_next(void)
{
    return prefetch_count > 0
        ? prefetch_at(prefetch_count - 1)->next
        : next_offset;
}

void crazypod_book_session_reset(void)
{
    selected_index = -1;
    page_offset = 0;
    next_offset = 0;
    history_count = 0;
    page_text[0] = '\0';
    memset(&page_image, 0, sizeof(page_image));
    prefetch_drop();
    prefetch_failed_index = -1;
}

void crazypod_book_session_begin(int book_index)
{
    selected_index = book_index;
    history_count = 0;
    memset(&page_image, 0, sizeof(page_image));
    prefetch_drop();
    prefetch_failed_index = -1;
}

bool crazypod_book_session_load(int book_index, uint32_t offset)
{
    /* Load into scratch first: a failed read must not
     * blank the page on screen or corrupt next_offset,
     * or the following flip lands somewhere random. */
    static char scratch[2048];
    struct crazypod_book_page_image loaded_image;
    uint32_t loaded_next = offset;

    {
        int hit = prefetch_find(book_index, offset);

        if(hit >= 0) {
            /* Idle prefetch hit: the flip needs no disk
             * read at all, and the pages queued behind it
             * stay valid for the flips after this one. */
            memcpy(page_text, prefetch_at(hit)->text,
                   strlen(prefetch_at(hit)->text) + 1);
            page_image = prefetch_at(hit)->image;
            selected_index = book_index;
            page_offset = offset;
            next_offset = prefetch_at(hit)->next;
            prefetch_count -= hit + 1;
            prefetch_head = prefetch_count > 0
                ? (prefetch_head + hit + 1) %
                      PREFETCH_CAPACITY
                : 0;
            prefetch_failed_index = -1;
            return true;
        }
    }
    /* Any other load invalidates the buffer: its text
     * was paginated for a different position (or font
     * size, after a reflow reloads the same offset
     * through begin + load). */
    prefetch_drop();
    scratch[0] = '\0';
    if(!crazypod_book_read_page_ex(
           book_index, offset, scratch, sizeof(scratch),
           &loaded_next, &loaded_image))
        return false;
    memcpy(page_text, scratch, strlen(scratch) + 1);
    page_image = loaded_image;
    selected_index = book_index;
    page_offset = offset;
    next_offset = loaded_next;
    prefetch_failed_index = -1;
    return true;
}

bool crazypod_book_session_prefetch_pending(void)
{
    const struct crazypod_book *book =
        crazypod_book_get(selected_index);
    uint32_t tail = prefetch_tail_next();
    uint32_t tail_offset = prefetch_count > 0
        ? prefetch_at(prefetch_count - 1)->offset
        : page_offset;

    if(book == NULL || page_text[0] == '\0')
        return false;
    if(prefetch_count >= PREFETCH_CAPACITY)
        return false;
    /* Hysteresis: refill in one batch once the queue runs
     * low, never top up a page at a time (that is one disk
     * wake per flip again). */
    if(!prefetch_refilling &&
       prefetch_count > PREFETCH_REFILL_LOW)
        return false;
    if(tail <= tail_offset ||
       (book->content_size > 0 &&
        tail >= book->content_size))
        return false;
    if(prefetch_failed_index == selected_index &&
       prefetch_failed_offset == tail)
        return false;
    return true;
}

bool crazypod_book_session_prefetch_next(void)
{
    struct prefetch_page *page;
    uint32_t target = prefetch_tail_next();
    uint32_t loaded_next = target;

    if(!crazypod_book_session_prefetch_pending())
        return false;
    prefetch_refilling = true;
    page = prefetch_at(prefetch_count);
    page->text[0] = '\0';
    memset(&page->image, 0, sizeof(page->image));
    if(!crazypod_book_read_page_ex(
           selected_index, target, page->text,
           sizeof(page->text), &loaded_next,
           &page->image) ||
       loaded_next <= target) {
        /* Keep the pages already queued; only the refill
         * stops, until the page changes. */
        prefetch_refilling = false;
        prefetch_failed_index = selected_index;
        prefetch_failed_offset = target;
        return false;
    }
    page->offset = target;
    page->next = loaded_next;
    prefetch_index = selected_index;
    ++prefetch_count;
    if(prefetch_count >= PREFETCH_CAPACITY)
        prefetch_refilling = false;
    return true;
}

void crazypod_book_session_set_error(const char *message)
{
    snprintf(page_text, sizeof(page_text), "%s",
             message != NULL ? message : "");
    memset(&page_image, 0, sizeof(page_image));
    prefetch_drop();
}

static void history_push(uint32_t offset)
{
    /* Always record the page being left, dropping the
     * oldest entry when full. The old code stopped
     * recording at 64 entries, so after fast-forwarding
     * past 64 pages the first step back popped a stale
     * entry and jumped dozens of pages. */
    if(history_count == HISTORY_CAPACITY) {
        memmove(history, history + 1,
                (HISTORY_CAPACITY - 1) * sizeof(history[0]));
        --history_count;
    }
    history[history_count++] = offset;
}

bool crazypod_book_session_turn(int direction)
{
    const struct crazypod_book *book =
        crazypod_book_get(selected_index);
    uint32_t target;
    bool from_history = false;

    if(book == NULL)
        return false;
    if(direction > 0) {
        if(next_offset <= page_offset ||
           (book->content_size > 0 &&
            next_offset >= book->content_size))
            return false;
        target = next_offset;
    }
    else {
        if(page_offset == 0)
            return false;
        if(history_count > 0) {
            target = history[history_count - 1];
            from_history = true;
        }
        else {
            /* History empty (resumed mid-book, or flipped
             * back further than it reaches): rebuild it
             * from the book's own pagination instead of
             * jumping to the book start. */
            int found = 0;

            if(!crazypod_book_previous_pages(
                   selected_index, page_offset, history,
                   HISTORY_CAPACITY, &found) ||
               found <= 0)
                return false;
            history_count = found;
            target = history[history_count - 1];
            from_history = true;
        }
        if(target >= page_offset)
            return false;
    }
    /* Only commit history once the target page actually
     * loaded, so a failed read neither loses the way
     * back nor records a page never shown. */
    {
        uint32_t leaving = page_offset;
        uint32_t leaving_next = next_offset;
        struct crazypod_book_page_image leaving_image =
            page_image;
        static char leaving_text[2048];

        if(direction < 0)
            memcpy(leaving_text, page_text,
                   strlen(page_text) + 1);
        if(!crazypod_book_session_load(selected_index,
                                       target))
            return false;
        if(direction > 0)
            history_push(leaving);
        else if(from_history)
            --history_count;
        if(direction < 0 && next_offset == leaving &&
           leaving_next > leaving) {
            /* The page just left is the next page again:
             * keep it buffered so flipping straight back
             * forward needs no disk read. */
            prefetch_drop();
            memcpy(prefetch_pages[0].text, leaving_text,
                   strlen(leaving_text) + 1);
            prefetch_pages[0].image = leaving_image;
            prefetch_pages[0].offset = leaving;
            prefetch_pages[0].next = leaving_next;
            prefetch_index = selected_index;
            prefetch_count = 1;
        }
    }
    crazypod_book_set_progress(selected_index, target);
    crazypod_state_mark_dirty();
    return true;
}

bool crazypod_book_session_turn_pages(int direction, int count)
{
    const struct crazypod_book *book =
        crazypod_book_get(selected_index);
    uint32_t target;
    int steps = 0;

    if(book == NULL || count <= 0)
        return false;
    if(count == 1)
        return crazypod_book_session_turn(direction);
    if(count > HISTORY_CAPACITY)
        count = HISTORY_CAPACITY;
    if(direction > 0) {
        /* Exact page boundaries need each intermediate
         * page's pagination, but only the final page is
         * loaded into the session and progress is written
         * once, instead of a full turn per wheel step. */
        static char scratch[2048];
        uint32_t leaving[HISTORY_CAPACITY];
        uint32_t current = page_offset;
        uint32_t next = next_offset;

        target = page_offset;
        while(steps < count) {
            uint32_t probe_next = next;

            if(next <= current ||
               (book->content_size > 0 &&
                next >= book->content_size))
                break;
            leaving[steps++] = current;
            target = next;
            if(steps >= count)
                break;
            {
                int hit = prefetch_find(selected_index,
                                        target);

                if(hit >= 0) {
                    /* The idle prefetch already paginated
                     * this step; skip its disk read. */
                    probe_next = prefetch_at(hit)->next;
                }
                else if(!crazypod_book_read_page(
                            selected_index, target, scratch,
                            sizeof(scratch), &probe_next)) {
                    /* The probe page itself is unreadable:
                     * land on the last readable page of the
                     * jump instead of failing the whole
                     * merged turn and staying put. */
                    target = current;
                    --steps;
                    break;
                }
                else if(probe_next <= target)
                    break;
            }
            current = target;
            next = probe_next;
        }
        if(steps == 0 ||
           !crazypod_book_session_load(
               selected_index, target))
            return false;
        {
            int i;

            for(i = 0; i < steps; ++i)
                history_push(leaving[i]);
        }
    }
    else {
        if(page_offset == 0)
            return false;
        if(history_count < count) {
            int found = 0;

            /* Rebuild a full history window so the merged
             * jump can pop several pages at once; fall
             * back to whatever history already exists. */
            if(crazypod_book_previous_pages(
                   selected_index, page_offset, history,
                   HISTORY_CAPACITY, &found) &&
               found > history_count)
                history_count = found;
        }
        if(history_count == 0)
            return false;
        steps = count < history_count
            ? count : history_count;
        target = history[history_count - steps];
        if(target >= page_offset ||
           !crazypod_book_session_load(
               selected_index, target))
            return false;
        history_count -= steps;
    }
    crazypod_book_set_progress(selected_index, target);
    crazypod_state_mark_dirty();
    return true;
}

int crazypod_book_session_index(void)
{
    return selected_index;
}

uint32_t crazypod_book_session_offset(void)
{
    return page_offset;
}

const char *crazypod_book_session_text(void)
{
    return page_text;
}

bool crazypod_book_session_has_text(void)
{
    return page_text[0] != '\0';
}

const struct crazypod_book_page_image *
crazypod_book_session_image(void)
{
    return &page_image;
}

const struct crazypod_book_page_image *
crazypod_book_session_next_image(void)
{
    return prefetch_count > 0
        ? &prefetch_at(0)->image : NULL;
}

#endif

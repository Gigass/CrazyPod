#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "config.h"
#include "crazypod_books.h"
#include "crazypod_book_session.h"

/* Fixed 100-byte pages over a 100000-byte book, so page
 * starts are exact multiples of 100 and any skipped or
 * repeated page is visible in the offset sequence. */
#define PAGE_SIZE 100u
#define CONTENT_SIZE 100000u

static struct crazypod_book test_book = {
    .format = CRAZYPOD_BOOK_TXT,
    .content_size = CONTENT_SIZE,
};
static bool fail_next_read;
static uint32_t fail_at_offset = UINT32_MAX;
static uint32_t saved_progress;
static int progress_writes;
static int page_reads;

const struct crazypod_book *crazypod_book_get(int index)
{
    return index == 0 ? &test_book : NULL;
}

bool crazypod_book_read_page(int index, uint32_t offset,
                             char *text, size_t size,
                             uint32_t *next_offset)
{
    if(index != 0 || offset >= CONTENT_SIZE)
        return false;
    ++page_reads;
    if(offset == fail_at_offset)
        return false;
    if(fail_next_read) {
        fail_next_read = false;
        return false;
    }
    snprintf(text, size, "page %u", (unsigned)offset);
    *next_offset = offset + PAGE_SIZE;
    return true;
}

bool crazypod_book_read_page_ex(
    int index, uint32_t offset, char *text, size_t size,
    uint32_t *next_offset,
    struct crazypod_book_page_image *image)
{
    if(image != NULL)
        memset(image, 0, sizeof(*image));
    return crazypod_book_read_page(
        index, offset, text, size, next_offset);
}

bool crazypod_book_previous_pages(int index, uint32_t offset,
                                  uint32_t *starts,
                                  int capacity, int *count)
{
    uint32_t first;
    int found = 0;
    int i;

    if(index != 0 || offset == 0 || capacity <= 0)
        return false;
    first = offset >= (uint32_t)capacity * PAGE_SIZE
        ? offset - (uint32_t)capacity * PAGE_SIZE : 0;
    /* Align to the page grid the way a pagination scan
     * from the book start would. */
    first = first / PAGE_SIZE * PAGE_SIZE;
    for(i = 0; first + (uint32_t)i * PAGE_SIZE < offset &&
               found < capacity; ++i)
        starts[found++] = first + (uint32_t)i * PAGE_SIZE;
    *count = found;
    return found > 0;
}

bool crazypod_book_set_progress(int index, uint32_t offset)
{
    (void)index;
    saved_progress = offset;
    ++progress_writes;
    return true;
}

void crazypod_state_mark_dirty(void)
{
}

static void turn(int direction, uint32_t expected)
{
    assert(crazypod_book_session_turn(direction));
    assert(crazypod_book_session_offset() == expected);
    assert(saved_progress == expected);
}

int main(void)
{
    int i;

    /* Fast forward far past the 64-entry history, then
     * flip back: every step must land exactly one page
     * earlier, never jump to a stale history entry. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    for(i = 1; i <= 200; ++i)
        turn(1, (uint32_t)i * PAGE_SIZE);
    for(i = 199; i >= 0; --i)
        turn(-1, (uint32_t)i * PAGE_SIZE);
    /* At the first page, previous is a no-op, not a jump. */
    assert(!crazypod_book_session_turn(-1));
    assert(crazypod_book_session_offset() == 0);

    /* Resuming mid-book with empty history: previous
     * goes one page back, not to the book start, and
     * keeps stepping one page at a time. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 50000));
    for(i = 499; i >= 400; --i)
        turn(-1, (uint32_t)i * PAGE_SIZE);
    /* And forward again retraces the same pages. */
    for(i = 401; i <= 500; ++i)
        turn(1, (uint32_t)i * PAGE_SIZE);

    /* A failed page load (disk hiccup mid-flip) leaves
     * the current page, its text and the history
     * untouched; the next flip behaves normally. */
    fail_next_read = true;
    assert(!crazypod_book_session_turn(1));
    assert(crazypod_book_session_offset() == 50000);
    assert(strcmp(crazypod_book_session_text(),
                  "page 50000") == 0);
    turn(1, 50100);
    turn(-1, 50000);
    fail_next_read = true;
    assert(!crazypod_book_session_turn(-1));
    assert(crazypod_book_session_offset() == 50000);
    turn(-1, 49900);

    /* Merged wheel jump: 12 steps land 12 pages ahead
     * with one progress write; stepping back one page at
     * a time still retraces every intermediate page. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    progress_writes = 0;
    page_reads = 0;
    assert(crazypod_book_session_turn_pages(1, 12));
    assert(crazypod_book_session_offset() == 1200);
    assert(saved_progress == 1200);
    assert(progress_writes == 1);
    /* 11 pagination probes + 1 final page load. */
    assert(page_reads == 12);
    for(i = 11; i >= 0; --i)
        turn(-1, (uint32_t)i * PAGE_SIZE);
    /* Merged jump back pops history in one load. */
    assert(crazypod_book_session_turn_pages(1, 12));
    progress_writes = 0;
    page_reads = 0;
    assert(crazypod_book_session_turn_pages(-1, 12));
    assert(crazypod_book_session_offset() == 0);
    assert(progress_writes == 1);
    assert(page_reads == 1);
    /* Merged jump back with empty history (resume). */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 50000));
    assert(crazypod_book_session_turn_pages(-1, 5));
    assert(crazypod_book_session_offset() == 49500);
    turn(-1, 49400);

    /* Batched prefetch: one idle wake fills a queue of
     * six pages (6 reads), flips through them need no
     * reads at all, and the queue refills in one batch
     * only once it runs low -- hysteresis, so a wake
     * serves five flips instead of one wake per flip. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    assert(crazypod_book_session_prefetch_pending());
    page_reads = 0;
    while(crazypod_book_session_prefetch_next()) {
    }
    assert(page_reads == 6);
    assert(!crazypod_book_session_prefetch_pending());
    /* A second idle tick does no duplicate work. */
    assert(!crazypod_book_session_prefetch_next());
    assert(page_reads == 6);
    for(i = 1; i <= 5; ++i) {
        turn(1, (uint32_t)i * PAGE_SIZE);
        assert(page_reads == 6);
        if(i < 5)
            assert(!crazypod_book_session_prefetch_pending());
    }
    assert(strcmp(crazypod_book_session_text(),
                  "page 500") == 0);
    /* One page left in the queue: refill batch is due. */
    assert(crazypod_book_session_prefetch_pending());
    while(crazypod_book_session_prefetch_next()) {
    }
    assert(page_reads == 11);
    assert(!crazypod_book_session_prefetch_pending());
    turn(1, 600);
    assert(page_reads == 11);

    /* Flipping back keeps the page just left buffered,
     * so flipping forward again is also read-free. */
    turn(-1, 500);
    page_reads = 0;
    turn(1, 600);
    assert(page_reads == 0);

    /* Ring wraparound: repeated refill/flip cycles
     * keep serving queued pages in order with no
     * per-flip reads (the queue head wraps the ring
     * several times over 15 flips). */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    page_reads = 0;
    for(i = 1; i <= 15; ++i) {
        if(crazypod_book_session_prefetch_pending()) {
            while(crazypod_book_session_prefetch_next()) {
            }
        }
        turn(1, (uint32_t)i * PAGE_SIZE);
    }
    assert(page_reads == 16);
    assert(strcmp(crazypod_book_session_text(),
                  "page 1500") == 0);

    /* A failure mid-batch keeps the pages already queued;
     * only the refill stops. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    fail_at_offset = 300;
    page_reads = 0;
    while(crazypod_book_session_prefetch_next()) {
    }
    assert(page_reads == 3);
    assert(!crazypod_book_session_prefetch_pending());
    fail_at_offset = UINT32_MAX;
    turn(1, 100);
    turn(1, 200);
    assert(page_reads == 3);
    turn(1, 300);
    assert(page_reads == 4);

    /* A failed prefetch is not retried on every idle
     * tick, does not disturb the current page, and the
     * flip itself retries the read. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    fail_next_read = true;
    assert(!crazypod_book_session_prefetch_next());
    assert(!crazypod_book_session_prefetch_pending());
    assert(crazypod_book_session_offset() == 0);
    assert(strcmp(crazypod_book_session_text(),
                  "page 0") == 0);
    turn(1, 100);

    /* A jump drops the buffered page instead of
     * serving text paginated for another position. */
    assert(crazypod_book_session_prefetch_next());
    assert(crazypod_book_session_load(0, 50000));
    page_reads = 0;
    turn(1, 50100);
    assert(page_reads == 1);

    /* Merged wheel jump reuses the prefetched batch:
     * 12 pages cost 5 probes past the queue + 1 final
     * load, the first six steps are already paginated. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    while(crazypod_book_session_prefetch_next()) {
    }
    page_reads = 0;
    assert(crazypod_book_session_turn_pages(1, 12));
    assert(crazypod_book_session_offset() == 1200);
    assert(page_reads == 6);

    /* Merged jump over an unreadable page lands on
     * the last readable page instead of failing the
     * whole jump and staying put. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(0, 0));
    fail_at_offset = 500;
    progress_writes = 0;
    assert(crazypod_book_session_turn_pages(1, 12));
    assert(crazypod_book_session_offset() == 400);
    assert(saved_progress == 400);
    assert(progress_writes == 1);
    fail_at_offset = UINT32_MAX;
    turn(-1, 300);

    /* Book end: no prefetch, and flipping past the
     * last page is a silent no-op that keeps the
     * position, text and saved progress. */
    crazypod_book_session_reset();
    crazypod_book_session_begin(0);
    assert(crazypod_book_session_load(
        0, CONTENT_SIZE - PAGE_SIZE));
    assert(!crazypod_book_session_prefetch_pending());
    assert(!crazypod_book_session_prefetch_next());
    progress_writes = 0;
    assert(!crazypod_book_session_turn(1));
    assert(!crazypod_book_session_turn_pages(1, 5));
    assert(crazypod_book_session_offset() ==
           CONTENT_SIZE - PAGE_SIZE);
    assert(strcmp(crazypod_book_session_text(),
                  "page 99900") == 0);
    assert(progress_writes == 0);
    /* And the way back still works from the boundary. */
    turn(-1, CONTENT_SIZE - 2 * PAGE_SIZE);

    puts("Book session: fast paging never skips a page");
    return 0;
}

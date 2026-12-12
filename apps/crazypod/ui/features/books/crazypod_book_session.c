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

void crazypod_book_session_reset(void)
{
    selected_index = -1;
    page_offset = 0;
    next_offset = 0;
    history_count = 0;
    page_text[0] = '\0';
}

void crazypod_book_session_begin(int book_index)
{
    selected_index = book_index;
    history_count = 0;
}

bool crazypod_book_session_load(int book_index, uint32_t offset)
{
    /* Load into scratch first: a failed read must not
     * blank the page on screen or corrupt next_offset,
     * or the following flip lands somewhere random. */
    static char scratch[2048];
    uint32_t loaded_next = offset;

    scratch[0] = '\0';
    if(!crazypod_book_read_page(
           book_index, offset, scratch, sizeof(scratch),
           &loaded_next))
        return false;
    memcpy(page_text, scratch, sizeof(page_text));
    selected_index = book_index;
    page_offset = offset;
    next_offset = loaded_next;
    return true;
}

void crazypod_book_session_set_error(const char *message)
{
    snprintf(page_text, sizeof(page_text), "%s",
             message != NULL ? message : "");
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

        if(!crazypod_book_session_load(selected_index,
                                       target))
            return false;
        if(direction > 0)
            history_push(leaving);
        else if(from_history)
            --history_count;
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

#endif

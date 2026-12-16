#ifndef CRAZYPOD_BOOK_PROGRESS_H
#define CRAZYPOD_BOOK_PROGRESS_H

#include <stdint.h>

#include "crazypod_epub.h"

/*
 * Reading progress for EPUB virtual offsets.
 *
 * A virtual offset is chapter * stride + local offset, so
 * offset / content_size (chapters * stride) barely moves
 * inside a chapter -- a whole chapter of text is a few
 * tens of KB against a 4 MiB stride -- and then jumps by
 * a full chapter share at the boundary. The displayed
 * percent therefore sat still while reading and leapt
 * between chapters.
 *
 * Instead, weight each chapter by its extracted text
 * size. weights[i] is that real byte count for chapters
 * already read (0 = not known yet). An unknown chapter
 * is approximated by the mean of the known chapters, or
 * -- before any chapter is known -- by the source file
 * size spread over the chapters, falling back to a
 * typical chapter size for directory books whose source
 * size is 0. The estimate only scales the unknown
 * chapters; the position inside the current chapter
 * always advances with the local offset, so the result
 * is monotonic in offset for fixed weights and moves
 * page by page within a chapter. Pure calculation: the
 * stored progress/bookmark offsets are unchanged.
 *
 * Returns permille, 0..1000. 1000 only at or past the
 * virtual end; a page start inside the book caps at
 * 999 so the last page does not read as finished.
 */
#define CRAZYPOD_BOOK_PROGRESS_DEFAULT_CHAPTER 16384u

static inline unsigned crazypod_book_progress_permille(
    uint32_t offset, uint32_t content_size,
    uint32_t source_size, const uint32_t *weights,
    int weight_count)
{
    uint32_t chapters =
        content_size / CRAZYPOD_EPUB_CHAPTER_STRIDE;
    uint32_t chapter;
    uint32_t local;
    uint32_t estimate;
    uint64_t known_sum = 0;
    uint32_t known_count = 0;
    uint64_t total = 0;
    uint64_t before = 0;
    uint32_t current = 0;
    uint32_t intra;
    uint32_t i;
    unsigned permille;

    if(chapters == 0)
        return 0;
    if(offset >= content_size)
        return 1000;
    chapter = offset / CRAZYPOD_EPUB_CHAPTER_STRIDE;
    local = offset % CRAZYPOD_EPUB_CHAPTER_STRIDE;
    if(weights != NULL) {
        uint32_t limit = chapters;

        if(weight_count >= 0 &&
           (uint32_t)weight_count < limit)
            limit = (uint32_t)weight_count;
        for(i = 0; i < limit; ++i) {
            if(weights[i] > 0) {
                known_sum += weights[i];
                ++known_count;
            }
        }
    }
    if(known_count > 0)
        estimate = (uint32_t)(known_sum / known_count);
    else if(source_size > 0)
        estimate = source_size / chapters;
    else
        estimate = CRAZYPOD_BOOK_PROGRESS_DEFAULT_CHAPTER;
    if(estimate == 0)
        estimate = 1;
    if(known_count == 0) {
        /* Every chapter weighs the estimate (the
         * library rows of books that are not open take
         * this path on every render): closed form
         * instead of a per-chapter loop, same result. */
        total = (uint64_t)chapters * estimate;
        before = (uint64_t)chapter * estimate;
        current = estimate;
    }
    for(i = 0; known_count > 0 && i < chapters; ++i) {
        uint32_t weight = estimate;

        if(weights != NULL && weight_count >= 0 &&
           i < (uint32_t)weight_count && weights[i] > 0)
            weight = weights[i];
        if(i < chapter)
            before += weight;
        else if(i == chapter)
            current = weight;
        total += weight;
    }
    /* Cap inside the chapter: when the estimate is
     * smaller than the real chapter, saturate just
     * short of the next chapter instead of overtaking
     * it, keeping the sequence monotonic. */
    intra = local < current ? local : current - 1;
    permille = (unsigned)((before + intra) * 1000u /
                          total);
    return permille > 999 ? 999 : permille;
}

#endif

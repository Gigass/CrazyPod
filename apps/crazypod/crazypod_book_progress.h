#ifndef CRAZYPOD_BOOK_PROGRESS_H
#define CRAZYPOD_BOOK_PROGRESS_H

#include <stdbool.h>
#include <stdint.h>

#include "crazypod_epub.h"

/*
 * Whole-book reading progress for EPUB virtual offsets.
 * (Chapter-local progress is a different number; see
 * crazypod_book_chapter_permille below. Every percent
 * the UI shows -- reader toolbar, library, Continue,
 * bookmark, preview -- is this whole-book value from
 * crazypod_book_progress_percent, so they cannot
 * disagree with each other at a given moment.)
 *
 * A virtual offset is chapter * stride + local offset, so
 * offset / content_size (chapters * stride) barely moves
 * inside a chapter -- a whole chapter of text is a few
 * tens of KB against a 4 MiB stride -- and then jumps by
 * a full chapter share at the boundary. Instead, weight
 * each chapter by its real reading length: extracted
 * text bytes plus a byte-equivalent per visible
 * illustration. An illustration reserves a fixed block
 * of lines on its page (6 of 10 lines at the default
 * font, about 360 CJK text bytes; 5-7 lines at the
 * other sizes), so a chapter of short text with many
 * illustrations takes far more pages than its byte
 * count suggests. The equivalent is one constant for
 * every font size, so switching size repaginates but
 * never moves the percent. Hidden illustrations reserve
 * no space and add nothing.
 *
 * weights[i] is chapter i's extracted text size once
 * read (0 = not known yet) and image_counts[i] its
 * visible illustration count. Unknown chapters are
 * estimated, because the alternative -- counting only
 * known chapters -- would put the reader near 100% for
 * most of the book. The estimate is a trimmed mean of
 * the known chapters (front/back matter below 1/16 of
 * the largest known chapter is excluded: a 300-byte
 * cover page must not halve the estimated chapter
 * size), blended with a source-size prior whose
 * influence is clamped to [mean/2, 5*mean/4]. The prior
 * only steadies the estimate while few chapters are
 * known; the clamp keeps an image-heavy source file
 * (tens of MB of pictures over a few hundred KB of
 * text) from inflating it, and a text-only source from
 * deflating it. One case trusts the prior outright:
 * only front matter is known so far (a few tiny
 * chapters at the start of a many-chapter book) and the
 * prior says real chapters are far larger. Averaging
 * the cover and title pages there put the reader at
 * ~9% before chapter 1 and then dropped the percent
 * several points when the first real chapter landed.
 *
 * For fixed weights the result is monotonic in offset
 * and advances page by page inside a chapter, images
 * included: current_images_before counts the visible
 * illustrations whose placeholder starts before the
 * local offset, so turning past an illustration page
 * advances the percent by its block, not by the
 * placeholder's few bytes. Pass UINT32_MAX when the
 * current chapter's illustration positions are not at
 * hand (a bookmark in another chapter); the count is
 * then spread proportionally over the chapter.
 *
 * Pure calculation: stored progress/bookmark offsets
 * are unchanged, and re-extracting the same text or
 * switching font size reproduces the same value.
 *
 * Returns permille, 0..1000. 1000 only at or past the
 * virtual end; a page start inside the book caps at
 * 999 so the last page does not read as finished.
 */
#define CRAZYPOD_BOOK_PROGRESS_DEFAULT_CHAPTER 16384u
#define CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV 320u
/* Below this a known chapter is front/back matter, not
 * a sample of the book's chapter size. */
#define CRAZYPOD_BOOK_PROGRESS_FRONT_MATTER_MAX 4096u

static inline uint32_t crazypod_book_progress_weight(
    uint32_t text_size, uint16_t image_count)
{
    return text_size + (uint32_t)image_count *
        CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV;
}

static inline unsigned crazypod_book_progress_permille(
    uint32_t offset, uint32_t content_size,
    uint32_t source_size, const uint32_t *weights,
    const uint16_t *image_counts, int weight_count,
    uint32_t current_images_before)
{
    uint32_t chapters =
        content_size / CRAZYPOD_EPUB_CHAPTER_STRIDE;
    uint32_t chapter;
    uint32_t local;
    uint32_t prior;
    uint32_t estimate;
    uint32_t known_count = 0;
    uint32_t trim_count = 0;
    uint32_t max_known = 0;
    uint64_t trim_sum = 0;
    uint64_t total = 0;
    uint64_t before = 0;
    uint32_t current = 0;
    uint32_t current_text = 0;
    uint32_t intra;
    uint32_t limit;
    uint32_t i;
    unsigned permille;

    if(chapters == 0)
        return 0;
    if(offset >= content_size)
        return 1000;
    chapter = offset / CRAZYPOD_EPUB_CHAPTER_STRIDE;
    local = offset % CRAZYPOD_EPUB_CHAPTER_STRIDE;
    limit = chapters;
    if(weights == NULL || weight_count < 0)
        limit = 0;
    else if((uint32_t)weight_count < limit)
        limit = (uint32_t)weight_count;
    for(i = 0; i < limit; ++i) {
        uint32_t weight;

        if(weights[i] == 0)
            continue;
        weight = crazypod_book_progress_weight(
            weights[i],
            image_counts != NULL ? image_counts[i] : 0);
        ++known_count;
        if(weight > max_known)
            max_known = weight;
    }
    for(i = 0; i < limit; ++i) {
        uint32_t weight;

        if(weights[i] == 0)
            continue;
        weight = crazypod_book_progress_weight(
            weights[i],
            image_counts != NULL ? image_counts[i] : 0);
        if((uint64_t)weight * 16u >= max_known) {
            trim_sum += weight;
            ++trim_count;
        }
    }
    /* Extracted text is roughly 3/4 of a typical EPUB
     * file once markup, compression and pictures are
     * netted out; the clamp below bounds the damage
     * when a given book is nowhere near typical. A
     * directory book reports source size 0 and falls
     * back to a typical chapter size. */
    prior = source_size > 0
        ? (uint32_t)((uint64_t)source_size * 3u /
                     (4u * chapters))
        : CRAZYPOD_BOOK_PROGRESS_DEFAULT_CHAPTER;
    if(prior == 0)
        prior = 1;
    if(trim_count == 0) {
        estimate = prior;
    }
    else {
        uint32_t mean =
            (uint32_t)(trim_sum / trim_count);

        if(known_count <= 4 && chapters >= 8 &&
           mean < CRAZYPOD_BOOK_PROGRESS_FRONT_MATTER_MAX &&
           prior > mean * 4u) {
            /* Only front matter known; it says nothing
             * about chapter size. */
            estimate = prior;
        }
        else {
            if(prior > mean * 5u / 4u)
                prior = mean * 5u / 4u;
            if(prior * 2u < mean)
                prior = mean / 2u;
            estimate = (uint32_t)(
                (trim_sum + 2u * (uint64_t)prior) /
                (trim_count + 2u));
        }
    }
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

        if(i < limit && weights[i] > 0) {
            weight = crazypod_book_progress_weight(
                weights[i],
                image_counts != NULL ? image_counts[i] : 0);
            if(i == chapter)
                current_text = weights[i];
        }
        if(i < chapter)
            before += weight;
        else if(i == chapter)
            current = weight;
        total += weight;
    }
    intra = local;
    if(current_images_before != UINT32_MAX) {
        intra += current_images_before *
            CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV;
    }
    else if(current_text > 0 && chapter < limit &&
            image_counts != NULL &&
            image_counts[chapter] > 0) {
        uint32_t spread = local < current_text
            ? local : current_text;

        intra += (uint32_t)((uint64_t)image_counts[chapter] *
            CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV * spread /
            current_text);
    }
    /* Cap inside the chapter: when the estimate is
     * smaller than the real chapter, or a stored offset
     * outlives a re-extraction that shrank the text,
     * saturate just short of the next chapter instead
     * of overtaking it, keeping the sequence monotonic. */
    if(intra >= current)
        intra = current - 1;
    permille = (unsigned)((before + intra) * 1000u /
                          total);
    return permille > 999 ? 999 : permille;
}

/*
 * Chapter-local progress, permille of the current
 * chapter only. Distinct from the whole-book value
 * above: halfway through a short first chapter of a
 * long book is 500 here and near 0 whole-book. Not
 * shown by the current UI; kept as the one definition
 * so a future chapter indicator cannot quietly reuse
 * the whole-book number (or vice versa).
 */
static inline unsigned crazypod_book_chapter_permille(
    uint32_t local, uint32_t chapter_text_size,
    uint16_t chapter_images, uint32_t images_before)
{
    uint32_t weight = crazypod_book_progress_weight(
        chapter_text_size, chapter_images);
    uint32_t intra = local;

    if(weight == 0)
        return 0;
    if(images_before != UINT32_MAX)
        intra += images_before *
            CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV;
    else if(chapter_text_size > 0 && chapter_images > 0) {
        uint32_t spread = local < chapter_text_size
            ? local : chapter_text_size;

        intra += (uint32_t)((uint64_t)chapter_images *
            CRAZYPOD_BOOK_PROGRESS_IMAGE_EQUIV * spread /
            chapter_text_size);
    }
    if(intra >= weight)
        intra = weight - 1;
    return (unsigned)((uint64_t)intra * 1000u / weight);
}

/*
 * Display percent from permille, rounded to nearest
 * (truncation biased every reading down by up to a
 * point: 46.9% showed as 46%). The ends are exact:
 * 100 only when finished (permille 1000, at/past the
 * end), never by rounding 99.5% up; 0 only before the
 * first page, so a started book shows at least 1%
 * instead of sitting at 0% for its first chapters.
 */
static inline int crazypod_book_progress_percent_value(
    unsigned permille, bool started)
{
    unsigned percent;

    if(permille >= 1000)
        return 100;
    percent = (permille + 5u) / 10u;
    if(percent > 99)
        percent = 99;
    if(percent == 0 && started)
        percent = 1;
    return (int)percent;
}

#endif

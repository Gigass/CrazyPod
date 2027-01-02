#include <assert.h>
#include <stdio.h>

#include "crazypod_book_progress.h"

#define STRIDE CRAZYPOD_EPUB_CHAPTER_STRIDE

static unsigned permille(uint32_t offset, uint32_t chapters,
                         uint32_t source_size,
                         const uint32_t *weights,
                         int weight_count)
{
    return crazypod_book_progress_permille(
        offset, chapters * STRIDE, source_size, weights,
        NULL, weight_count, UINT32_MAX);
}

int main(void)
{
    /* Uneven chapters: a tiny front-matter chapter, a
     * long chapter, a medium one. All weights known. */
    static const uint32_t weights[] = { 1000, 90000, 9000 };
    /* Only the first chapter read so far. */
    static const uint32_t partial[] = { 1000, 0, 0 };
    unsigned previous;
    uint32_t offset;
    int chapter;

    /* Ends and degenerate inputs. */
    assert(permille(0, 3, 0, weights, 3) == 0);
    assert(permille(3 * STRIDE, 3, 0, weights, 3) == 1000);
    assert(permille(0, 0, 0, NULL, 0) == 0);
    assert(crazypod_book_progress_permille(
               0, 0, 12345, NULL, NULL, 0, UINT32_MAX) == 0);

    /* Weighted, not chapter-counted: finishing the
     * 1 KB front matter is ~1% of the 100 KB book, not
     * a third of it; halfway through the long chapter
     * is ~46%, where chapter counting would say 50%
     * and the old stride ratio said 33% all chapter. */
    assert(permille(STRIDE, 3, 0, weights, 3) == 10);
    assert(permille(STRIDE + 45000, 3, 0, weights, 3) ==
           460);
    assert(permille(2 * STRIDE, 3, 0, weights, 3) == 910);
    /* Last page start caps below finished. */
    assert(permille(2 * STRIDE + 8999, 3, 0, weights, 3) ==
           999);

    /* Inside a chapter the value advances page by page
     * (the old calculation was flat for a whole
     * chapter): every 9 KB step in chapter 1 moves it. */
    previous = permille(STRIDE, 3, 0, weights, 3);
    for(offset = 9000; offset < 90000; offset += 9000) {
        unsigned value =
            permille(STRIDE + offset, 3, 0, weights, 3);

        assert(value > previous);
        previous = value;
    }

    /* Monotonic across the whole book, chapter
     * boundaries included, for known weights, partial
     * weights, source-size approximation and the
     * no-information fallback alike. */
    for(chapter = 0; chapter < 4; ++chapter) {
        const uint32_t *table = chapter == 0 ? weights :
            chapter == 1 ? partial : NULL;
        int count = chapter < 2 ? 3 : 0;
        uint32_t source = chapter == 2 ? 300000 : 0;
        int i;

        previous = 0;
        for(i = 0; i < 3; ++i) {
            uint32_t local;

            for(local = 0; local <= 100000;
                 local += 977) {
                unsigned value = permille(
                    (uint32_t)i * STRIDE + local, 3,
                    source, table, count);

                assert(value >= previous);
                assert(value <= 999);
                previous = value;
            }
        }
        assert(permille(3 * STRIDE, 3, source, table,
                        count) == 1000);
    }

    /* Unknown chapters use the trimmed mean of the known
     * ones steadied by a clamped prior: with only the
     * 1 KB chapter known in a 3-chapter book the
     * estimate is ~1.2 KB, so chapter 1 saturates just
     * short of chapter 2's share instead of overtaking
     * it, and the boundary itself does not drop. */
    assert(permille(STRIDE + 500, 3, 0, partial, 3) == 450);
    assert(permille(STRIDE + 50000, 3, 0, partial, 3) ==
           649);
    assert(permille(2 * STRIDE, 3, 0, partial, 3) == 650);

    /* No weights: 3/4 of the source size per chapter
     * approximates the extracted chapter size, and the
     * percent still moves inside the chapter. */
    assert(permille(STRIDE + 25000, 3, 300000, NULL, 0) ==
           444);
    /* Directory book (source size 0): default chapter
     * size, still intra-chapter movement. */
    assert(permille(8192, 3, 0, NULL, 0) == 166);
    assert(permille(16383, 3, 0, NULL, 0) == 333);
    assert(permille(STRIDE, 3, 0, NULL, 0) == 333);

    /* Front matter must not poison the estimate. A
     * 34-chapter novel (cover/title/toc of a few hundred
     * bytes, then ~35 KB chapters) read page by page,
     * learning each chapter on entry: the old mean-of-
     * known put the reader at ~9% before chapter 1,
     * with up to 88 permille of error and 50 permille
     * backward drops between page turns. The trimmed,
     * prior-steadied estimate keeps both bounded. */
    {
        uint32_t text[34];
        uint32_t known[34] = { 0 };
        uint32_t source = 0;
        uint64_t before = 0;
        unsigned max_backward = 0;
        unsigned max_error = 0;
        int i;

        text[0] = 300;
        text[1] = 1200;
        text[2] = 800;
        for(i = 3; i < 33; ++i)
            text[i] = 35000 +
                (uint32_t)((i * 7919) % 20000) - 10000;
        text[33] = 2000;
        for(i = 0; i < 34; ++i)
            source += text[i];
        previous = 0;
        for(i = 0; i < 34; ++i) {
            uint32_t local;

            known[i] = text[i];
            for(local = 0; local < text[i]; local += 1100) {
                unsigned value = permille(
                    (uint32_t)i * STRIDE + local, 34,
                    source, known, 34);
                unsigned truth = (unsigned)(
                    (before + local) * 1000u / source);
                unsigned error = value > truth
                    ? value - truth : truth - value;

                if(error > max_error)
                    max_error = error;
                if(value < previous &&
                   previous - value > max_backward)
                    max_backward = previous - value;
                previous = value;
            }
            before += text[i];
        }
        assert(max_error <= 32);
        assert(max_backward <= 10);
        assert(previous == 999);
    }

    /* Illustrations weigh as page blocks in both the
     * chapter weight and the position inside it. A
     * 30 KB text chapter with 2 illustrations followed
     * by an 8 KB chapter with 15: the second chapter
     * starts at 70.5% of the reading length, where
     * text bytes alone would say 78.9% and then stall
     * through its illustration pages. */
    {
        static const uint32_t image_weights[] =
            { 30000, 8000 };
        static const uint16_t image_counts[] = { 2, 15 };

        assert(crazypod_book_progress_permille(
                   STRIDE, 2 * STRIDE, 6000000,
                   image_weights, image_counts, 2, 0) ==
               705);
        assert(permille(STRIDE, 2, 6000000,
                        image_weights, 2) == 789);
        /* Halfway through the illustrated chapter with
         * 7 of 15 illustrations turned past: exact
         * positions and the proportional spread (used
         * for a bookmark in another chapter) agree to
         * within a few permille. */
        assert(crazypod_book_progress_permille(
                   STRIDE + 4000, 2 * STRIDE, 6000000,
                   image_weights, image_counts, 2, 7) ==
               848);
        assert(crazypod_book_progress_permille(
                   STRIDE + 4000, 2 * STRIDE, 6000000,
                   image_weights, image_counts, 2,
                   UINT32_MAX) == 852);
        /* Turning past one illustration page advances
         * by its block, not by the placeholder bytes:
         * same local offset, one more image before it. */
        assert(crazypod_book_progress_permille(
                   STRIDE + 4000, 2 * STRIDE, 6000000,
                   image_weights, image_counts, 2, 8) >
               crazypod_book_progress_permille(
                   STRIDE + 4000, 2 * STRIDE, 6000000,
                   image_weights, image_counts, 2, 7));
    }

    /* Display percent: rounded to nearest, exact at
     * the ends. 0 only before starting, 1 once started
     * even at a fraction of a percent, 99 on the last
     * page (never rounded up to finished), 100 only at
     * the end. */
    assert(crazypod_book_progress_percent_value(
               0, false) == 0);
    assert(crazypod_book_progress_percent_value(
               0, true) == 1);
    assert(crazypod_book_progress_percent_value(
               4, true) == 1);
    assert(crazypod_book_progress_percent_value(
               5, true) == 1);
    assert(crazypod_book_progress_percent_value(
               464, true) == 46);
    assert(crazypod_book_progress_percent_value(
               465, true) == 47);
    assert(crazypod_book_progress_percent_value(
               994, true) == 99);
    assert(crazypod_book_progress_percent_value(
               999, true) == 99);
    assert(crazypod_book_progress_percent_value(
               1000, true) == 100);

    /* Chapter-local progress is its own number, not
     * the whole-book one: halfway through the long
     * chapter is 500 chapter-local and 460 whole-book
     * in the uneven book above. */
    assert(crazypod_book_chapter_permille(
               45000, 90000, 0, 0) == 500);
    assert(crazypod_book_chapter_permille(
               4000, 8000, 15, 7) == 487);
    assert(crazypod_book_chapter_permille(
               0, 0, 0, 0) == 0);
    assert(crazypod_book_chapter_permille(
               8000, 8000, 15, 15) == 999);

    puts("Book progress: weighted, monotonic, "
         "moves inside chapters");
    return 0;
}

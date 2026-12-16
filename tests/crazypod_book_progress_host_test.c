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
        weight_count);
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
               0, 0, 12345, NULL, 0) == 0);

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

    /* Unknown chapters use the known mean: with only
     * the 1 KB chapter known, the estimate is 1 KB, so
     * chapter 1 saturates just short of chapter 2's
     * share instead of overtaking it. */
    assert(permille(STRIDE + 500, 3, 0, partial, 3) == 500);
    assert(permille(STRIDE + 50000, 3, 0, partial, 3) ==
           666);
    assert(permille(2 * STRIDE, 3, 0, partial, 3) == 666);

    /* No weights: source size per chapter approximates
     * the chapter size, and the percent still moves
     * inside the chapter. */
    assert(permille(STRIDE + 25000, 3, 300000, NULL, 0) ==
           416);
    /* Directory book (source size 0): default chapter
     * size, still intra-chapter movement. */
    assert(permille(8192, 3, 0, NULL, 0) == 166);
    assert(permille(16383, 3, 0, NULL, 0) == 333);
    assert(permille(STRIDE, 3, 0, NULL, 0) == 333);

    puts("Book progress: weighted, monotonic, "
         "moves inside chapters");
    return 0;
}

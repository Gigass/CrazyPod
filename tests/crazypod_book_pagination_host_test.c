#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Pagination with embedded illustrations: an image
 * placeholder reserves a fixed block of lines, one
 * image per page, pushed to the next page when the
 * block does not fit; hidden (unsupported/external)
 * placeholders are skipped with no space reserved
 * and no "[图]" text left. Forward pagination,
 * previous page reconstruction and progress offsets
 * must all agree, and plain chapters must paginate
 * exactly as before. The EPUB layer is stubbed with
 * one chapter text file and a controlled image
 * list. */

#include "../apps/crazypod/crazypod_books.c"

#undef open
#undef read
#undef write
#undef lseek
#undef close
#undef fsync
#undef rename
#undef remove

/* --- fake filesystem (one chapter text file) --- */

static char chapter_text[8192];
static size_t chapter_text_size;
static int open_offset;

int books_test_open(const char *path, int flags, ...)
{
    (void)flags;
    if(strcmp(path, "/cache/ch000.txt") != 0)
        return -1;
    open_offset = 0;
    return 3;
}

ssize_t books_test_read(int fd, void *data, size_t size)
{
    size_t available;

    (void)fd;
    if(open_offset >= (int)chapter_text_size)
        return 0;
    available = chapter_text_size - (size_t)open_offset;
    if(size > available)
        size = available;
    memcpy(data, chapter_text + open_offset, size);
    open_offset += (int)size;
    return (ssize_t)size;
}

ssize_t books_test_write(int fd, const void *data, size_t size)
{
    (void)fd;
    (void)data;
    return (ssize_t)size;
}

off_t books_test_lseek(int fd, off_t offset, int origin)
{
    (void)fd;
    (void)origin;
    open_offset = (int)offset;
    return offset;
}

off_t filesize(int fd)
{
    (void)fd;
    return (off_t)chapter_text_size;
}

int books_test_close(int fd)
{
    (void)fd;
    return 0;
}

int books_test_fsync(int fd)
{
    (void)fd;
    return 0;
}

int books_test_rename(const char *from, const char *to)
{
    (void)from;
    (void)to;
    return 0;
}

int books_test_remove(const char *path)
{
    (void)path;
    return 0;
}

DIR *opendir(const char *path)
{
    (void)path;
    return NULL;
}

struct DIRENT *readdir(DIR *directory)
{
    (void)directory;
    return NULL;
}

struct dirinfo dir_get_info(DIR *directory,
                            struct DIRENT *entry)
{
    struct dirinfo info = { 0, 0, 0 };

    (void)directory;
    (void)entry;
    return info;
}

int closedir(DIR *directory)
{
    (void)directory;
    return 0;
}

int mkdir(const char *path)
{
    (void)path;
    return 0;
}

unsigned char *iso_decode_ex(
    const unsigned char *source, unsigned char *target,
    int codepage, int count, int target_size)
{
    (void)codepage;
    (void)target_size;
    memcpy(target, source, (size_t)count);
    return target + count;
}

/* --- stub EPUB layer --- */

static struct crazypod_epub_image test_images[8];
static int test_image_count;

void crazypod_epub_set_progress_callback(
    crazypod_epub_progress_callback callback, void *context)
{
    (void)callback;
    (void)context;
}

bool crazypod_epub_probe(
    const char *path, uint32_t size, uint32_t mtime,
    char *title, size_t title_size,
    char *author, size_t author_size,
    char *cover, size_t cover_size)
{
    (void)path; (void)size; (void)mtime;
    (void)title; (void)title_size;
    (void)author; (void)author_size;
    (void)cover; (void)cover_size;
    return false;
}

bool crazypod_epub_prepare(
    const char *path, uint32_t size, uint32_t mtime,
    char *text_path, size_t text_path_size,
    uint32_t *text_size)
{
    (void)path; (void)size; (void)mtime;
    (void)text_path; (void)text_path_size;
    if(text_size != NULL)
        *text_size = CRAZYPOD_EPUB_CHAPTER_STRIDE;
    return true;
}

bool crazypod_epub_ensure_chapter(
    int chapter, char *text_path, size_t text_path_size,
    uint32_t *text_size)
{
    if(chapter != 0)
        return false;
    snprintf(text_path, text_path_size, "/cache/ch000.txt");
    if(text_size != NULL)
        *text_size = (uint32_t)chapter_text_size;
    return true;
}

bool crazypod_epub_ensure_range(uint32_t offset,
                                uint32_t byte_count)
{
    (void)offset;
    (void)byte_count;
    return true;
}

bool crazypod_epub_first_pages_step(
    uint32_t offset, uint32_t byte_count,
    uint32_t *ready_bytes, bool *done)
{
    (void)offset;
    (void)byte_count;
    if(ready_bytes != NULL)
        *ready_bytes = 0;
    if(done != NULL)
        *done = true;
    return true;
}

void crazypod_epub_background_anchor(uint32_t offset)
{
    (void)offset;
}

bool crazypod_epub_background_step(void)
{
    return false;
}

bool crazypod_epub_background_pending(void)
{
    return false;
}

void crazypod_epub_text_path(const char *path,
                             char *text_path,
                             size_t text_path_size)
{
    (void)path;
    snprintf(text_path, text_path_size, "/cache/ch000.txt");
}

int crazypod_epub_chapter_count(void)
{
    return 1;
}

bool crazypod_epub_chapter_get(int index, char *title,
                               size_t title_size,
                               uint32_t *offset)
{
    (void)index;
    (void)title;
    (void)title_size;
    if(offset != NULL)
        *offset = 0;
    return true;
}

void crazypod_epub_book_info(char *title, size_t title_size,
                             char *author,
                             size_t author_size,
                             char *cover_path,
                             size_t cover_path_size)
{
    (void)title; (void)title_size;
    (void)author; (void)author_size;
    (void)cover_path; (void)cover_path_size;
}

void crazypod_epub_remove_cache(const char *path)
{
    (void)path;
}

void crazypod_epub_forget_cached_state(void)
{
}

bool crazypod_epub_directory_is_book(const char *path)
{
    (void)path;
    return false;
}

bool crazypod_epub_remove_directory_book(const char *path)
{
    (void)path;
    return false;
}

int crazypod_epub_chapter_images(
    int chapter, const struct crazypod_epub_image **images)
{
    (void)chapter;
    if(images != NULL)
        *images = test_images;
    return test_image_count;
}

bool crazypod_epub_image_file(
    const char *package_path, char *path, size_t path_size)
{
    (void)package_path;
    (void)path;
    (void)path_size;
    return false;
}

/* --- chapter builder --- */

static void chapter_reset(void)
{
    chapter_text_size = 0;
    chapter_text[0] = '\0';
    test_image_count = 0;
    close_page_fd();
}

static uint32_t chapter_add(const char *text)
{
    uint32_t offset = (uint32_t)chapter_text_size;
    size_t length = strlen(text);

    memcpy(chapter_text + chapter_text_size, text, length + 1);
    chapter_text_size += length;
    return offset;
}

/* Append a placeholder exactly as extraction writes it
 * and register its sidecar entry. */
static uint32_t chapter_add_image(const char *alt)
{
    char placeholder[128];
    uint32_t offset;

    if(alt[0] != '\0')
        snprintf(placeholder, sizeof(placeholder),
                 "[\xe5\x9b\xbe\xef\xbc\x9a%s]", alt);
    else
        snprintf(placeholder, sizeof(placeholder),
                 "[\xe5\x9b\xbe]");
    offset = chapter_add(placeholder);
    test_images[test_image_count].offset = offset;
    test_images[test_image_count].placeholder_len =
        (uint16_t)strlen(placeholder);
    test_images[test_image_count].hidden = false;
    snprintf(test_images[test_image_count].path,
             sizeof(test_images[0].path), "images/pic.jpg");
    ++test_image_count;
    return offset;
}

/* Same placeholder, classified hidden at extraction
 * (GIF/SVG/WebP/external/interlaced PNG). */
static uint32_t chapter_add_hidden_image(const char *alt)
{
    uint32_t offset = chapter_add_image(alt);

    test_images[test_image_count - 1].hidden = true;
    test_images[test_image_count - 1].path[0] = '\0';
    return offset;
}

static void add_lines(int count, const char *line)
{
    int i;

    for(i = 0; i < count; ++i) {
        chapter_add(line);
        chapter_add("\n");
    }
}

struct page_result {
    char text[2048];
    uint32_t next;
    struct crazypod_book_page_image image;
};

static bool read_page(uint32_t offset,
                      struct page_result *result)
{
    memset(result, 0, sizeof(*result));
    return crazypod_book_read_page_ex(
        0, offset, result->text, sizeof(result->text),
        &result->next, &result->image);
}

/* Paginate the whole chapter forward, then check that
 * previous_pages from the end reconstructs the same
 * page starts in reverse. Returns the page count. */
static int paginate_all(uint32_t *starts, int capacity)
{
    uint32_t offset = 0;
    int count = 0;
    int guard;

    for(guard = 0; guard < 100; ++guard) {
        struct page_result page;

        assert(count < capacity);
        starts[count++] = offset;
        assert(read_page(offset, &page));
        if(page.next >= chapter_text_size ||
           page.next <= offset)
            break;
        offset = page.next;
    }
    if(count > 1) {
        uint32_t previous[64];
        int found = 0;
        int i;

        assert(crazypod_book_previous_pages(
            0, starts[count - 1], previous, 64, &found));
        assert(found == count - 1);
        for(i = 0; i < found; ++i)
            assert(previous[i] == starts[i]);
    }
    return count;
}

int main(void)
{
    struct page_result page;
    uint32_t starts[64];
    uint32_t image_offset;
    int pages;
    int i;

    memset(books, 0, sizeof(books));
    book_count = 1;
    snprintf(books[0].path, sizeof(books[0].path),
             "/Books/Test.epub");
    books[0].format = CRAZYPOD_BOOK_EPUB;
    books[0].content_size = CRAZYPOD_EPUB_CHAPTER_STRIDE;
    books[0].size = 100000;
    active_epub_index = 0;
    persisted.font_size = 1; /* default: 10 lines, block 6 */

    /* Image after two lines: fits with the block
     * (2 + 6 = 8 of 10 lines), two following lines
     * start below it on the same page, and the
     * placeholder is the caption. */
    chapter_reset();
    add_lines(2, "before");
    image_offset = chapter_add_image("A map");
    chapter_add("\n");
    add_lines(3, "after");
    assert(read_page(0, &page));
    assert(page.image.present);
    assert(page.image.offset == image_offset);
    assert(page.image.pre_lines == 2);
    assert(page.image.block_lines == 6);
    assert(strncmp(page.text + page.image.text_before,
                   "[\xe5\x9b\xbe\xef\xbc\x9a" "A map]",
                   page.image.placeholder_len) == 0);
    assert(strstr(page.text, "after") != NULL);
    /* Placeholder + its newline + "after\nafter". */
    assert(page.next == image_offset +
           page.image.placeholder_len + 1 + 11);
    assert(read_page(page.next, &page));
    assert(!page.image.present);
    assert(strstr(page.text, "after") != NULL);
    pages = paginate_all(starts, 64);
    assert(pages == 2);

    /* Image too low on the page: pushed whole to the
     * next page, which then starts at the placeholder. */
    chapter_reset();
    add_lines(5, "before");
    image_offset = chapter_add_image("Late");
    chapter_add("\n");
    add_lines(1, "after");
    assert(read_page(0, &page));
    assert(!page.image.present);
    assert(page.next == image_offset);
    assert(read_page(page.next, &page));
    assert(page.image.present);
    assert(page.image.pre_lines == 0);
    assert(page.image.text_before == 0);
    pages = paginate_all(starts, 64);
    assert(pages == 2);
    assert(starts[1] == image_offset);

    /* Two images: one block per page even when both
     * would fit the line budget. */
    chapter_reset();
    chapter_add_image("One");
    chapter_add("\n");
    image_offset = chapter_add_image("Two");
    chapter_add("\n");
    add_lines(1, "tail");
    assert(read_page(0, &page));
    assert(page.image.present);
    assert(page.next == image_offset);
    assert(read_page(page.next, &page));
    assert(page.image.present);
    assert(page.image.offset == image_offset);
    pages = paginate_all(starts, 64);
    assert(pages == 2);

    /* Inline image mid-sentence: text before it counts
     * its line, following text resumes below the
     * block. */
    chapter_reset();
    chapter_add("see ");
    image_offset = chapter_add_image("inline");
    chapter_add(" here\n");
    add_lines(1, "next");
    assert(read_page(0, &page));
    assert(page.image.present);
    assert(page.image.pre_lines == 1);
    assert(page.image.text_before == 4);
    /* 1 + 6 block + " here" and "next" lines fit. */
    assert(strstr(page.text, "here") != NULL);
    assert(strstr(page.text, "next") != NULL);

    /* No images: pagination is the plain line model,
     * ten lines to a page at the default font. */
    chapter_reset();
    add_lines(25, "plain");
    pages = paginate_all(starts, 64);
    assert(pages == 3);
    assert(read_page(0, &page));
    assert(!page.image.present);
    /* Ten lines of text; the tenth line's newline
     * already belongs to the next page. */
    assert(page.next == 9 * 6 + 5);

    /* Progress percent advances across an image page
     * and stays monotonic over every page start. */
    chapter_reset();
    add_lines(2, "before");
    chapter_add_image("A map");
    chapter_add("\n");
    add_lines(30, "after");
    pages = paginate_all(starts, 64);
    {
        int last = -1;

        learn_chapter_weight(
            0, 0, (uint32_t)chapter_text_size);
        for(i = 0; i < pages; ++i) {
            int percent = crazypod_book_progress_percent(
                0, starts[i]);

            assert(percent >= last);
            last = percent;
        }
        assert(last > 0);
    }

    /* Small and large fonts reserve their own block
     * sizes and still round-trip. */
    for(i = 0; i < 3; ++i) {
        persisted.font_size = (uint32_t)i;
        chapter_reset();
        add_lines(1, "before");
        chapter_add_image("Sized");
        chapter_add("\n");
        add_lines(20, "after");
        assert(read_page(0, &page));
        assert(page.image.present);
        assert(page.image.block_lines ==
               crazypod_reader_image_block_lines(i));
        pages = paginate_all(starts, 64);
        assert(pages >= 2);
    }
    persisted.font_size = 1;

    /* Hidden illustration between lines: no block, no
     * "[图]" text, no blank line where it stood, and
     * the figcaption paragraph after it stays. */
    chapter_reset();
    add_lines(2, "before");
    chapter_add_hidden_image("Animated");
    chapter_add("\n");
    add_lines(1, "caption text");
    add_lines(2, "after");
    assert(read_page(0, &page));
    assert(!page.image.present);
    assert(strstr(page.text, "[\xe5\x9b\xbe") == NULL);
    assert(strcmp(page.text,
                  "before\nbefore\ncaption text\n"
                  "after\nafter\n") == 0);
    assert(page.next >= chapter_text_size);
    pages = paginate_all(starts, 64);
    assert(pages == 1);

    /* Hidden at the chapter start and inline: the
     * surrounding sentence closes up. */
    chapter_reset();
    chapter_add_hidden_image("");
    chapter_add("\n");
    chapter_add("see ");
    chapter_add_hidden_image("inline");
    chapter_add(" here\n");
    add_lines(1, "next");
    assert(read_page(0, &page));
    assert(!page.image.present);
    assert(strcmp(page.text, "see  here\nnext\n") == 0);
    assert(page.next >= chapter_text_size);

    /* Hidden beside a visible image: the visible one
     * still gets its block on the same page, the
     * hidden one leaves nothing behind. */
    chapter_reset();
    add_lines(1, "before");
    chapter_add_hidden_image("Vector");
    chapter_add("\n");
    image_offset = chapter_add_image("Photo");
    chapter_add("\n");
    add_lines(1, "after");
    assert(read_page(0, &page));
    assert(page.image.present);
    assert(page.image.offset == image_offset);
    assert(page.image.pre_lines == 1);
    assert(strstr(page.text, "Vector") == NULL);
    assert(strstr(page.text, "after") != NULL);
    pages = paginate_all(starts, 64);
    assert(pages == 1);

    /* A chapter of only hidden images and captions
     * paginates as plain text and round-trips. */
    chapter_reset();
    for(i = 0; i < 6; ++i) {
        add_lines(3, "body");
        chapter_add_hidden_image("Plate");
        chapter_add("\n");
        add_lines(1, "caption");
    }
    pages = paginate_all(starts, 64);
    assert(pages == 3);
    assert(read_page(0, &page));
    assert(strstr(page.text, "[\xe5\x9b\xbe") == NULL);
    assert(strstr(page.text, "caption") != NULL);
    printf("hidden images: skipped, caption kept, "
           "pages=%d round-trip ok\n", pages);

    printf("book pagination image tests passed\n");
    return 0;
}

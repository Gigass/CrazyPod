#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const char *crazypod_l10n_text(const char *text)
{
    return text;
}

#include "../apps/crazypod/crazypod_epub.c"

static bool write_exact(int fd, const void *buffer, size_t size)
{
    const unsigned char *cursor = buffer;

    while(size > 0) {
        ssize_t count = write(fd, cursor, size);

        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

static int progress_calls;
static int progress_last;

static void test_progress_callback(int percent, const char *stage,
                                   void *context)
{
    int *saw_stage = context;

    progress_calls++;
    progress_last = percent;
    if(stage != NULL && stage[0] != '\0')
        *saw_stage = 1;
}

static bool test_remove_tree(const char *root)
{
    char directory[MAX_PATH];
    char nested[MAX_PATH];
    char path[MAX_PATH];
    int fd;
    int i;

    if(snprintf(directory, sizeof(directory),
                "%s/.remove-tree-test", root) >=
       (int)sizeof(directory) ||
       snprintf(nested, sizeof(nested),
                "%s/nested", directory) >=
       (int)sizeof(nested))
        return false;
    mkdir(directory);
    mkdir(nested);
    for(i = 0; i < 32; ++i) {
        if(snprintf(path, sizeof(path), "%s/item-%02d", directory, i) >=
           (int)sizeof(path))
            return false;
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if(fd < 0 || !write_exact(fd, "x", 1)) {
            if(fd >= 0)
                close(fd);
            return false;
        }
        close(fd);
    }
    if(snprintf(path, sizeof(path), "%s/item", nested) >=
       (int)sizeof(path))
        return false;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0 || !write_exact(fd, "nested", 6)) {
        if(fd >= 0)
            close(fd);
        return false;
    }
    close(fd);
    return crazypod_epub_extraction_remove_tree(directory) &&
        !file_exists(directory);
}

static bool test_html_layout(const char *root)
{
    static const char source[] =
        "<html><head><title>Hidden title</title>"
        "<style>hidden css</style></head><body>"
        "<h1>Chapter &amp; One</h1>"
        "<p> First   paragraph. </p>"
        "<script>hidden script</script>"
        "<section><p>Second<br/>line.</p>"
        "<ul><li>Alpha</li><li>Beta</li></ul></section>"
        "</body></html>";
    static const char expected[] =
        "Chapter & One\nFirst paragraph.\nSecond\nline.\nAlpha\nBeta";
    char input_path[MAX_PATH];
    char output_path[MAX_PATH];
    char output[256];
    ssize_t count;
    int input;
    int result;

    if(snprintf(input_path, sizeof(input_path),
                "%s/.layout-test.xhtml", root) >=
       (int)sizeof(input_path) ||
       snprintf(output_path, sizeof(output_path),
                "%s/.layout-test.txt", root) >=
       (int)sizeof(output_path))
        return false;
    input = open(input_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(input < 0 || !write_exact(input, source, sizeof(source) - 1)) {
        if(input >= 0)
            close(input);
        return false;
    }
    close(input);
    result = open(output_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(result < 0 ||
       !crazypod_epub_html_append_text(input_path, result,
                                      false, NULL)) {
        if(result >= 0)
            close(result);
        remove(input_path);
        return false;
    }
    close(result);
    result = open(output_path, O_RDONLY);
    if(result < 0) {
        remove(input_path);
        return false;
    }
    count = read(result, output, sizeof(output) - 1);
    close(result);
    remove(input_path);
    remove(output_path);
    if(count < 0)
        return false;
    output[count] = '\0';
    return strcmp(output, expected) == 0;
}

static bool test_directory_book(const char *root, const char *book)
{
    char title[96];
    char author[96];
    char cover[MAX_PATH];
    char text_path[MAX_PATH];
    char chapter[MAX_PATH];
    char plain[MAX_PATH];
    char empty_book[MAX_PATH];
    uint32_t text_size = 0;

    if(snprintf(chapter, sizeof(chapter),
                "%s/OEBPS/chapter1.xhtml", book) >=
       (int)sizeof(chapter) ||
       snprintf(plain, sizeof(plain),
                "%s/.plain-directory", root) >=
       (int)sizeof(plain) ||
       snprintf(empty_book, sizeof(empty_book),
                "%s/.empty.epub", root) >=
       (int)sizeof(empty_book))
        return false;
    mkdir(plain);
    mkdir(empty_book);
    if(!crazypod_epub_directory_is_book(book) ||
       crazypod_epub_directory_is_book(plain) ||
       crazypod_epub_directory_is_book(empty_book) ||
       crazypod_epub_directory_is_book(chapter))
        return false;
    if(!crazypod_epub_probe(
           book, 0, 0, title, sizeof(title),
           author, sizeof(author), cover, sizeof(cover)) ||
       title[0] == '\0' ||
       (cover[0] != '\0' && !file_exists(cover)))
        return false;
    if(!crazypod_epub_prepare(
           book, 0, 0, text_path, sizeof(text_path),
           &text_size) ||
       text_size == 0 ||
       crazypod_epub_chapter_count() != 2)
        return false;
    /* Lazy: prepare must not extract chapter text yet;
     * ensure_range extracts the first pages on demand. */
    if(crazypod_epub_background_pending() != true ||
       !crazypod_epub_ensure_range(0, 20 * 1024))
        return false;
    {
        char chapter_text[MAX_PATH];
        uint32_t chapter_size = 0;

        if(!crazypod_epub_ensure_chapter(
               0, chapter_text, sizeof(chapter_text),
               &chapter_size) ||
           chapter_size == 0 || !file_exists(chapter_text))
            return false;
    }
    while(crazypod_epub_background_step())
        ;
    if(crazypod_epub_background_pending())
        return false;
    /* Reading must never delete the user's book folder. */
    return file_exists(chapter) &&
        crazypod_epub_directory_is_book(book);
}

/* Background extraction must stay inside the anchored
 * window (current chapter + 8), not scan a 301-chapter
 * book end to end competing with page turns. */
static bool test_background_window(const char *root)
{
    int slices = 0;

    snprintf(prepared_chapter_dir,
             sizeof(prepared_chapter_dir),
             "%s/.crazypod-window-chapters", root);
    mkdir(prepared_chapter_dir);
    epub_chapter_count = 301;
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    memset(chapter_text_sizes, 0, sizeof(chapter_text_sizes));
    background_cursor = 0;
    background_anchor = 0;
    prepared_is_directory = true;
    prepared_valid = true;
    crazypod_epub_background_anchor(
        100u * CRAZYPOD_EPUB_CHAPTER_STRIDE);
    if(background_cursor != 100 ||
       !crazypod_epub_background_pending())
        return false;
    while(crazypod_epub_background_pending()) {
        (void)crazypod_epub_background_step();
        if(++slices > 301)
            return false;
    }
    /* Exactly the 9 window chapters were touched. */
    if(slices != 9 || background_cursor != 109 ||
       chapter_extracted[109] || chapter_extracted[200] ||
       chapter_extracted[0])
        return false;
    printf("background_window_slices=%d cursor=%d\n",
           slices, background_cursor);
    /* Advancing the anchor reopens a fresh window. */
    crazypod_epub_background_anchor(
        200u * CRAZYPOD_EPUB_CHAPTER_STRIDE);
    slices = 0;
    while(crazypod_epub_background_pending()) {
        (void)crazypod_epub_background_step();
        if(++slices > 301)
            return false;
    }
    if(slices != 9 || background_cursor != 209)
        return false;
    prepared_valid = false;
    epub_chapter_count = 0;
    background_cursor = 0;
    background_anchor = 0;
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    return true;
}

int main(int argc, char **argv)
{
    char opf_path[MAX_PATH];
    char output_path[MAX_PATH];
    off_t output_size;
    int i;

    if(argc < 2 || argc > 4) {
        fprintf(stderr,
                "usage: %s EXTRACTED_EPUB_ROOT [EPUB_ARCHIVE]"
                " [DIRECTORY_BOOK.epub]\n",
                argv[0]);
        return 2;
    }
    if(!test_background_window(argv[1])) {
        fprintf(stderr, "background window failed\n");
        return 1;
    }
    if(!test_remove_tree(argv[1])) {
        fprintf(stderr, "safe temporary tree cleanup failed\n");
        return 1;
    }
    if(!test_html_layout(argv[1])) {
        fprintf(stderr, "HTML reading layout failed\n");
        return 1;
    }
    if(snprintf(output_path, sizeof(output_path),
                "%s/.crazypod-test.txt", argv[1]) >=
       (int)sizeof(output_path))
        return 2;
    if(!parse_container(argv[1], opf_path, sizeof(opf_path))) {
        fprintf(stderr, "container parse failed\n");
        return 1;
    }
    prepared_is_directory = true;
    if(!parse_spine(argv[1], opf_path)) {
        fprintf(stderr, "package/spine parse failed\n");
        return 1;
    }
    output_size = 0;
    {
        int chapter;

        snprintf(prepared_chapter_dir,
                 sizeof(prepared_chapter_dir),
                 "%s/.crazypod-chapters", argv[1]);
        mkdir(prepared_chapter_dir);
        prepared_valid = true;
        for(chapter = 0; chapter < epub_chapter_count;
             ++chapter) {
            uint32_t chapter_size = 0;

            if(crazypod_epub_ensure_chapter(
                   chapter, output_path, sizeof(output_path),
                   &chapter_size))
                output_size += chapter_size;
        }
        prepared_valid = false;
    }
    if(output_size <= 0 || epub_chapter_count <= 0) {
        fprintf(stderr, "empty reading output\n");
        return 1;
    }

    printf("title=%s\n", epub_title);
    printf("author=%s\n", epub_author);
    printf("cover=%s\n", epub_cover_source);
    printf("chapters=%d\n", epub_chapter_count);
    printf("text_bytes=%lld\n", (long long)output_size);
    for(i = 0; i < epub_chapter_count && i < 5; ++i)
        printf("chapter[%d]=%s\n", i, epub_chapters[i].title);

    if(argc >= 3) {
        struct stat source;
        char probe_title[96];
        char probe_author[96];
        char probe_cover[MAX_PATH];
        char cached_text[MAX_PATH];
        char resolved_text[MAX_PATH];
        uint32_t cached_text_size = 0;
        int saw_stage = 0;

        if(stat(argv[2], &source) != 0 ||
           !crazypod_epub_probe(
               argv[2], (uint32_t)source.st_size,
               (uint32_t)source.st_mtime,
               probe_title, sizeof(probe_title),
               probe_author, sizeof(probe_author),
               probe_cover, sizeof(probe_cover)) ||
           probe_title[0] == '\0' ||
           (probe_cover[0] != '\0' &&
            !file_exists(probe_cover))) {
            fprintf(stderr, "selective metadata probe failed\n");
            return 1;
        }
        printf("probe_title=%s\n", probe_title);
        printf("probe_author=%s\n", probe_author);
        printf("probe_cover=%s\n", probe_cover);
        crazypod_epub_set_progress_callback(
            test_progress_callback, &saw_stage);
        if(!crazypod_epub_prepare(
               argv[2], (uint32_t)source.st_size,
               (uint32_t)source.st_mtime,
               cached_text, sizeof(cached_text),
               &cached_text_size) ||
           cached_text_size == 0 ||
           progress_calls == 0 ||
           progress_last != 100 ||
           !saw_stage) {
            fprintf(stderr, "selective reading cache failed\n");
            return 1;
        }
        if(!crazypod_epub_ensure_range(0, 20 * 1024)) {
            fprintf(stderr, "first pages extraction failed\n");
            return 1;
        }
        while(crazypod_epub_background_step())
            ;
        crazypod_epub_text_path(
            argv[2], resolved_text, sizeof(resolved_text));
        if(strcmp(cached_text, resolved_text) != 0) {
            fprintf(stderr, "cached text path mismatch\n");
            return 1;
        }
        progress_calls = 0;
        progress_last = 0;
        saw_stage = 0;
        if(!crazypod_epub_prepare(
               argv[2], (uint32_t)source.st_size,
               (uint32_t)source.st_mtime,
               cached_text, sizeof(cached_text),
               &cached_text_size) ||
           progress_calls == 0 ||
           progress_last != 100 ||
           !saw_stage) {
            fprintf(stderr, "cached reading progress failed\n");
            return 1;
        }
        crazypod_epub_set_progress_callback(NULL, NULL);
        printf("cached_text_bytes=%lu\n",
               (unsigned long)cached_text_size);
    }
    if(argc == 4) {
        if(!test_directory_book(argv[1], argv[3])) {
            fprintf(stderr, "directory book failed\n");
            return 1;
        }
        printf("directory_book=ok\n");
    }
    return 0;
}

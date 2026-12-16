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

static bool html_extract(const char *root, const char *source,
                         char *output, size_t size)
{
    char input_path[MAX_PATH];
    char output_path[MAX_PATH];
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
    if(input < 0 ||
       !write_exact(input, source, strlen(source))) {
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
    count = read(result, output, size - 1);
    close(result);
    remove(input_path);
    remove(output_path);
    if(count < 0)
        return false;
    output[count] = '\0';
    return true;
}

#define FW "\xe3\x80\x80" /* full-width space U+3000 */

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
        "Chapter & One\n" FW FW "First paragraph.\n"
        FW FW "Second\nline.\n"
        "\xe2\x80\xa2 Alpha\n\xe2\x80\xa2 Beta";
    char output[256];

    return html_extract(root, source, output,
                        sizeof(output)) &&
        strcmp(output, expected) == 0;
}

/* Text-level content that used to be dropped or
 * mangled: named entities, bare ampersands, table
 * cells, list markers, quotes, scene breaks, image
 * placeholders and ruby guides. */
static bool test_html_content(const char *root)
{
    static const struct {
        const char *source;
        const char *expected;
    } cases[] = {
        { "<p>&ldquo;Hi&rsquo;s&rdquo; &mdash; a&middot;b"
          " &copy; &frac12; &star; &larr;&rarr;"
          " Tom &amp; Jerry &unknown;</p>",
          FW FW "\xe2\x80\x9cHi\xe2\x80\x99s\xe2\x80\x9d"
          " \xe2\x80\x94 a\xc2\xb7" "b \xc2\xa9 \xc2\xbd"
          " \xe2\x98\x86 \xe2\x86\x90\xe2\x86\x92"
          " Tom & Jerry ?" },
        { "<p>Tom & Jerry; Spike &amp no semi; end &</p>"
          "<p>R&D dept; ok</p>",
          FW FW "Tom & Jerry; Spike &amp no semi; end &\n"
          FW FW "R&D dept; ok" },
        { "<table><tr><th>Name</th><th>Age</th></tr>"
          "<tr><td>Ann</td><td>3</td></tr>"
          "<tr><td>Bob</td><td></td><td>x</td></tr>"
          "<tr><td>a</td><td><p>cell</p></td></tr>"
          "</table>",
          "Name | Age\nAnn | 3\nBob | x\na | cell" },
        { "<ol start=\"3\"><li>three</li>"
          "<li>four<ul><li>sub</li><li>sub2</li></ul></li>"
          "<li value=\"9\">nine</li><li>ten</li></ol>",
          "3. three\n4. four\n" FW "\xe2\x80\xa2 sub\n"
          FW "\xe2\x80\xa2 sub2\n9. nine\n10. ten" },
        { "<p>Before.</p>"
          "<blockquote><p>Quoted.</p></blockquote><hr/>"
          "<p><img src=\"a.jpg\""
          " alt=\"A &quot;map&quot;\"/></p>"
          "<p><img src=\"b.jpg\"/></p>"
          "<p><ruby>\xe6\xbc\xa2<rt>\xe3\x81\x8b\xe3\x82\x93"
          "</rt>\xe5\xad\x97<rp>(</rp>"
          "<rt>\xe3\x81\x98</rt><rp>)</rp></ruby>end</p>"
          "<h2>Next</h2><p>After.</p>",
          FW FW "Before.\n" FW FW FW FW "Quoted.\n***\n"
          FW FW "[\xe5\x9b\xbe\xef\xbc\x9a"
          "A \"map\"]\n"
          FW FW "[\xe5\x9b\xbe]\n"
          FW FW "\xe6\xbc\xa2\xe5\xad\x97" "end\n\n"
          "Next\n" FW FW "After." },
        { "<p></p><ul><li></li><li>Only</li></ul>"
          "<p>Tail</p>",
          "\xe2\x80\xa2 Only\n" FW FW "Tail" },
        { "<p>see <img alt=\"  a   b  \"/> here</p>"
          "<dl><dt>Term</dt><dd>Def</dd></dl>",
          FW FW "see [\xe5\x9b\xbe\xef\xbc\x9a" "a b]"
          " here\nTerm\n" FW FW "Def" }
    };
    char output[512];
    size_t i;

    for(i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if(!html_extract(root, cases[i].source, output,
                         sizeof(output)) ||
           strcmp(output, cases[i].expected) != 0) {
            fprintf(stderr,
                    "HTML content case %lu failed:\n"
                    " got: %s\nwant: %s\n",
                    (unsigned long)i, output,
                    cases[i].expected);
            return false;
        }
    }
    return true;
}

struct collected_image {
    uint32_t offset;
    char href[256];
    char alt[96];
};

static struct collected_image collected_images[8];
static int collected_image_count;

static void collect_image(uint32_t offset, const char *href,
                          const char *alt, void *context)
{
    (void)context;
    if(collected_image_count >= 8)
        return;
    collected_images[collected_image_count].offset = offset;
    snprintf(collected_images[collected_image_count].href,
             sizeof(collected_images[0].href), "%s", href);
    snprintf(collected_images[collected_image_count].alt,
             sizeof(collected_images[0].alt), "%s", alt);
    ++collected_image_count;
}

/* Embedded illustrations: the placeholder text is
 * unchanged, and each image reports the placeholder's
 * exact byte offset plus its href/alt -- including
 * SVG-wrapped <image> (xlink:href and href), whose
 * other SVG text must not leak into the chapter. */
static bool test_html_images(const char *root)
{
    char input_path[MAX_PATH];
    char output_path[MAX_PATH];
    char output[1024];
    const char *source =
        "<p>Before.</p>"
        "<p><img src=\"images/map.jpg\" alt=\"A map\"/></p>"
        "<p>see <img src='../shared/icon.png'/> here</p>"
        "<svg><title>Hidden title</title>"
        "<image xlink:href=\"images/plate.jpg\" "
        "width=\"100\"/></svg>"
        "<svg><image href=\"images/plate2.png\"/></svg>"
        "<p><img src=\"https://example.com/x.jpg\" "
        "alt=\"External\"/></p>"
        "<p>After.</p>";
    int input;
    int result;
    ssize_t count;
    int i;

    if(snprintf(input_path, sizeof(input_path),
                "%s/.image-test.xhtml", root) >=
           (int)sizeof(input_path) ||
       snprintf(output_path, sizeof(output_path),
                "%s/.image-test.txt", root) >=
           (int)sizeof(output_path))
        return false;
    input = open(input_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(input < 0 ||
       !write_exact(input, source, strlen(source))) {
        if(input >= 0)
            close(input);
        return false;
    }
    close(input);
    result = open(output_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    collected_image_count = 0;
    if(result < 0 ||
       !crazypod_epub_html_append_text_ex(
           input_path, result, false, NULL,
           collect_image, NULL)) {
        if(result >= 0)
            close(result);
        return false;
    }
    close(result);
    result = open(output_path, O_RDONLY);
    if(result < 0)
        return false;
    count = read(result, output, sizeof(output) - 1);
    close(result);
    remove(input_path);
    remove(output_path);
    if(count <= 0)
        return false;
    output[count] = '\0';
    if(strstr(output, "Hidden") != NULL ||
       collected_image_count != 5)
        return false;
    {
        static const char *const hrefs[5] = {
            "images/map.jpg", "../shared/icon.png",
            "images/plate.jpg", "images/plate2.png",
            "https://example.com/x.jpg"
        };
        static const char *const alts[5] = {
            "A map", "", "", "", "External"
        };

        for(i = 0; i < 5; ++i) {
            uint32_t offset = collected_images[i].offset;

            if(strcmp(collected_images[i].href, hrefs[i]) != 0 ||
               strcmp(collected_images[i].alt, alts[i]) != 0 ||
               offset + 4 > (uint32_t)count ||
               memcmp(output + offset,
                      "[\xe5\x9b\xbe", 4) != 0)
                return false;
        }
    }
    return true;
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
    {
        /* The chapter illustration landed in the
         * sidecar with its package-relative path, and
         * resolves to the file inside the directory
         * book (read in place, never copied). */
        const struct crazypod_epub_image *images = NULL;
        char image_path[MAX_PATH];
        int image_count = crazypod_epub_chapter_images(
            0, &images);

        if(image_count != 1 ||
           strcmp(images[0].path, "OEBPS/pic.png") != 0 ||
           !crazypod_epub_image_file(
               images[0].path, image_path,
               sizeof(image_path)) ||
           !file_exists(image_path))
            return false;
    }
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
    if(!test_html_content(argv[1])) {
        fprintf(stderr, "HTML content extraction failed\n");
        return 1;
    }
    if(!test_html_images(argv[1])) {
        fprintf(stderr, "HTML image extraction failed\n");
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
        {
            /* Every reported illustration resolves to a
             * real file, extracted from the archive on
             * demand for zip books. */
            int chapter;
            int total_images = 0;

            for(chapter = 0;
                chapter < crazypod_epub_chapter_count();
                ++chapter) {
                const struct crazypod_epub_image *images =
                    NULL;
                int image_count =
                    crazypod_epub_chapter_images(
                        chapter, &images);
                int i;

                for(i = 0; i < image_count; ++i) {
                    char image_path[MAX_PATH];

                    ++total_images;
                    if(!crazypod_epub_image_file(
                           images[i].path, image_path,
                           sizeof(image_path)) ||
                       !file_exists(image_path)) {
                        fprintf(stderr,
                                "image file missing: %s\n",
                                images[i].path);
                        return 1;
                    }
                }
            }
            printf("chapter_images=%d\n", total_images);
            if(strstr(probe_title, "Fixture") != NULL &&
               total_images != 1) {
                fprintf(stderr,
                        "fixture image count %d != 1\n",
                        total_images);
                return 1;
            }
        }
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

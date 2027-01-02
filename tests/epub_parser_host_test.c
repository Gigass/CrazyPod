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
       !crazypod_epub_html_append_text_ex(
           input_path, result, false, NULL, NULL, NULL)) {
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
        { "<p>before<!-- hidden > comment -->after</p>",
          FW FW "beforeafter" },
        { "<p><img src=\"a.jpg\" alt=\"a > b\"/></p>",
          FW FW "[\xe5\x9b\xbe\xef\xbc\x9a" "a > b]" },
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
        "<p><img alt=\"No source\"/></p>"
        "<p><img src=\"//example.com/y.jpg\" "
        "alt=\"Protocol relative\"/></p>"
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
       collected_image_count != 7)
        return false;
    {
        /* A source-less img reports an empty href so
         * extraction can hide its placeholder. */
        static const char *const hrefs[7] = {
            "images/map.jpg", "../shared/icon.png",
            "images/plate.jpg", "images/plate2.png",
            "https://example.com/x.jpg", "",
            "//example.com/y.jpg"
        };
        static const char *const alts[7] = {
            "A map", "", "", "", "External",
            "No source", "Protocol relative"
        };

        for(i = 0; i < 7; ++i) {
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
           author, sizeof(author)) ||
       title[0] == '\0')
        return false;
    if(!crazypod_epub_prepare(
           book, 0, 0, text_path, sizeof(text_path),
           &text_size) ||
       text_size == 0 ||
       crazypod_epub_chapter_count() != 2)
        return false;
    /* Lazy: prepare must not extract chapter text yet;
     * first-pages slices extract it on demand. */
    if(crazypod_epub_background_pending() != true)
        return false;
    {
        uint32_t ready = 0;
        bool done = false;

        while(!done) {
            if(!crazypod_epub_first_pages_step(
                   0, 2048, &ready, &done))
                return false;
        }
    }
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

        if(image_count != 1 || images[0].hidden ||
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

/* Navigation titles: the first TOC entry for a
 * chapter file is its title; later subsection entries
 * for the same file must not overwrite it. Attribute
 * values may contain '>' without ending the tag. */
static bool test_navigation_titles(const char *root)
{
    char navigation_path[MAX_PATH];

    if(snprintf(navigation_path, sizeof(navigation_path),
                "%s/OEBPS/toc.ncx", root) >=
           (int)sizeof(navigation_path) ||
       snprintf(chapter_paths[0], sizeof(chapter_paths[0]),
                "%s/OEBPS/chapter1.xhtml", root) >=
           (int)sizeof(chapter_paths[0]))
        return false;
    epub_chapter_count = 1;
    memset(epub_chapters, 0, sizeof(epub_chapters));
    memset(chapter_title_from_navigation, 0,
           sizeof(chapter_title_from_navigation));
    snprintf(epub_chapters[0].title,
             sizeof(epub_chapters[0].title), "fallback");
    navigation_chapter_hint = 0;
    snprintf(epub_xml, sizeof(epub_xml), "%s",
        "<ncx><navMap>"
        "<navPoint><navLabel><text>First</text></navLabel>"
        "<content src=\"chapter1.xhtml\"/></navPoint>"
        "<navPoint><navLabel><text>Subsection</text>"
        "</navLabel>"
        "<content src=\"chapter1.xhtml#part2\"/>"
        "</navPoint></navMap></ncx>");
    apply_navigation(root, navigation_path, false);
    if(strcmp(epub_chapters[0].title, "First") != 0)
        return false;
    if(snprintf(chapter_paths[0], sizeof(chapter_paths[0]),
                "%s/OEBPS/chapter>1.xhtml", root) >=
           (int)sizeof(chapter_paths[0]))
        return false;
    snprintf(epub_chapters[0].title,
             sizeof(epub_chapters[0].title), "fallback");
    chapter_title_from_navigation[0] = false;
    navigation_chapter_hint = 0;
    snprintf(epub_xml, sizeof(epub_xml), "%s",
        "<ncx><navMap>"
        "<navPoint><navLabel><text>Angle</text></navLabel>"
        "<content src=\"chapter>1.xhtml\"/></navPoint>"
        "</navMap></ncx>");
    apply_navigation(root, navigation_path, false);
    epub_chapter_count = 0;
    return strcmp(epub_chapters[0].title, "Angle") == 0;
}

/* A chapter whose extracted text exceeds the virtual
 * offset stride must report a capped size, so page
 * offsets never alias into the next chapter. */
static bool test_big_chapter(const char *root)
{
    char source_path[MAX_PATH];
    char text_path[MAX_PATH];
    uint32_t chapter_size = 0;
    int fd;
    int i;
    bool ok;

    if(snprintf(source_path, sizeof(source_path),
                "%s/.big-chapter.xhtml", root) >=
           (int)sizeof(source_path) ||
       snprintf(prepared_chapter_dir,
                sizeof(prepared_chapter_dir),
                "%s/.big-chapters", root) >=
           (int)sizeof(prepared_chapter_dir) ||
       snprintf(prepared_path, sizeof(prepared_path),
                "%s", root) >= (int)sizeof(prepared_path) ||
       snprintf(chapter_paths[0], sizeof(chapter_paths[0]),
                "%s", source_path) >=
           (int)sizeof(chapter_paths[0]))
        return false;
    mkdir(prepared_chapter_dir);
    fd = open(source_path, O_WRONLY | O_CREAT | O_TRUNC,
              0666);
    if(fd < 0 || !write_exact(fd, "<p>", 3))
        return false;
    for(i = 0; i < 600; ++i) {
        static char block[8192];

        memset(block, 'a', sizeof(block));
        if(!write_exact(fd, block, sizeof(block))) {
            close(fd);
            return false;
        }
    }
    if(!write_exact(fd, "</p>", 4)) {
        close(fd);
        return false;
    }
    close(fd);
    epub_chapter_count = 1;
    chapter_extracted[0] = false;
    chapter_text_sizes[0] = 0;
    prepared_is_directory = true;
    prepared_valid = true;
    ok = crazypod_epub_ensure_chapter(
             0, text_path, sizeof(text_path),
             &chapter_size) &&
         chapter_size <= CRAZYPOD_EPUB_CHAPTER_STRIDE &&
         chapter_size > CRAZYPOD_EPUB_CHAPTER_STRIDE - 1024;
    prepared_valid = false;
    epub_chapter_count = 0;
    chapter_extracted[0] = false;
    remove(source_path);
    return ok;
}

static bool write_test_file(
    const char *path, const void *data, size_t size);

/* Background extraction must stay inside the anchored
 * window (current chapter + 1), not scan a 301-chapter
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
    /* Exactly the 2 window chapters were touched. */
    if(slices != 2 || background_cursor != 102 ||
       chapter_extracted[102] || chapter_extracted[200] ||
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
    if(slices != 2 || background_cursor != 202)
        return false;
    /* A chapter that fails background extraction is
     * skipped for this pass but not marked extracted:
     * once its file appears, the priority path must
     * really extract it instead of serving a size-0
     * cache entry forever. */
    {
        char missing_path[MAX_PATH];
        char second_path[MAX_PATH];
        char text_path[MAX_PATH];
        uint32_t chapter_size = 0;

        if(snprintf(missing_path, sizeof(missing_path),
                    "%s/.missing-chapter.xhtml", root) >=
               (int)sizeof(missing_path) ||
           snprintf(second_path, sizeof(second_path),
                    "%s/.second-chapter.xhtml", root) >=
               (int)sizeof(second_path) ||
           snprintf(prepared_path, sizeof(prepared_path),
                    "%s", root) >=
               (int)sizeof(prepared_path) ||
           snprintf(chapter_paths[0],
                    sizeof(chapter_paths[0]), "%s",
                    missing_path) >=
               (int)sizeof(chapter_paths[0]) ||
           snprintf(chapter_paths[1],
                    sizeof(chapter_paths[1]), "%s",
                    second_path) >=
               (int)sizeof(chapter_paths[1]))
            return false;
        remove(missing_path);
        if(!write_test_file(second_path, "<p>Second</p>",
                            13))
            return false;
        epub_chapter_count = 2;
        memset(chapter_extracted, 0,
               sizeof(chapter_extracted));
        memset(chapter_text_sizes, 0,
               sizeof(chapter_text_sizes));
        prepared_is_directory = true;
        prepared_valid = true;
        background_cursor = 0;
        background_anchor = 0;
        (void)crazypod_epub_background_step();
        if(chapter_extracted[0])
            return false;
        if(!write_test_file(missing_path, "<p>First</p>",
                            12) ||
           !crazypod_epub_ensure_chapter(
               0, text_path, sizeof(text_path),
               &chapter_size) ||
           chapter_size == 0 || !file_exists(text_path))
            return false;
        remove(missing_path);
        remove(second_path);
    }
    prepared_valid = false;
    epub_chapter_count = 0;
    background_cursor = 0;
    background_anchor = 0;
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    return true;
}

/* Extraction classification: only JPEG/PNG/BMP inside
 * the package stay visible; GIF/SVG/WebP/other,
 * external, protocol-relative, source-less and
 * interlaced PNG hide. An old three-column sidecar
 * derives the flag from the file name. */
static bool write_test_file(
    const char *path, const void *data, size_t size)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    bool ok = fd >= 0 && write_exact(fd, data, size);

    if(fd >= 0)
        close(fd);
    return ok;
}

/* Minimal header fixture with a real pixel size, so
 * the decorative filter sees the geometry a book
 * file would carry. */
static bool write_image_fixture(
    const char *path, int width, int height)
{
    uint8_t header[64];
    const char *dot = strrchr(path, '.');

    memset(header, 0, sizeof(header));
    if(dot != NULL &&
       crazypod_epub_ascii_equal(dot, ".png")) {
        static const uint8_t signature[8] = {
            137, 80, 78, 71, 13, 10, 26, 10
        };

        memcpy(header, signature, sizeof(signature));
        header[11] = 13;
        memcpy(header + 12, "IHDR", 4);
        header[16] = (uint8_t)(width >> 24);
        header[17] = (uint8_t)(width >> 16);
        header[18] = (uint8_t)(width >> 8);
        header[19] = (uint8_t)width;
        header[20] = (uint8_t)(height >> 24);
        header[21] = (uint8_t)(height >> 16);
        header[22] = (uint8_t)(height >> 8);
        header[23] = (uint8_t)height;
        header[24] = 8;
        header[25] = 2;
        return write_test_file(path, header, 29);
    }
    if(dot != NULL &&
       crazypod_epub_ascii_equal(dot, ".bmp")) {
        header[0] = 'B';
        header[1] = 'M';
        header[18] = (uint8_t)width;
        header[19] = (uint8_t)(width >> 8);
        header[22] = (uint8_t)height;
        header[23] = (uint8_t)(height >> 8);
        return write_test_file(path, header, 26);
    }
    /* JPEG: SOI, one APP0 segment, then SOF0. */
    header[0] = 0xff;
    header[1] = 0xd8;
    header[2] = 0xff;
    header[3] = 0xe0;
    header[5] = 16;
    header[20] = 0xff;
    header[21] = 0xc0;
    header[23] = 17;
    header[24] = 8;
    header[25] = (uint8_t)(height >> 8);
    header[26] = (uint8_t)height;
    header[27] = (uint8_t)(width >> 8);
    header[28] = (uint8_t)width;
    return write_test_file(path, header, 29);
}

static bool test_image_classification(const char *root)
{
    /* Harry Potter-shaped cases included: a chapter
     * title banner and publisher logo hide, a body
     * illustration and the map show. Offsets are the
     * placeholder position in the chapter text; near
     * zero is the chapter head. */
    static const struct {
        const char *href;
        const char *alt;
        uint32_t offset;
        int width;
        int height;
        int hidden;
    } cases[] = {
        { "images/map.jpg", "Map", 5000, 900, 600, 0 },
        { "images/anim.gif", "Anim", 5000, 900, 600, 1 },
        { "images/vec.svg", "Vec", 5000, 900, 600, 1 },
        { "images/photo.webp", "Web", 5000, 900, 600, 1 },
        { "images/plate.png", "Plate", 5000, 800, 600, 0 },
        { "images/adam.png", "Adam", 5000, 800, 600, 1 },
        { "images/scan.bmp", "Scan", 5000, 800, 600, 0 },
        { "images/upper.JPG", "Upper", 5000, 900, 600, 0 },
        { "images/noext", "Noext", 5000, 900, 600, 1 },
        { "images/odd.tiff", "Odd", 5000, 900, 600, 1 },
        { "https://example.com/x.jpg", "Ext", 5000,
          900, 600, 1 },
        { "//example.com/y.jpg", "Proto", 5000,
          900, 600, 1 },
        { "", "Nosrc", 5000, 900, 600, 1 },
        { "data:image/png;base64,xx", "Data", 5000,
          900, 600, 1 },
        { "../../escape.jpg", "Escape", 5000,
          900, 600, 1 },
        /* Decorative filter. */
        { "images/chapter01-title.jpg",
          "\xe7\xac\xac\xe4\xb8\x80\xe7\xab\xa0",
          0, 1440, 300, 1 },
        { "images/head.jpg", "", 20, 1200, 400, 1 },
        { "images/title.jpg",
          "\xe5\x93\x88\xe5\x88\xa9\xe6\xb3\xa2\xe7\x89\xb9",
          0, 1000, 250, 1 },
        { "images/publisher-logo.png", "", 100,
          400, 120, 1 },
        { "images/icon.png", "", 5000, 32, 32, 1 },
        { "images/rule.png", "", 5000, 800, 12, 1 },
        { "images/illus-hagrid.jpg",
          "\xe6\xb5\xb7\xe6\xa0\xbc\xe6\x8f\x92\xe5\x9b\xbe",
          5000, 900, 700, 0 },
        { "images/hogwarts-map.jpg",
          "\xe9\x9c\x8d\xe6\xa0\xbc\xe6\xb2\x83\xe8\x8c\xa8"
          "\xe5\x9c\xb0\xe5\x9b\xbe",
          5000, 3600, 1200, 0 },
        { "images/chapter-illus.jpg",
          "Chapter illustration", 20, 800, 600, 0 },
        { "images/scene.jpg", "", 6000, 1600, 500, 0 },
        { "images/ornament.png", "", 5000, 300, 300, 1 },
        { "images/banner.jpg",
          "\xe7\xab\xa0\xe9\xa6\x96\xe6\xa8\xaa\xe5\xb9\x85",
          100, 1440, 525, 1 },
    };
    char book_root[MAX_PATH];
    char directory[MAX_PATH];
    char path[MAX_PATH];
    char sidecar_path[MAX_PATH];
    char buffer[4096];
    struct sidecar_writer writer;
    const struct crazypod_epub_image *images = NULL;
    ssize_t count;
    int fd;
    size_t i;
    int flags[32];
    int flag_count = 0;
    const char *cursor;

    if(!crazypod_epub_image_name_supported("a/b.JPG") ||
       !crazypod_epub_image_name_supported("a.jpeg") ||
       !crazypod_epub_image_name_supported("a.png") ||
       !crazypod_epub_image_name_supported("a.bmp") ||
       crazypod_epub_image_name_supported("a.gif") ||
       crazypod_epub_image_name_supported("a.svgz") ||
       crazypod_epub_image_name_supported("a.webp") ||
       crazypod_epub_image_name_supported("a") ||
       crazypod_epub_image_name_supported("a.b/c") ||
       crazypod_epub_image_name_supported(""))
        return false;
    /* Strong names hide without a header probe;
     * weak/art names still need the geometry. */
    if(!crazypod_epub_image_name_decorative(
           "images/chapter-title.png", "") ||
       !crazypod_epub_image_name_decorative(
           "images/x.jpg", "publisher logo") ||
       crazypod_epub_image_name_decorative(
           "images/chapter-illus.jpg",
           "Chapter illustration") ||
       crazypod_epub_image_name_decorative(
           "images/map.jpg", "Map"))
        return false;
    {
        uint8_t header[29] = {
            137, 80, 78, 71, 13, 10, 26, 10,
            0, 0, 0, 13, 'I', 'H', 'D', 'R',
            0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0
        };

        if(crazypod_epub_png_header_interlaced(
               header, sizeof(header)))
            return false;
        header[28] = 1;
        if(!crazypod_epub_png_header_interlaced(
                header, sizeof(header)) ||
           crazypod_epub_png_header_interlaced(
               header, 28))
            return false;
    }

    if(snprintf(book_root, sizeof(book_root),
                "%s/.classify", root) >=
           (int)sizeof(book_root) ||
       snprintf(directory, sizeof(directory),
                "%s/OEBPS", book_root) >=
           (int)sizeof(directory))
        return false;
    mkdir(book_root);
    mkdir(directory);
    if(snprintf(path, sizeof(path), "%s/images",
                directory) >= (int)sizeof(path))
        return false;
    mkdir(path);
    for(i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if(strncmp(cases[i].href, "images/", 7) != 0)
            continue;
        if(snprintf(path, sizeof(path), "%s/%s",
                    directory, cases[i].href) >=
           (int)sizeof(path))
            return false;
        if(!write_image_fixture(path, cases[i].width,
                                cases[i].height))
            return false;
        if(strcmp(cases[i].href, "images/adam.png") == 0) {
            /* Flip the IHDR interlace byte. */
            int adam_fd = open(path, O_RDWR);
            uint8_t one = 1;

            if(adam_fd < 0 || lseek(adam_fd, 28,
                                    SEEK_SET) < 0 ||
               write(adam_fd, &one, 1) != 1)
                return false;
            close(adam_fd);
        }
    }
    if(snprintf(sidecar_path, sizeof(sidecar_path),
                "%s/sidecar.txt", book_root) >=
       (int)sizeof(sidecar_path))
        return false;
    fd = open(sidecar_path,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    memset(&writer, 0, sizeof(writer));
    writer.fd = fd;
    if(snprintf(writer.root, sizeof(writer.root), "%s",
                book_root) >= (int)sizeof(writer.root) ||
       snprintf(writer.directory,
                sizeof(writer.directory), "%s",
                directory) >=
           (int)sizeof(writer.directory) ||
       snprintf(prepared_path, sizeof(prepared_path),
                "%s", book_root) >=
           (int)sizeof(prepared_path))
        return false;
    prepared_is_directory = true;
    for(i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        sidecar_write_image(cases[i].offset,
                            cases[i].href, cases[i].alt,
                            &writer);
    close(fd);
    if(writer.failed)
        return false;
    fd = open(sidecar_path, O_RDONLY);
    if(fd < 0)
        return false;
    count = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    if(count <= 0)
        return false;
    buffer[count] = '\0';
    for(cursor = buffer; *cursor != '\0'; ++cursor) {
        if(*cursor == '\t' &&
           (cursor[1] == '0' || cursor[1] == '1') &&
           cursor[2] == '\n' && flag_count < 32)
            flags[flag_count++] = cursor[1] - '0';
    }
    if(flag_count !=
       (int)(sizeof(cases) / sizeof(cases[0])))
        return false;
    for(i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if(flags[i] != cases[i].hidden)
            return false;
    }
    {
        int hidden_count = 0;

        for(i = 0; i < sizeof(cases) / sizeof(cases[0]);
            ++i)
            hidden_count += cases[i].hidden;
        printf("image_classification_cases=%d"
               " hidden=%d\n", flag_count, hidden_count);
    }

    /* Old three-column records derive hidden from the
     * name; a fourth column wins when present. */
    if(snprintf(prepared_chapter_dir,
                sizeof(prepared_chapter_dir),
                "%s/chapters", book_root) >=
       (int)sizeof(prepared_chapter_dir))
        return false;
    mkdir(prepared_chapter_dir);
    if(snprintf(path, sizeof(path), "%s/ch000.img10",
                prepared_chapter_dir) >=
       (int)sizeof(path))
        return false;
    {
        static const char old_sidecar[] =
            "0\tOEBPS/images/map.jpg\tMap\n"
            "10\tOEBPS/images/anim.gif\tAnim\n"
            "20\tOEBPS/images/vec.svg\t\n"
            "30\t\tExternal\n"
            "40\tOEBPS/images/plate.png\tPlate\t0\n"
            "50\tOEBPS/images/map.jpg\tFake\t1\n";
        static const int expected[6] = { 0, 1, 1, 1, 0, 1 };

        if(!write_test_file(path, old_sidecar,
                            sizeof(old_sidecar) - 1))
            return false;
        prepared_valid = true;
        epub_chapter_count = 1;
        chapter_images_chapter = -1;
        if(crazypod_epub_chapter_images(0, &images) != 6)
            return false;
        for(i = 0; i < 6; ++i) {
            if(images[i].hidden != (expected[i] != 0))
                return false;
        }
        if(images[3].path[0] != '\0' ||
           images[0].placeholder_len != 11)
            return false;
    }
    prepared_valid = false;
    epub_chapter_count = 0;
    chapter_images_chapter = -1;

    return true;
}


/* Metadata record: version 10 stores only the book's
 * chapters (header + count records + checksum), and a
 * version 9 record with all 384 slots still loads --
 * with its unused tail checksum-verified -- so books
 * cached by the previous build do not re-parse. */
static bool test_cache_record(void)
{
    static struct crazypod_epub_cache_chapter chapters[2];
    static struct crazypod_epub_cache_chapter loaded_chapters[2];
    static unsigned char record[65536];
    struct crazypod_epub_cache_paths paths;
    struct crazypod_epub_cache_book book;
    struct crazypod_epub_cache_book loaded;
    struct stat info;
    size_t header_size = 16 + MAX_PATH + 8 + 96 + 96 + MAX_PATH;
    size_t chapter_size = sizeof(chapters[0]);
    size_t v10_size = header_size + 2 * chapter_size + 4;
    size_t v9_size = header_size +
        CRAZYPOD_EPUB_CHAPTER_MAX * chapter_size + 4;
    uint32_t hash = 2166136261u;
    size_t i;
    int fd;

    memset(&book, 0, sizeof(book));
    memset(chapters, 0, sizeof(chapters));
    book.text_size = 2 * CRAZYPOD_EPUB_CHAPTER_STRIDE;
    book.chapter_count = 2;
    snprintf(book.title, sizeof(book.title), "%s", "Cache Test");
    chapters[0].offset = 0;
    snprintf(chapters[0].title, sizeof(chapters[0].title),
             "%s", "One");
    chapters[1].offset = CRAZYPOD_EPUB_CHAPTER_STRIDE;
    snprintf(chapters[1].title, sizeof(chapters[1].title),
             "%s", "Two");
    crazypod_epub_cache_ensure_directory();
    crazypod_epub_cache_paths("/Books/cache-test.epub", &paths);
    if(!crazypod_epub_cache_save_book(
           "/Books/cache-test.epub", 123, 456, paths.metadata,
           &book, chapters) ||
       stat(paths.metadata, &info) != 0 ||
       (size_t)info.st_size != v10_size ||
       !crazypod_epub_cache_load_book(
           "/Books/cache-test.epub", 123, 456, paths.text,
           paths.metadata, &loaded, loaded_chapters) ||
       loaded.chapter_count != 2 ||
       strcmp(loaded.title, "Cache Test") != 0 ||
       strcmp(loaded_chapters[1].title, "Two") != 0)
        return false;
    /* Rewrite the same record in version 9 layout. */
    fd = open(paths.metadata, O_RDONLY);
    if(fd < 0 || read(fd, record, v10_size) != (ssize_t)v10_size)
        return false;
    close(fd);
    memset(record + header_size + 2 * chapter_size, 0,
           v9_size - header_size - 2 * chapter_size);
    record[4] = 9;
    record[5] = record[6] = record[7] = 0;
    for(i = 0; i < v9_size - 4; ++i) {
        hash ^= record[i];
        hash *= 16777619u;
    }
    memcpy(record + v9_size - 4, &hash, 4);
    fd = open(paths.metadata, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0 || !write_exact(fd, record, v9_size))
        return false;
    close(fd);
    memset(loaded_chapters, 0, sizeof(loaded_chapters));
    if(!crazypod_epub_cache_load_book(
           "/Books/cache-test.epub", 123, 456, paths.text,
           paths.metadata, &loaded, loaded_chapters) ||
       strcmp(loaded_chapters[0].title, "One") != 0)
        return false;
    /* A corrupted unused tail still fails the checksum. */
    record[header_size + 300] ^= 1;
    fd = open(paths.metadata, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0 || !write_exact(fd, record, v9_size))
        return false;
    close(fd);
    return !crazypod_epub_cache_load_book(
        "/Books/cache-test.epub", 123, 456, paths.text,
        paths.metadata, &loaded, loaded_chapters);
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
    if(!test_image_classification(argv[1])) {
        fprintf(stderr, "image classification failed\n");
        return 1;
    }
    if(!test_navigation_titles(argv[1])) {
        fprintf(stderr, "navigation titles failed\n");
        return 1;
    }
    if(!test_big_chapter(argv[1])) {
        fprintf(stderr, "big chapter cap failed\n");
        return 1;
    }
    if(!test_cache_record()) {
        fprintf(stderr, "cache record failed\n");
        return 1;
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
    if(!parse_spine(argv[1], opf_path, false)) {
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
    printf("chapters=%d\n", epub_chapter_count);
    printf("text_bytes=%lld\n", (long long)output_size);
    for(i = 0; i < epub_chapter_count && i < 5; ++i)
        printf("chapter[%d]=%s\n", i, epub_chapters[i].title);

    if(argc >= 3) {
        struct stat source;
        char probe_title[96];
        char probe_author[96];
        char cached_text[MAX_PATH];
        uint32_t cached_text_size = 0;
        int saw_stage = 0;

        if(stat(argv[2], &source) != 0 ||
           !crazypod_epub_probe(
               argv[2], (uint32_t)source.st_size,
               (uint32_t)source.st_mtime,
               probe_title, sizeof(probe_title),
               probe_author, sizeof(probe_author)) ||
           probe_title[0] == '\0') {
            fprintf(stderr, "selective metadata probe failed\n");
            return 1;
        }
        printf("probe_title=%s\n", probe_title);
        printf("probe_author=%s\n", probe_author);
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
        if(!crazypod_epub_ensure_chapter(
               0, NULL, 0, NULL)) {
            fprintf(stderr, "first pages extraction failed\n");
            return 1;
        }
        while(crazypod_epub_background_step())
            ;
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
            int hidden_images = 0;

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

                    if(images[i].hidden) {
                        ++hidden_images;
                        continue;
                    }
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
            printf("chapter_images=%d hidden_images=%d\n",
                   total_images, hidden_images);
            if(strstr(probe_title, "Fixture") != NULL &&
               (total_images != 1 || hidden_images != 1)) {
                fprintf(stderr,
                        "fixture images %d visible %d"
                        " hidden != 1/1\n",
                        total_images, hidden_images);
                return 1;
            }
        }
    }
    if(argc >= 3) {
        /* A book replaced at the same path (new size
         * and mtime) must not keep serving the old
         * chapter cache, which is keyed by path hash
         * alone. Poison the cached chapter, prepare
         * under the new identity, and the chapter
         * re-extracts from the package. */
        char chapter_text[MAX_PATH];
        uint32_t chapter_size = 0;
        char head[16];
        int chapter_fd;
        ssize_t head_count;
        struct stat source;

        if(stat(argv[2], &source) != 0 ||
           !crazypod_epub_offset_ready(0) ||
           crazypod_epub_offset_ready(
               (uint32_t)crazypod_epub_chapter_count() *
                   CRAZYPOD_EPUB_CHAPTER_STRIDE) ||
           !crazypod_epub_ensure_chapter(
               0, chapter_text, sizeof(chapter_text),
               &chapter_size) ||
           chapter_size == 0 ||
           !write_test_file(chapter_text, "STALE-STALE",
                            11) ||
           !crazypod_epub_prepare(
               argv[2], (uint32_t)source.st_size + 1,
               (uint32_t)source.st_mtime + 1,
               chapter_text, sizeof(chapter_text),
               &chapter_size) ||
           crazypod_epub_offset_ready(0) ||
           !crazypod_epub_ensure_chapter(
               0, chapter_text, sizeof(chapter_text),
               &chapter_size) ||
           chapter_size <= 11 ||
           !crazypod_epub_offset_ready(0))
            return 1;
        chapter_fd = open(chapter_text, O_RDONLY);
        if(chapter_fd < 0)
            return 1;
        head_count = read(chapter_fd, head, sizeof(head));
        close(chapter_fd);
        if(head_count <= 0 ||
           memcmp(head, "STALE", 5) == 0)
            return 1;
        printf("replaced book: stale chapter cache "
               "dropped\n");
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

#include "config.h"

#include "crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dir.h"
#include "file.h"
#include "crazypod_epub.h"
#include "epub/cache/crazypod_epub_cache.h"
#include "epub/extraction/crazypod_epub_extraction.h"
#include "epub/crazypod_epub_html.h"
#include "epub/crazypod_epub_navigation.h"
#include "epub/crazypod_epub_parser.h"

/* A complete-series package (e.g. all seven Harry Potter
 * volumes in one book) has a ~76 KB content.opf and over
 * 200 spine chapters, so the package buffers must hold
 * more than a single novel. */
#define EPUB_XML_SIZE 163840
#define EPUB_MANIFEST_MAX 384
#define EPUB_CHAPTER_MAX CRAZYPOD_EPUB_CHAPTER_MAX
/* Only navigation entries are pulled from the archive
 * up front (chapters and images extract one at a time
 * on demand), so the entry list needs nowhere near
 * manifest size: 16 * MAX_PATH is ~4 KiB of BSS
 * instead of ~98 KiB. */
#define EPUB_EXTRACT_MAX 16

struct epub_manifest_item {
    char id[64];
    char href[192];
    char media_type[64];
    char properties[96];
    bool readable;
    bool navigation;
};

static char epub_xml[EPUB_XML_SIZE];
/* The manifest and the navigation table overlay one
 * allocation: navigation entries are parsed only after
 * the spine is built, when the manifest has no reader
 * left (parse_navigation resolves the nav href first,
 * and the next parse_manifest reinitializes the table
 * and its index). Keeping both cost ~108 KiB of BSS
 * for tables that are never live at the same time. */
static union {
    struct epub_manifest_item manifest[EPUB_MANIFEST_MAX];
    struct crazypod_epub_navigation_entry
        navigation_entries[EPUB_CHAPTER_MAX];
} package_tables;
static int manifest_count;
static int manifest_readable_count;
/* id -> manifest index, rebuilt by parse_manifest. A
 * complete-series spine does 301 lookups; a linear scan
 * over 384 items made that ~100k string compares. */
#define EPUB_MANIFEST_INDEX_SIZE 1024
static short manifest_index[EPUB_MANIFEST_INDEX_SIZE];
static bool chapter_title_from_navigation[EPUB_CHAPTER_MAX];
static int navigation_chapter_hint;
static struct crazypod_epub_cache_chapter epub_chapters[EPUB_CHAPTER_MAX];
static int epub_chapter_count;
static struct crazypod_epub_cache_book cache_book;
static char chapter_paths[EPUB_CHAPTER_MAX][MAX_PATH];
static char epub_title[96];
static char epub_author[96];
static char epub_extract_entries[EPUB_EXTRACT_MAX][MAX_PATH];
static crazypod_epub_progress_callback epub_progress_callback;
static void *epub_progress_context;
static void report_prepare_progress(int percent, const char *stage)
{
    if(epub_progress_callback != NULL)
        epub_progress_callback(percent, stage, epub_progress_context);
}

void crazypod_epub_set_progress_callback(
    crazypod_epub_progress_callback callback, void *context)
{
    epub_progress_callback = callback;
    epub_progress_context = context;
}

static bool read_text_file(const char *path)
{
    int fd = open(path, O_RDONLY);
    ssize_t count;

    if(fd < 0)
        return false;
    count = read(fd, epub_xml, sizeof(epub_xml) - 1);
    close(fd);
    if(count <= 0)
        return false;
    epub_xml[count] = '\0';
    return true;
}

/*
 * An unpacked .epub directory (the Apple Books layout) is
 * read in place: the directory itself is the package root,
 * so no extraction step runs and nothing is ever removed
 * from the user's book folder.
 */
/*
 * Probing runs while scrolling the library, and each check
 * used to open the book directory and stat two package
 * files on the FAT disk. Cache the last book checked;
 * crazypod_epub_forget_cached_state drops it after USB.
 */
static char cached_directory_path[MAX_PATH];
static bool cached_directory_valid;
static bool cached_directory_is_book;
static uint32_t cached_directory_fingerprint;
static bool cached_fingerprint_valid;
static char prepared_path[MAX_PATH];
static uint32_t prepared_source_size;
static uint32_t prepared_source_mtime;
static bool prepared_valid;
static bool prepared_is_directory;
static char prepared_chapter_dir[MAX_PATH];
static char prepared_extract_root[MAX_PATH];
static bool chapter_extracted[EPUB_CHAPTER_MAX];
static uint32_t chapter_text_sizes[EPUB_CHAPTER_MAX];
static int background_cursor;
static int background_anchor;
static bool slice_active;
/* Parsed image sidecar of one chapter (the one being
 * read). 128 entries * 168 bytes is ~21 KiB of BSS;
 * chapters with more images keep the rest as text
 * placeholders, which pagination and rendering agree
 * on because both read this same list. */
static struct crazypod_epub_image
    chapter_images[CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER];
static int chapter_images_count;
static int chapter_images_chapter = -1;
static char chapter_images_book[MAX_PATH];
/* Background extraction only pre-reads the chapter at
 * the reading position plus the next one. Scanning
 * from chapter 0 to the end of a complete-series book
 * kept the mechanical disk busy for minutes on every
 * route, competing with page turns and list scrolling
 * for the same HDD, and even a nine-chapter window
 * extracted chapters most reading sessions never
 * reach. Chapters beyond the window extract on demand
 * (priority path) or when the anchor advances. */
#define BACKGROUND_WINDOW_CHAPTERS 2

static bool source_is_directory_book(const char *epub_path)
{
    if(cached_directory_valid &&
       strcmp(cached_directory_path, epub_path) == 0)
        return cached_directory_is_book;
    snprintf(cached_directory_path,
             sizeof(cached_directory_path), "%s", epub_path);
    cached_directory_is_book =
        crazypod_epub_extraction_directory_is_book(epub_path);
    cached_directory_valid = true;
    cached_fingerprint_valid = false;
    return cached_directory_is_book;
}

void crazypod_epub_forget_cached_state(void)
{
    cached_directory_valid = false;
    cached_fingerprint_valid = false;
    prepared_valid = false;
    background_cursor = 0;
    background_anchor = 0;
    slice_active = false;
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    chapter_images_chapter = -1;
    chapter_images_count = 0;
    crazypod_epub_cache_reset_directory();
}

static void remember_prepared(
    const char *epub_path, uint32_t source_size,
    uint32_t source_mtime)
{
    snprintf(prepared_path, sizeof(prepared_path),
             "%s", epub_path);
    prepared_source_size = source_size;
    prepared_source_mtime = source_mtime;
    prepared_valid = true;
}

static uint32_t package_file_size(const char *root, const char *name)
{
    char child[MAX_PATH];
    int fd;
    off_t size;

    if(!crazypod_epub_join_path(
           child, sizeof(child), root, name))
        return 0;
    fd = open(child, O_RDONLY);
    if(fd < 0)
        return 0;
    size = filesize(fd);
    close(fd);
    return size > 0 ? (uint32_t)size : 0;
}

/*
 * A directory reports size 0 and its mtime only moves when
 * top-level entries change, which makes a poor cache key.
 * Fingerprint directory books by their package metadata
 * size instead, so replacing the book invalidates caches.
 */
static uint32_t directory_fingerprint(const char *epub_path,
                                      uint32_t source_size)
{
    uint32_t fingerprint;

    if(cached_fingerprint_valid &&
       cached_directory_valid &&
       strcmp(cached_directory_path, epub_path) == 0)
        return cached_directory_fingerprint != 0
            ? cached_directory_fingerprint : source_size;
    fingerprint =
        package_file_size(epub_path, "OEBPS/content.opf") +
        package_file_size(epub_path, "META-INF/container.xml");
    if(cached_directory_valid &&
       strcmp(cached_directory_path, epub_path) == 0) {
        cached_directory_fingerprint = fingerprint;
        cached_fingerprint_valid = true;
    }
    return fingerprint != 0 ? fingerprint : source_size;
}

static bool parse_container(const char *root, char *opf_path,
                            size_t opf_path_size)
{
    static char container[MAX_PATH];
    static char relative[MAX_PATH];
    static char root_directory[MAX_PATH];
    const char *rootfile;
    const char *end;

    if(!crazypod_epub_join_path(container, sizeof(container), root,
                  "META-INF/container.xml") ||
       !read_text_file(container))
        return false;
    rootfile = crazypod_epub_find_start_tag(epub_xml, "rootfile");
    if(rootfile == NULL)
        return false;
    end = crazypod_epub_find_tag_end(rootfile);
    if(end == NULL ||
       !crazypod_epub_extract_attribute(rootfile, end, "full-path",
                          relative, sizeof(relative)))
        return false;
    snprintf(root_directory, sizeof(root_directory), "%s", root);
    return crazypod_epub_resolve_href(opf_path, opf_path_size, root,
                        root_directory, relative);
}

static void parse_manifest(void)
{
    const char *cursor = epub_xml;

    manifest_count = 0;
    manifest_readable_count = 0;
    while(manifest_count < EPUB_MANIFEST_MAX &&
          (cursor = crazypod_epub_find_start_tag(cursor, "item")) != NULL) {
        const char *end = crazypod_epub_find_tag_end(cursor);
        struct epub_manifest_item *item =
            &package_tables.manifest[manifest_count];
        if(end == NULL)
            break;
        memset(item, 0, sizeof(*item));
        if(crazypod_epub_extract_attribute(cursor, end, "id",
                             item->id, sizeof(item->id)) &&
           crazypod_epub_extract_attribute(cursor, end, "href",
                             item->href, sizeof(item->href))) {
            crazypod_epub_extract_attribute(cursor, end, "media-type",
                              item->media_type,
                              sizeof(item->media_type));
            crazypod_epub_extract_attribute(cursor, end, "properties",
                              item->properties,
                              sizeof(item->properties));
            item->readable =
                strstr(item->media_type, "html") != NULL ||
                strstr(item->media_type, "xhtml") != NULL;
            item->navigation =
                crazypod_epub_token_contains(item->properties, "nav") ||
                strcmp(item->media_type,
                       "application/x-dtbncx+xml") == 0;
            /*
             * Keep only what reading needs. A complete-series
             * package lists hundreds of images, fonts and
             * stylesheets; retaining them all would push the
             * later chapters out of the manifest table.
             * Chapter illustrations resolve from the chapter
             * HTML, not the manifest, and covers are not
             * displayed, so image items are dropped here.
             */
            if(item->readable || item->navigation) {
                if(item->readable)
                    ++manifest_readable_count;
                ++manifest_count;
            }
        }
        cursor = end + 1;
    }
    {
        int i;

        for(i = 0; i < EPUB_MANIFEST_INDEX_SIZE; ++i)
            manifest_index[i] = -1;
        for(i = 0; i < manifest_count; ++i) {
            uint32_t hash = crazypod_epub_cache_path_hash(
                package_tables.manifest[i].id);
            int slot = (int)(hash &
                (EPUB_MANIFEST_INDEX_SIZE - 1));

            while(manifest_index[slot] >= 0 &&
                  strcmp(package_tables.manifest[manifest_index[slot]].id,
                         package_tables.manifest[i].id) != 0)
                slot = (slot + 1) &
                    (EPUB_MANIFEST_INDEX_SIZE - 1);
            /* First entry wins, as the linear scan did. */
            if(manifest_index[slot] < 0)
                manifest_index[slot] = (short)i;
        }
    }
}

static const struct epub_manifest_item *manifest_item(const char *id)
{
    uint32_t hash;
    int slot;

    if(manifest_count == 0)
        return NULL;
    hash = crazypod_epub_cache_path_hash(id);
    slot = (int)(hash & (EPUB_MANIFEST_INDEX_SIZE - 1));

    while(manifest_index[slot] >= 0) {
        if(strcmp(package_tables.manifest[manifest_index[slot]].id, id) == 0)
            return &package_tables.manifest[manifest_index[slot]];
        slot = (slot + 1) & (EPUB_MANIFEST_INDEX_SIZE - 1);
    }
    return NULL;
}

static void chapter_title_from_href(char *title, size_t size,
                                    const char *href)
{
    const char *name = strrchr(href, '/');
    const char *dot;
    size_t length;
    size_t i;

    name = name != NULL ? name + 1 : href;
    dot = strrchr(name, '.');
    length = dot != NULL ? (size_t)(dot - name) : strlen(name);
    if(length >= size)
        length = size - 1;
    memcpy(title, name, length);
    title[length] = '\0';
    for(i = 0; i < length; ++i) {
        if(title[i] == '_' || title[i] == '-')
            title[i] = ' ';
    }
    if(title[0] == '\0')
        snprintf(title, size, "%s", CP_FMT("Chapter"));
}

static bool element_text(const char *xml, const char *local_name,
                         char *output, size_t size)
{
    const char *tag = crazypod_epub_find_start_tag(xml, local_name);
    const char *start;
    const char *end;

    if(tag == NULL || (start = crazypod_epub_find_tag_end(tag)) == NULL)
        return false;
    ++start;
    end = strchr(start, '<');
    return end != NULL &&
        crazypod_epub_html_copy_markup_text(output, size, start, end);
}

static void parse_package_details(void)
{
    epub_title[0] = '\0';
    epub_author[0] = '\0';
    element_text(epub_xml, "title",
                 epub_title, sizeof(epub_title));
    element_text(epub_xml, "creator",
                 epub_author, sizeof(epub_author));
}

static bool chapter_title_from_html(char *title, size_t size,
                                    const char *path)
{
    const char *start;
    const char *end;
    size_t output = 0;
    bool in_tag = false;
    int fd;
    ssize_t count;

    fd = open(path, O_RDONLY);
    if(fd < 0)
        return false;
    /* Reuse epub_xml (dead once the spine and navigation
     * are parsed) instead of a dedicated 4 KiB buffer;
     * the read cap is unchanged. */
    count = read(fd, epub_xml, 4095);
    close(fd);
    if(count <= 0)
        return false;
    epub_xml[count] = '\0';
    start = crazypod_epub_html_find_ascii(epub_xml, "<title");
    if(start == NULL)
        start = crazypod_epub_html_find_ascii(epub_xml, "<h1");
    if(start == NULL || (start = crazypod_epub_find_tag_end(start)) == NULL)
        return false;
    ++start;
    end = crazypod_epub_html_find_ascii(start, "</title");
    if(end == NULL)
        end = crazypod_epub_html_find_ascii(start, "</h1");
    if(end == NULL)
        return false;
    while(start < end && output + 1 < size) {
        if(*start == '<') {
            in_tag = true;
            ++start;
            continue;
        }
        if(in_tag) {
            if(*start == '>')
                in_tag = false;
            ++start;
            continue;
        }
        if(*start == '&') {
            const char *semicolon = strchr(start, ';');
            if(semicolon != NULL && semicolon < end &&
               semicolon - start < 16) {
                char entity[16];
                char decoded[4];
                int decoded_size;
                size_t entity_size =
                    (size_t)(semicolon - start - 1);
                memcpy(entity, start + 1, entity_size);
                entity[entity_size] = '\0';
                decoded_size = crazypod_epub_html_decode_entity(entity, decoded);
                if(output + (size_t)decoded_size < size) {
                    memcpy(title + output, decoded,
                           (size_t)decoded_size);
                    output += (size_t)decoded_size;
                }
                start = semicolon + 1;
                continue;
            }
        }
        if(*start == '\r' || *start == '\n' || *start == '\t')
            title[output++] = ' ';
        else
            title[output++] = *start;
        ++start;
    }
    while(output > 0 && title[output - 1] == ' ')
        --output;
    title[output] = '\0';
    return output > 0;
}

static int chapter_index_for_href(const char *root,
                                  const char *navigation_directory,
                                  const char *href)
{
    char resolved[MAX_PATH];
    int i;

    if(!crazypod_epub_resolve_href(resolved, sizeof(resolved), root,
                     navigation_directory, href))
        return -1;
    /* Navigation entries normally follow spine order, so
     * start where the last match ended and wrap once. */
    for(i = 0; i < epub_chapter_count; ++i) {
        int chapter = navigation_chapter_hint + i;

        if(chapter >= epub_chapter_count)
            chapter -= epub_chapter_count;
        if(strcmp(resolved, chapter_paths[chapter]) == 0) {
            navigation_chapter_hint = chapter + 1;
            if(navigation_chapter_hint >= epub_chapter_count)
                navigation_chapter_hint = 0;
            return chapter;
        }
    }
    return -1;
}

static void apply_navigation(const char *root,
                             const char *navigation_path,
                             bool epub3)
{
    char directory[MAX_PATH];
    int count;
    int i;

    crazypod_epub_directory_of(
        directory, sizeof(directory), navigation_path);
    count = epub3
        ? crazypod_epub_navigation_parse_epub3(
              epub_xml, package_tables.navigation_entries, EPUB_CHAPTER_MAX)
        : crazypod_epub_navigation_parse_ncx(
              epub_xml, package_tables.navigation_entries, EPUB_CHAPTER_MAX);
    for(i = 0; i < count; ++i) {
        int chapter = chapter_index_for_href(
            root, directory, package_tables.navigation_entries[i].href);
        /* First entry for a chapter file wins: later
         * entries are subsections of the same file and
         * must not rename the chapter. */
        if(chapter >= 0 &&
           !chapter_title_from_navigation[chapter]) {
            snprintf(epub_chapters[chapter].title,
                     sizeof(epub_chapters[chapter].title),
                     "%s", package_tables.navigation_entries[i].title);
            chapter_title_from_navigation[chapter] = true;
        }
    }
}

static void parse_navigation(const char *root,
                             const char *opf_directory)
{
    const struct epub_manifest_item *navigation = NULL;
    const struct epub_manifest_item *ncx = NULL;
    char navigation_path[MAX_PATH];
    int i;

    for(i = 0; i < manifest_count; ++i) {
        if(crazypod_epub_token_contains(
               package_tables.manifest[i].properties, "nav"))
            navigation = &package_tables.manifest[i];
        else if(strcmp(package_tables.manifest[i].media_type,
                       "application/x-dtbncx+xml") == 0)
            ncx = &package_tables.manifest[i];
    }
    if(navigation == NULL)
        navigation = ncx;
    if(navigation == NULL ||
       !crazypod_epub_resolve_href(navigation_path, sizeof(navigation_path),
                     root, opf_directory, navigation->href) ||
       !read_text_file(navigation_path))
        return;

    /* Last manifest read: apply_navigation parses into
     * the navigation table that overlays it. */
    apply_navigation(
        root, navigation_path,
        crazypod_epub_token_contains(navigation->properties, "nav"));
}

/*
 * Lazy chapter architecture.
 *
 * The old design extracted every chapter into one text
 * file before showing the first page. For a 301-chapter
 * complete-series book that is 301 FAT directory lookups,
 * ~16 MB of writes and an fsync on a mechanical disk,
 * all synchronous: on the device it froze on the loading
 * page's first frame, every time, because an interrupted
 * extraction never landed a usable cache.
 *
 * Now prepare only parses the package (container, OPF
 * spine, navigation titles) and records chapter source
 * paths. Reader offsets are virtual:
 * chapter * CRAZYPOD_EPUB_CHAPTER_STRIDE + local offset,
 * so they never depend on other chapters' extracted
 * sizes. Opening extracts the current chapter onward
 * until ~20 pages are ready; a main-loop slice then
 * extracts one more chapter per tick in the background.
 * Reaching unprepared content extracts that chapter
 * first (priority path). Extracted chapters are cached
 * as one small file each, so re-opening is instant and
 * an interrupted background pass resumes where it left.
 */
/* opf_parsed: prepare_package_resources already read
 * the OPF into epub_xml, parsed the manifest and the
 * package details (zip books). Re-reading and
 * re-parsing the same OPF here doubled that work on
 * every cache-miss open -- up to 160 KiB of disk read
 * plus two manifest scans for a complete-series book.
 * Directory books skip the resources step and parse
 * here. */
static bool parse_spine(const char *root, const char *opf_path,
                        bool opf_parsed)
{
    char opf_directory[MAX_PATH];
    const char *cursor;

    epub_chapter_count = 0;
    memset(epub_chapters, 0, sizeof(epub_chapters));
    memset(chapter_title_from_navigation, 0,
           sizeof(chapter_title_from_navigation));
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    memset(chapter_text_sizes, 0, sizeof(chapter_text_sizes));
    background_cursor = 0;
    background_anchor = 0;
    navigation_chapter_hint = 0;
    if(!opf_parsed) {
        if(!read_text_file(opf_path))
            return false;
        parse_manifest();
    }
    crazypod_epub_directory_of(
        opf_directory, sizeof(opf_directory), opf_path);
    if(!opf_parsed)
        parse_package_details();
    cursor = epub_xml;
    while(epub_chapter_count < EPUB_CHAPTER_MAX &&
          (cursor = crazypod_epub_find_start_tag(
               cursor, "itemref")) != NULL) {
        const char *end = crazypod_epub_find_tag_end(cursor);
        char id[64];
        char linear[16];
        const struct epub_manifest_item *item;
        char chapter[MAX_PATH];

        if(end == NULL)
            break;
        linear[0] = '\0';
        crazypod_epub_extract_attribute(
            cursor, end, "linear", linear, sizeof(linear));
        if(crazypod_epub_extract_attribute(
               cursor, end, "idref", id, sizeof(id))) {
            item = manifest_item(id);
            if(!crazypod_epub_ascii_equal(linear, "no") &&
               item != NULL && item->readable &&
               crazypod_epub_resolve_href(
                   chapter, sizeof(chapter), root,
                   opf_directory, item->href)) {
                struct crazypod_epub_cache_chapter *entry =
                    &epub_chapters[epub_chapter_count];

                entry->offset = (uint32_t)epub_chapter_count *
                    CRAZYPOD_EPUB_CHAPTER_STRIDE;
                snprintf(chapter_paths[epub_chapter_count],
                         sizeof(chapter_paths[0]),
                         "%s", chapter);
                chapter_title_from_href(
                    entry->title, sizeof(entry->title),
                    item->href);
                ++epub_chapter_count;
            }
        }
        cursor = end + 1;
    }
    if(epub_chapter_count == 0)
        return false;
    parse_navigation(root, opf_directory);
    /*
     * Opening every chapter file for its <title> is the
     * kind of 301-open scan this design exists to avoid.
     * Navigation titles cover real books; only small
     * books without navigation pay the fallback.
     */
    if(epub_chapter_count <= 32) {
        int i;

        for(i = 0; i < epub_chapter_count; ++i) {
            char html_title[96];

            if(chapter_title_from_navigation[i] ||
               !prepared_is_directory)
                continue;
            if(chapter_title_from_html(
                   html_title, sizeof(html_title),
                   chapter_paths[i]))
                snprintf(epub_chapters[i].title,
                         sizeof(epub_chapters[i].title),
                         "%s", html_title);
        }
    }
    return true;
}

static bool chapter_cache_path(
    int chapter, char *path, size_t size)
{
    int result = snprintf(
        path, size, "%s/ch%03d.txt",
        prepared_chapter_dir, chapter);

    return result >= 0 && (size_t)result < size;
}

/* Image sidecar beside the chapter text: one line per
 * embedded illustration, "<placeholder offset>\t
 * <package-relative path>\t<alt>\t<hidden 0/1>". The
 * text file stays byte-identical to a text-only
 * extraction, so stored reading offsets never move
 * when images appear or are hidden. An empty sidecar
 * means the chapter has no images; a missing one
 * means a cache from before this format that must be
 * re-extracted once, which also drops the old ".img"
 * and ".img9" files beside it. The ".img10" suffix
 * marks the decorative-image filter: chapter-title
 * banners, dividers and logos classified hidden so
 * only real illustrations show. */
static bool chapter_sidecar_path(
    int chapter, char *path, size_t size)
{
    int result = snprintf(
        path, size, "%s/ch%03d.img10",
        prepared_chapter_dir, chapter);

    return result >= 0 && (size_t)result < size;
}

static bool chapter_old_sidecar_path(
    int chapter, char *path, size_t size,
    const char *suffix)
{
    int result = snprintf(
        path, size, "%s/ch%03d.%s",
        prepared_chapter_dir, chapter, suffix);

    return result >= 0 && (size_t)result < size;
}

static uint32_t existing_file_size(const char *path)
{
    int fd = open(path, O_RDONLY);
    off_t size;

    if(fd < 0)
        return 0;
    size = filesize(fd);
    close(fd);
    return size > 0 ? (uint32_t)size : 0;
}

struct sidecar_writer {
    int fd;
    bool failed;
    char root[MAX_PATH];
    char directory[MAX_PATH];
};

static int be16(const uint8_t *bytes)
{
    return (bytes[0] << 8) | bytes[1];
}

static int be32(const uint8_t *bytes)
{
    return (int)(((uint32_t)bytes[0] << 24) |
                 ((uint32_t)bytes[1] << 16) |
                 ((uint32_t)bytes[2] << 8) | bytes[3]);
}

static int le32(const uint8_t *bytes)
{
    return (int)((uint32_t)bytes[0] |
                 ((uint32_t)bytes[1] << 8) |
                 ((uint32_t)bytes[2] << 16) |
                 ((uint32_t)bytes[3] << 24));
}

/* Pixel size from an image header prefix; width and
 * height stay 0 when the header does not say. PNG
 * IHDR and BMP DIB carry the size up front; JPEG
 * needs a marker walk to the first start-of-frame,
 * which the 16 KiB prefix covers for book art
 * (EXIF-heavy files may miss, and then only the
 * name/alt/position rules apply). */
static void image_header_size(
    const uint8_t *header, size_t size,
    int *width, int *height)
{
    size_t i;

    *width = 0;
    *height = 0;
    if(size >= 24 &&
       memcmp(header, "\x89PNG\r\n\x1a\n", 8) == 0 &&
       memcmp(header + 12, "IHDR", 4) == 0) {
        *width = be32(header + 16);
        *height = be32(header + 20);
        return;
    }
    if(size >= 26 && header[0] == 'B' &&
       header[1] == 'M') {
        *width = le32(header + 18);
        *height = le32(header + 22);
        if(*height < 0)
            *height = -*height;
        return;
    }
    if(size < 4 || header[0] != 0xff ||
       header[1] != 0xd8)
        return;
    i = 2;
    while(i + 4 <= size) {
        int marker;
        int segment;

        if(header[i] != 0xff)
            return;
        marker = header[i + 1];
        if(marker == 0xd8 || marker == 0x01 ||
           (marker >= 0xd0 && marker <= 0xd7)) {
            i += 2;
            continue;
        }
        segment = be16(header + i + 2);
        if(segment < 2)
            return;
        /* Start-of-frame markers, minus the
         * differential/arithmetic variants that carry
         * no plain size here. */
        if((marker >= 0xc0 && marker <= 0xc3) ||
           (marker >= 0xc5 && marker <= 0xc7) ||
           (marker >= 0xc9 && marker <= 0xcb) ||
           (marker >= 0xcd && marker <= 0xcf)) {
            if(i + 9 <= size) {
                *height = be16(header + i + 5);
                *width = be16(header + i + 7);
            }
            return;
        }
        if(marker == 0xda)
            return;
        i += 2 + (size_t)segment;
    }
}

/* Header probe for one illustration: pixel size for
 * the decorative filter, plus the Adam7 check for
 * PNG. Directory books (the Harry Potter layout)
 * read the file in place. For zip books only PNG
 * entries extract here, as before, so chapter
 * extraction never unpacks every JPEG just to
 * measure it; a JPEG already extracted for display
 * is measured, otherwise its size stays unknown and
 * the name/alt/position rules decide. A file this
 * probe extracted is removed again when the image
 * hides. True when the image must hide. */
static bool image_hidden(
    const char *resolved, const char *relative,
    const char *alt, uint32_t offset)
{
    static uint8_t header[16384];
    const char *dot = strrchr(relative, '.');
    bool png = dot != NULL &&
        crazypod_epub_ascii_equal(dot, ".png");
    ssize_t count;
    int fd;
    int width;
    int height;
    bool extracted = false;
    bool hidden;

    /* A strong decorative name hides at any size:
     * probing it cost an open + 16 KiB read per
     * chapter-title banner in a directory book, and
     * a zip scan + extract + remove for a zip book's
     * PNG, only to reach the same verdict. */
    if(crazypod_epub_image_name_decorative(
           relative, alt))
        return true;
    fd = open(resolved, O_RDONLY);
    if(fd < 0 && png && !prepared_is_directory) {
        extracted = crazypod_epub_extraction_entry(
            prepared_path, prepared_extract_root,
            relative);
        if(extracted)
            fd = open(resolved, O_RDONLY);
    }
    if(fd < 0) {
        /* No readable file: a PNG that cannot be
         * probed hides as before; other formats keep
         * the name/alt/position verdict so a zip
         * book's unextracted art still shows. */
        return png ||
            crazypod_epub_image_decorative(
                relative, alt, offset, 0, 0);
    }
    count = read(fd, header, sizeof(header));
    close(fd);
    if(count <= 0)
        return png ||
            crazypod_epub_image_decorative(
                relative, alt, offset, 0, 0);
    image_header_size(header, (size_t)count,
                      &width, &height);
    hidden = (png &&
              crazypod_epub_png_header_interlaced(
                  header, (size_t)count)) ||
        crazypod_epub_image_decorative(
            relative, alt, offset, width, height);
    if(hidden && extracted)
        remove(resolved);
    return hidden;
}

static void sidecar_write_image(
    uint32_t offset, const char *href, const char *alt,
    void *context)
{
    struct sidecar_writer *writer = context;
    static char resolved[MAX_PATH];
    const char *relative = "";
    size_t root_length;
    char line[MAX_PATH + 128];
    int length;
    bool hidden = true;

    if(writer->failed)
        return;
    /* Classify at extraction so pagination can skip
     * placeholders the reader cannot show. External
     * (http:, data:), protocol-relative (//host/...)
     * and source-less references, package-escaping
     * paths and formats outside the JPEG/PNG/BMP
     * whitelist (GIF, SVG, WebP, ...) are hidden; the
     * record is still written, with an empty path for
     * references that do not resolve inside the book,
     * so the placeholder can be skipped in the text. */
    if(href[0] != '\0' &&
       !(href[0] == '/' && href[1] == '/') &&
       crazypod_epub_resolve_href(
           resolved, sizeof(resolved), writer->root,
           writer->directory, href)) {
        root_length = strlen(writer->root);
        if(strncmp(resolved, writer->root,
                   root_length) == 0 &&
           resolved[root_length] == '/') {
            relative = resolved + root_length + 1;
            if(strchr(relative, '\t') != NULL ||
               strchr(relative, '\n') != NULL)
                relative = "";
            else if(crazypod_epub_image_name_supported(
                        relative))
                hidden = image_hidden(
                    resolved, relative, alt, offset);
        }
    }
    if(strlen(relative) >=
       sizeof(((struct crazypod_epub_image *)0)->path)) {
        /* Too long for the image list: it can never be
         * displayed, so hide the placeholder instead of
         * dropping the record and leaving "[图]" text. */
        relative = "";
        hidden = true;
    }
    length = snprintf(line, sizeof(line),
                      "%u\t%s\t%s\t%d\n",
                      (unsigned)offset, relative, alt,
                      hidden ? 1 : 0);
    if(length < 0 || length >= (int)sizeof(line) ||
       write(writer->fd, line, (size_t)length) != length)
        writer->failed = true;
}

bool crazypod_epub_ensure_chapter(
    int chapter, char *text_path, size_t text_path_size,
    uint32_t *text_size)
{
    static char cache_path[MAX_PATH];
    static char sidecar_path[MAX_PATH];
    static char temporary[MAX_PATH];
    static char sidecar_temporary[MAX_PATH];
    static char source_path[MAX_PATH];
    static struct sidecar_writer sidecar;
    uint32_t written = 0;
    int output_fd;
    int sidecar_fd;
    bool ok;

    if(!prepared_valid || chapter < 0 ||
       chapter >= epub_chapter_count ||
       !chapter_cache_path(
           chapter, cache_path, sizeof(cache_path)))
        return false;
    /* chapter_extracted is only set after the text and
     * sidecar both landed (or were found on disk), and
     * USB invalidation clears it, so re-statting the
     * sidecar here was one FAT lookup on every page
     * read -- every flip, prefetch and previous-pages
     * probe step -- for a fact already in RAM. */
    if(!chapter_extracted[chapter] &&
       !chapter_sidecar_path(
           chapter, sidecar_path, sizeof(sidecar_path)))
        return false;
    if(!chapter_extracted[chapter]) {
        uint32_t size = existing_file_size(cache_path);

        if(size > 0 && file_exists(sidecar_path)) {
            chapter_extracted[chapter] = true;
            /* Cap at the virtual-offset stride: a
             * chapter text longer than the stride
             * would alias page offsets into the next
             * chapter. The tail past the stride is
             * unreachable, the rest of the book is
             * not. */
            chapter_text_sizes[chapter] =
                size < CRAZYPOD_EPUB_CHAPTER_STRIDE
                    ? size : CRAZYPOD_EPUB_CHAPTER_STRIDE;
        }
    }
    if(chapter_extracted[chapter]) {
        if(text_path != NULL && text_path_size > 0)
            snprintf(text_path, text_path_size,
                     "%s", cache_path);
        if(text_size != NULL)
            *text_size = chapter_text_sizes[chapter];
        return true;
    }
    snprintf(source_path, sizeof(source_path),
             "%s", chapter_paths[chapter]);
    if(!prepared_is_directory) {
        char entry[MAX_PATH];

        if(!crazypod_epub_extraction_archive_name(
               entry, sizeof(entry),
               prepared_extract_root, source_path) ||
           !crazypod_epub_extraction_entry(
               prepared_path, prepared_extract_root, entry))
            return false;
    }
    mkdir(prepared_chapter_dir);
    if(snprintf(temporary, sizeof(temporary),
                "%s.tmp", cache_path) >=
       (int)sizeof(temporary) ||
       snprintf(sidecar_temporary,
                sizeof(sidecar_temporary),
                "%s.tmp", sidecar_path) >=
           (int)sizeof(sidecar_temporary))
        return false;
    output_fd = open(
        temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(output_fd < 0)
        return false;
    sidecar_fd = open(
        sidecar_temporary, O_WRONLY | O_CREAT | O_TRUNC,
        0666);
    if(sidecar_fd < 0) {
        close(output_fd);
        remove(temporary);
        return false;
    }
    memset(&sidecar, 0, sizeof(sidecar));
    sidecar.fd = sidecar_fd;
    snprintf(sidecar.root, sizeof(sidecar.root), "%s",
             prepared_is_directory ? prepared_path
                                   : prepared_extract_root);
    crazypod_epub_directory_of(
        sidecar.directory, sizeof(sidecar.directory),
        source_path);
    ok = crazypod_epub_html_append_text_ex(
        source_path, output_fd, false, &written,
        sidecar_write_image, &sidecar);
    if(ok && written == 0) {
        /* Truly empty pages extract to nothing; keep a
         * one-byte chapter so it caches and the reader
         * turns past it instead of failing. Image-only
         * pages now extract their placeholder, so they
         * no longer land here. */
        ok = write(output_fd, "\n", 1) == 1;
        written = 1;
    }
    close(output_fd);
    close(sidecar_fd);
    if(!prepared_is_directory)
        remove(source_path);
    /* Sidecar first: a crash between the renames leaves
     * a sidecar beside a stale text, which the next
     * ensure re-extracts only if the text is missing;
     * the reverse order could pair new text with a
     * missing sidecar and lose the images. Both files
     * are rebuildable cache either way. */
    if(!ok || sidecar.failed ||
       rename(sidecar_temporary, sidecar_path) < 0 ||
       rename(temporary, cache_path) < 0) {
        remove(temporary);
        remove(sidecar_temporary);
        return false;
    }
    /* No fsync: the chapter cache is rebuildable, and a
     * sync per chapter is exactly the HDD stall the lazy
     * design avoids. A torn file fails size checks and
     * is re-extracted. */
    chapter_extracted[chapter] = true;
    chapter_text_sizes[chapter] =
        written < CRAZYPOD_EPUB_CHAPTER_STRIDE
            ? written : CRAZYPOD_EPUB_CHAPTER_STRIDE;
    /* Drop the older sidecars this extraction
     * replaced, so the chapter directory holds no
     * orphans. */
    {
        static char old_sidecar[MAX_PATH];

        if(chapter_old_sidecar_path(
               chapter, old_sidecar, sizeof(old_sidecar),
               "img"))
            remove(old_sidecar);
        if(chapter_old_sidecar_path(
               chapter, old_sidecar, sizeof(old_sidecar),
               "img9"))
            remove(old_sidecar);
    }
    if(chapter_images_chapter == chapter)
        chapter_images_chapter = -1;
    if(text_path != NULL && text_path_size > 0)
        snprintf(text_path, text_path_size,
                 "%s", cache_path);
    if(text_size != NULL)
        *text_size = chapter_text_sizes[chapter];
    return true;
}

/* True when the page at offset can load without
 * extracting its chapter: the chapter text and its
 * sidecar are already cached and the offset lies
 * inside the chapter (an offset at the chapter end
 * would advance into the next chapter). Checking
 * marks a cached chapter extracted, exactly as the
 * background pass does, so the load that follows
 * does not stat it again. */
bool crazypod_epub_offset_ready(uint32_t offset)
{
    static char cache_path[MAX_PATH];
    static char sidecar_path[MAX_PATH];
    int chapter = (int)(offset /
        CRAZYPOD_EPUB_CHAPTER_STRIDE);
    uint32_t local = offset %
        CRAZYPOD_EPUB_CHAPTER_STRIDE;
    uint32_t size;

    if(!prepared_valid || chapter < 0 ||
       chapter >= epub_chapter_count)
        return false;
    if(!chapter_extracted[chapter]) {
        if(!chapter_cache_path(
               chapter, cache_path, sizeof(cache_path)) ||
           !chapter_sidecar_path(
               chapter, sidecar_path,
               sizeof(sidecar_path)))
            return false;
        size = existing_file_size(cache_path);
        if(size == 0 || !file_exists(sidecar_path))
            return false;
        chapter_extracted[chapter] = true;
        chapter_text_sizes[chapter] =
            size < CRAZYPOD_EPUB_CHAPTER_STRIDE
                ? size : CRAZYPOD_EPUB_CHAPTER_STRIDE;
    }
    return local < chapter_text_sizes[chapter];
}

int crazypod_epub_chapter_images(
    int chapter, const struct crazypod_epub_image **images)
{
    static char sidecar_path[MAX_PATH];
    static char buffer[8192];
    int fd;
    ssize_t count;
    size_t used = 0;
    uint32_t last_offset = 0;
    bool have_last = false;

    if(images != NULL)
        *images = chapter_images;
    if(!prepared_valid || chapter < 0 ||
       chapter >= epub_chapter_count)
        return 0;
    if(chapter_images_chapter == chapter &&
       strcmp(chapter_images_book, prepared_path) == 0)
        return chapter_images_count;
    chapter_images_chapter = chapter;
    chapter_images_count = 0;
    snprintf(chapter_images_book,
             sizeof(chapter_images_book), "%s",
             prepared_path);
    if(!chapter_sidecar_path(
           chapter, sidecar_path, sizeof(sidecar_path)))
        return 0;
    fd = open(sidecar_path, O_RDONLY);
    if(fd < 0)
        return 0;
    while(chapter_images_count <
              CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER &&
          (count = read(fd, buffer + used,
                        sizeof(buffer) - used)) > 0) {
        size_t start = 0;
        size_t i;

        used += (size_t)count;
        for(i = 0; i < used; ++i) {
            char *tab1;
            char *tab2;
            char *tab3;
            struct crazypod_epub_image *image;
            uint32_t offset = 0;
            const char *cursor;
            size_t path_length;
            size_t alt_length;
            bool hidden;

            if(buffer[i] != '\n')
                continue;
            buffer[i] = '\0';
            tab1 = strchr(buffer + start, '\t');
            tab2 = tab1 != NULL
                ? strchr(tab1 + 1, '\t') : NULL;
            tab3 = tab2 != NULL
                ? strchr(tab2 + 1, '\t') : NULL;
            if(tab1 != NULL && tab2 != NULL) {
                bool numeric = tab1 > buffer + start;

                for(cursor = buffer + start;
                    cursor < tab1; ++cursor) {
                    if(*cursor < '0' || *cursor > '9') {
                        numeric = false;
                        break;
                    }
                    offset = offset * 10u +
                        (uint32_t)(*cursor - '0');
                }
                path_length = (size_t)(tab2 - (tab1 + 1));
                alt_length = tab3 != NULL
                    ? (size_t)(tab3 - (tab2 + 1))
                    : strlen(tab2 + 1);
                /* Fourth column is the hidden flag. An
                 * old three-column record derives it
                 * from the file name instead, so a
                 * pre-v9 sidecar that survives (mixed
                 * caches) still hides GIF/SVG/WebP. */
                if(tab3 != NULL)
                    hidden = tab3[1] == '1';
                else {
                    char saved = tab2[0];

                    tab2[0] = '\0';
                    hidden =
                        !crazypod_epub_image_name_supported(
                            tab1 + 1);
                    tab2[0] = saved;
                }
                if(numeric &&
                   (path_length > 0 || hidden) &&
                   path_length <
                       sizeof(chapter_images[0].path) &&
                   alt_length <= 95 &&
                   (!have_last || offset > last_offset)) {
                    image = &chapter_images[
                        chapter_images_count++];
                    image->offset = offset;
                    image->hidden = hidden;
                    /* "[图：alt]" is 8 + alt bytes;
                     * a bare "[图]" is 5. */
                    image->placeholder_len =
                        (uint16_t)(alt_length > 0
                                       ? 8 + alt_length
                                       : 5);
                    memcpy(image->path, tab1 + 1,
                           path_length);
                    image->path[path_length] = '\0';
                    last_offset = offset;
                    have_last = true;
                    if(chapter_images_count >=
                       CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER)
                        break;
                }
            }
            start = i + 1;
        }
        if(start > 0) {
            memmove(buffer, buffer + start, used - start);
            used -= start;
        }
        if(used == sizeof(buffer))
            break;
    }
    close(fd);
    return chapter_images_count;
}

bool crazypod_epub_image_file(
    const char *package_path, char *path, size_t path_size)
{
    const char *root;

    if(!prepared_valid || package_path == NULL ||
       package_path[0] == '\0' ||
       strstr(package_path, "..") != NULL)
        return false;
    root = prepared_is_directory ? prepared_path
                                 : prepared_extract_root;
    if(!crazypod_epub_join_path(path, path_size, root,
                                package_path))
        return false;
    if(prepared_is_directory || file_exists(path))
        return true;
    /* Zip book: pull just this image out of the archive
     * into the extract root, where it stays cached for
     * the next visit. */
    return crazypod_epub_extraction_entry(
               prepared_path, prepared_extract_root,
               package_path) &&
           file_exists(path);
}

static int background_window_end(void)
{
    int end = background_anchor + BACKGROUND_WINDOW_CHAPTERS;

    return end < epub_chapter_count ? end : epub_chapter_count;
}

void crazypod_epub_background_anchor(uint32_t offset)
{
    int chapter = (int)(offset /
        CRAZYPOD_EPUB_CHAPTER_STRIDE);

    if(epub_chapter_count > 0 &&
       chapter >= epub_chapter_count)
        chapter = epub_chapter_count - 1;
    if(chapter < 0)
        chapter = 0;
    if(chapter == background_anchor)
        return;
    background_anchor = chapter;
    /* Keep an in-window cursor (it is ahead of the reader
     * and still useful); restart at the anchor when the
     * reader jumped outside the window being prepared. */
    if(background_cursor < background_anchor ||
       background_cursor >= background_window_end())
        background_cursor = background_anchor;
}

/* First-pages slice state. Keyed by offset only, so
 * it must be dropped when the prepared book changes
 * or cached state is forgotten (USB): otherwise the
 * next book opened at the same offset would continue
 * the previous book's slice and report its ready
 * bytes. */
static uint32_t slice_offset;
static int slice_chapter;
static int slice_extracted;
static uint32_t slice_ready;

bool crazypod_epub_first_pages_step(
    uint32_t offset, uint32_t byte_count,
    uint32_t *ready_bytes, bool *done)
{
    uint32_t local;
    uint32_t size = 0;

    if(done != NULL)
        *done = false;
    if(!prepared_valid || epub_chapter_count == 0) {
        if(done != NULL)
            *done = true;
        return false;
    }
    if(!slice_active || slice_offset != offset) {
        crazypod_epub_background_anchor(offset);
        slice_offset = offset;
        slice_chapter = (int)(offset /
            CRAZYPOD_EPUB_CHAPTER_STRIDE);
        if(slice_chapter >= epub_chapter_count)
            slice_chapter = epub_chapter_count - 1;
        slice_extracted = 0;
        slice_ready = 0;
        slice_active = true;
    }
    local = slice_extracted == 0
        ? offset % CRAZYPOD_EPUB_CHAPTER_STRIDE : 0;
    if(slice_ready < byte_count &&
       slice_chapter < epub_chapter_count &&
       slice_extracted < 6) {
        if(!crazypod_epub_ensure_chapter(
               slice_chapter, NULL, 0, &size)) {
            slice_active = false;
            if(done != NULL)
                *done = true;
            if(ready_bytes != NULL)
                *ready_bytes = slice_ready;
            return slice_ready > 0;
        }
        slice_ready += size > local ? size - local : 0;
        ++slice_chapter;
        ++slice_extracted;
    }
    if(ready_bytes != NULL)
        *ready_bytes = slice_ready;
    if(slice_ready >= byte_count ||
       slice_chapter >= epub_chapter_count ||
       slice_extracted >= 6) {
        slice_active = false;
        if(done != NULL)
            *done = true;
    }
    return true;
}

bool crazypod_epub_background_pending(void)
{
    return prepared_valid &&
        background_cursor < background_window_end();
}

bool crazypod_epub_background_step(void)
{
    int checks = 0;
    int window_end = background_window_end();

    if(!crazypod_epub_background_pending())
        return false;
    /* Skip chapters an earlier session already cached,
     * but bound the stat burst per slice. */
    while(background_cursor < window_end &&
          checks < 16) {
        char path[MAX_PATH];
        uint32_t size;

        if(chapter_extracted[background_cursor]) {
            ++background_cursor;
            continue;
        }
        if(!chapter_cache_path(
               background_cursor, path, sizeof(path)))
            return false;
        size = existing_file_size(path);
        ++checks;
        if(size == 0 ||
           !chapter_sidecar_path(
               background_cursor, path, sizeof(path)) ||
           !file_exists(path))
            break;
        chapter_extracted[background_cursor] = true;
        chapter_text_sizes[background_cursor] =
            size < CRAZYPOD_EPUB_CHAPTER_STRIDE
                ? size : CRAZYPOD_EPUB_CHAPTER_STRIDE;
        ++background_cursor;
    }
    if(background_cursor >= window_end)
        return false;
    if(checks >= 16)
        return true;
    /* One chapter per slice: the caller runs this from
     * the main loop between input handling, so a slice
     * must stay short. A failed chapter is skipped so
     * one bad file cannot stall the whole pass, but it
     * is not marked extracted: ensure_chapter trusts
     * that flag without re-statting, and marking a
     * failed chapter made the priority path serve a
     * size-0 cache entry forever instead of retrying. */
    if(crazypod_epub_ensure_chapter(
           background_cursor, NULL, 0, NULL))
        chapter_extracted[background_cursor] = true;
    ++background_cursor;
    return background_cursor < window_end;
}

static bool save_chapter_paths(const char *metadata_path)
{
    static char path[MAX_PATH];
    int fd;
    int i;
    bool ok = true;

    if(snprintf(path, sizeof(path), "%s.paths",
                metadata_path) >= (int)sizeof(path))
        return false;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    for(i = 0; i < epub_chapter_count && ok; ++i) {
        /* One write per chapter, not path + newline:
         * 602 write calls for a 301-chapter book. */
        static char line[MAX_PATH + 1];
        size_t length = strlen(chapter_paths[i]);

        memcpy(line, chapter_paths[i], length);
        line[length] = '\n';
        ok = write(fd, line, length + 1) ==
            (ssize_t)(length + 1);
    }
    close(fd);
    return ok;
}

static bool load_chapter_paths(
    const char *metadata_path, int expected_count)
{
    static char path[MAX_PATH];
    static char buffer[8192];
    int fd;
    int count = 0;
    size_t used = 0;
    ssize_t read_count;

    if(snprintf(path, sizeof(path), "%s.paths",
                metadata_path) >= (int)sizeof(path))
        return false;
    fd = open(path, O_RDONLY);
    if(fd < 0)
        return false;
    memset(chapter_extracted, 0, sizeof(chapter_extracted));
    memset(chapter_text_sizes, 0, sizeof(chapter_text_sizes));
    background_cursor = 0;
    background_anchor = 0;
    while((read_count = read(
               fd, buffer + used,
               sizeof(buffer) - used)) > 0) {
        size_t start = 0;
        size_t i;

        used += (size_t)read_count;
        for(i = 0; i < used; ++i) {
            if(buffer[i] != '\n')
                continue;
            if(count >= expected_count ||
               count >= EPUB_CHAPTER_MAX ||
               i - start >= sizeof(chapter_paths[0])) {
                close(fd);
                return false;
            }
            memcpy(chapter_paths[count], buffer + start,
                   i - start);
            chapter_paths[count][i - start] = '\0';
            ++count;
            start = i + 1;
        }
        if(start > 0) {
            memmove(buffer, buffer + start, used - start);
            used -= start;
        }
        if(used == sizeof(buffer)) {
            close(fd);
            return false;
        }
    }
    close(fd);
    return count == expected_count;
}

/* Zip books: pull only navigation up front.
 * Chapter XHTML is extracted per chapter on demand. */
static bool prepare_package_resources(
    const char *epub_path, const char *extract_root,
    const char *opf_path)
{
    char opf_directory[MAX_PATH];
    int count = 0;
    int i;

    if(!read_text_file(opf_path))
        return false;
    parse_manifest();
    crazypod_epub_directory_of(
        opf_directory, sizeof(opf_directory), opf_path);
    /* Title/author parse here, from the OPF already in
     * epub_xml: parse_spine no longer re-reads it for
     * zip books, so this is their only details pass. */
    parse_package_details();
    for(i = 0; i < manifest_count &&
         count < EPUB_EXTRACT_MAX; ++i) {
        char resolved[MAX_PATH];

        if(!package_tables.manifest[i].navigation)
            continue;
        if(crazypod_epub_resolve_href(
               resolved, sizeof(resolved),
               extract_root, opf_directory,
               package_tables.manifest[i].href) &&
           crazypod_epub_extraction_archive_name(
               epub_extract_entries[count], MAX_PATH,
               extract_root, resolved))
            ++count;
    }
    if(count > 0)
        (void)crazypod_epub_extraction_entries(
            epub_path, extract_root,
            epub_extract_entries, count);
    return true;
}

bool crazypod_epub_probe(const char *epub_path,
                         uint32_t source_size,
                         uint32_t source_mtime,
                         char *title, size_t title_size,
                         char *author, size_t author_size)
{
    static struct crazypod_epub_cache_info info;
    static struct crazypod_epub_cache_paths paths;
    static char opf_path[MAX_PATH];
    static char opf_entry[MAX_PATH];
    bool directory_book = source_is_directory_book(epub_path);
    const char *root = directory_book ? epub_path : paths.probe_root;
    bool success = false;

    if(directory_book) {
        source_size = directory_fingerprint(epub_path, source_size);
        /*
         * A directory's FAT mtime moves whenever a top-level
         * entry appears or vanishes (macOS drops .DS_Store
         * and AppleDouble files on USB), which invalidated
         * the cache after every connection. The package
         * fingerprint above is the directory-book key.
         */
        source_mtime = 0;
    }
    crazypod_epub_cache_ensure_directory();
    crazypod_epub_cache_paths(epub_path, &paths);
    if(crazypod_epub_cache_load_info(
           epub_path, source_size, source_mtime, paths.info, &info)) {
        /* Cache hit: publish directly. The old path fell
         * through to remove_tree(probe_root) below, a FAT
         * directory walk on every probe even when nothing
         * was extracted. */
        if(title != NULL && title_size > 0)
            snprintf(title, title_size, "%s", info.title);
        if(author != NULL && author_size > 0)
            snprintf(author, author_size, "%s", info.author);
        return true;
    }

    if(!directory_book) {
        crazypod_epub_extraction_remove_tree(paths.probe_root);
        mkdir(paths.probe_root);
        if(!crazypod_epub_extraction_entry(
               epub_path, paths.probe_root,
               "META-INF/container.xml"))
            goto done;
    }
    if(!parse_container(root, opf_path, sizeof(opf_path)))
        goto done;
    if(!directory_book &&
       (!crazypod_epub_extraction_archive_name(
            opf_entry, sizeof(opf_entry),
            paths.probe_root, opf_path) ||
        !crazypod_epub_extraction_entry(
            epub_path, paths.probe_root, opf_entry)))
        goto done;
    if(!read_text_file(opf_path))
        goto done;

    parse_manifest();
    parse_package_details();

    memset(&info, 0, sizeof(info));
    snprintf(info.title, sizeof(info.title), "%s", epub_title);
    snprintf(info.author, sizeof(info.author), "%s", epub_author);

    if(!crazypod_epub_cache_save_info(
           epub_path, source_size, source_mtime, paths.info, &info))
        goto done;

    if(title != NULL && title_size > 0)
        snprintf(title, title_size, "%s", info.title);
    if(author != NULL && author_size > 0)
        snprintf(author, author_size, "%s", info.author);
    success = true;

done:
    /* A directory book was read in place; there is no probe
     * tree to remove, and probing runs while scrolling. */
    if(!directory_book)
        crazypod_epub_extraction_remove_tree(paths.probe_root);
    return success;
}

bool crazypod_epub_prepare(const char *epub_path,
                           uint32_t source_size,
                           uint32_t source_mtime,
                           char *text_path,
                           size_t text_path_size,
                           uint32_t *text_size)
{
    static struct crazypod_epub_cache_info info;
    static struct crazypod_epub_cache_paths paths;
    static char opf_path[MAX_PATH];
    static char opf_entry[MAX_PATH];
    bool directory_book = source_is_directory_book(epub_path);
    const char *root = directory_book ? epub_path
                                      : paths.extract_root;
    bool success = false;

    if(directory_book) {
        source_size = directory_fingerprint(epub_path, source_size);
        source_mtime = 0;
    }
    report_prepare_progress(5, CP_TR("Checking book cache"));
    crazypod_epub_cache_paths(epub_path, &paths);
    if(text_path != NULL && text_path_size > 0)
        snprintf(text_path, text_path_size, "%s", paths.text);
    if(prepared_valid && epub_chapter_count > 0 &&
       prepared_source_size == source_size &&
       prepared_source_mtime == source_mtime &&
       strcmp(prepared_path, epub_path) == 0) {
        if(text_size != NULL)
            *text_size = (uint32_t)epub_chapter_count *
                CRAZYPOD_EPUB_CHAPTER_STRIDE;
        report_prepare_progress(100, CP_TR("Book ready"));
        return true;
    }
    slice_active = false;
    prepared_is_directory = directory_book;
    snprintf(prepared_chapter_dir,
             sizeof(prepared_chapter_dir),
             "%s", paths.chapter_dir);
    snprintf(prepared_extract_root,
             sizeof(prepared_extract_root),
             "%s", paths.extract_root);
    crazypod_epub_cache_ensure_directory();
    /*
     * Fast path: chapter table + source paths from the
     * metadata cache. No package parse, no extraction;
     * chapters extract lazily from here.
     */
    if(crazypod_epub_cache_load_book(
           epub_path, source_size, source_mtime, paths.text,
           paths.metadata, &cache_book, epub_chapters) &&
       cache_book.chapter_count > 0) {
        if(!load_chapter_paths(
               paths.metadata,
               (int)cache_book.chapter_count)) {
            /* The metadata record verified this book's
             * identity, so its chapter cache is still
             * this book's; only the paths file is torn.
             * Re-parse below and keep the chapters. */
            goto parse_package;
        }
        epub_chapter_count = (int)cache_book.chapter_count;
        snprintf(epub_title, sizeof(epub_title),
                 "%s", cache_book.title);
        snprintf(epub_author, sizeof(epub_author),
                 "%s", cache_book.author);
        remember_prepared(epub_path, source_size, source_mtime);
        if(text_size != NULL)
            *text_size = (uint32_t)epub_chapter_count *
                CRAZYPOD_EPUB_CHAPTER_STRIDE;
        report_prepare_progress(100, CP_TR("Book ready"));
        return true;
    }
    /* No valid metadata record for this identity: the
     * chapter and extract caches are keyed by path
     * hash alone, so a book replaced at the same path
     * (or a hash collision) would otherwise keep
     * serving the previous book's chapter text,
     * sidecars and extracted images forever, while
     * the new package parsed around them. Drop both
     * caches; chapters re-extract lazily from the
     * current package. A first open pays two failed
     * directory lookups for caches that do not exist
     * yet. */
    crazypod_epub_extraction_remove_tree(
        paths.chapter_dir);
    crazypod_epub_extraction_remove_tree(
        paths.extract_root);
    memset(chapter_extracted, 0,
           sizeof(chapter_extracted));
    memset(chapter_text_sizes, 0,
           sizeof(chapter_text_sizes));
    chapter_images_chapter = -1;
    chapter_images_count = 0;
parse_package:
    prepared_valid = false;
    report_prepare_progress(15, CP_TR("Opening EPUB package"));
    if(!directory_book) {
        mkdir(paths.extract_root);
        if(!crazypod_epub_extraction_entry(
               epub_path, paths.extract_root,
               "META-INF/container.xml"))
            goto done;
    }
    report_prepare_progress(28, CP_TR("Reading package metadata"));
    if(!parse_container(root, opf_path, sizeof(opf_path)))
        goto done;
    if(!directory_book &&
       (!crazypod_epub_extraction_archive_name(
            opf_entry, sizeof(opf_entry),
            paths.extract_root, opf_path) ||
        !crazypod_epub_extraction_entry(
            epub_path, paths.extract_root, opf_entry)))
        goto done;
    if(!directory_book &&
       !prepare_package_resources(
           epub_path, paths.extract_root, opf_path))
        goto done;
    report_prepare_progress(45, CP_TR("Reading chapter list"));
    /* Zip books parsed the OPF in the resources step
     * above; directory books parse it in parse_spine. */
    if(!parse_spine(root, opf_path, !directory_book))
        goto done;
    report_prepare_progress(60, CP_TR("Saving chapter list"));
    memset(&cache_book, 0, sizeof(cache_book));
    cache_book.text_size = (uint32_t)epub_chapter_count *
        CRAZYPOD_EPUB_CHAPTER_STRIDE;
    cache_book.chapter_count = (uint32_t)epub_chapter_count;
    snprintf(cache_book.title, sizeof(cache_book.title),
             "%s", epub_title);
    snprintf(cache_book.author, sizeof(cache_book.author),
             "%s", epub_author);
    mkdir(paths.chapter_dir);
    /* The package parsed: a cache record that cannot
     * be saved (full disk, torn directory) must not
     * make a readable book unreadable. The next open
     * re-parses and retries the save. */
    (void)save_chapter_paths(paths.metadata);
    (void)crazypod_epub_cache_save_book(
        epub_path, source_size, source_mtime,
        paths.metadata, &cache_book, epub_chapters);
    success = true;
    remember_prepared(epub_path, source_size, source_mtime);
    if(text_size != NULL)
        *text_size = cache_book.text_size;
    memset(&info, 0, sizeof(info));
    snprintf(info.title, sizeof(info.title),
             "%s", cache_book.title);
    snprintf(info.author, sizeof(info.author),
             "%s", cache_book.author);
    crazypod_epub_cache_save_info(
        epub_path, source_size, source_mtime,
        paths.info, &info);

done:
    report_prepare_progress(
        100,
        success ? CP_TR("Book ready")
                : CP_TR("Could not prepare book"));
    return success;
}

int crazypod_epub_chapter_count(void)
{
    return epub_chapter_count;
}

bool crazypod_epub_chapter_get(int index, char *title,
                               size_t title_size, uint32_t *offset)
{
    const struct crazypod_epub_cache_chapter *chapter;

    if(index < 0 || index >= epub_chapter_count)
        return false;
    chapter = &epub_chapters[index];
    if(title != NULL && title_size > 0)
        snprintf(title, title_size, "%s", chapter->title);
    if(offset != NULL)
        *offset = chapter->offset;
    return true;
}

void crazypod_epub_book_info(char *title, size_t title_size,
                             char *author, size_t author_size)
{
    if(title != NULL && title_size > 0)
        snprintf(title, title_size, "%s", cache_book.title);
    if(author != NULL && author_size > 0)
        snprintf(author, author_size, "%s", cache_book.author);
}

void crazypod_epub_remove_cache(const char *epub_path)
{
    struct crazypod_epub_cache_paths paths;
    char paths_file[MAX_PATH];

    if(prepared_valid &&
       strcmp(prepared_path, epub_path) == 0)
        prepared_valid = false;
    crazypod_epub_cache_paths(epub_path, &paths);
    crazypod_epub_extraction_remove_tree(paths.chapter_dir);
    crazypod_epub_extraction_remove_tree(paths.extract_root);
    if(snprintf(paths_file, sizeof(paths_file),
                "%s.paths", paths.metadata) <
       (int)sizeof(paths_file))
        remove(paths_file);
    crazypod_epub_cache_remove(epub_path);
}

bool crazypod_epub_directory_is_book(const char *epub_path)
{
    return source_is_directory_book(epub_path);
}

bool crazypod_epub_remove_directory_book(const char *epub_path)
{
    bool removed = source_is_directory_book(epub_path) &&
        crazypod_epub_extraction_remove_tree(epub_path);

    if(removed)
        crazypod_epub_forget_cached_state();
    return removed;
}

#endif

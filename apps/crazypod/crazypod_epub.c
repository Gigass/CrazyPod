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
#include "epub/cache/crazypod_epub_cover_store.h"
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
#define EPUB_MANIFEST_IMAGE_MAX 16
#define EPUB_CHAPTER_MAX CRAZYPOD_EPUB_CHAPTER_MAX
#define EPUB_EXTRACT_MAX (EPUB_MANIFEST_MAX + 4)

struct epub_manifest_item {
    char id[64];
    char href[192];
    char media_type[64];
    char properties[96];
    bool readable;
    bool image;
    bool navigation;
};

static char epub_xml[EPUB_XML_SIZE];
static struct epub_manifest_item manifest[EPUB_MANIFEST_MAX];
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
static struct crazypod_epub_navigation_entry
    navigation_entries[EPUB_CHAPTER_MAX];
static struct crazypod_epub_cache_book cache_book;
static char chapter_title_buffer[4096];
static char chapter_paths[EPUB_CHAPTER_MAX][MAX_PATH];
static char epub_title[96];
static char epub_author[96];
static char epub_cover_source[MAX_PATH];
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
    end = strchr(rootfile, '>');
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
    int image_count = 0;

    manifest_count = 0;
    manifest_readable_count = 0;
    while(manifest_count < EPUB_MANIFEST_MAX &&
          (cursor = crazypod_epub_find_start_tag(cursor, "item")) != NULL) {
        const char *end = strchr(cursor, '>');
        struct epub_manifest_item *item = &manifest[manifest_count];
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
            item->image =
                strncmp(item->media_type, "image/", 6) == 0;
            item->navigation =
                crazypod_epub_token_contains(item->properties, "nav") ||
                strcmp(item->media_type,
                       "application/x-dtbncx+xml") == 0;
            /*
             * Keep only what reading needs. A complete-series
             * package lists hundreds of images, fonts and
             * stylesheets; retaining them all would push the
             * later chapters out of the manifest table.
             */
            if(item->readable || item->navigation) {
                if(item->readable)
                    ++manifest_readable_count;
                ++manifest_count;
            }
            else if(item->image &&
                    (crazypod_epub_token_contains(
                         item->properties, "cover-image") ||
                     crazypod_epub_html_find_ascii(
                         item->id, "cover") != NULL ||
                     crazypod_epub_html_find_ascii(
                         item->href, "cover") != NULL ||
                     image_count < EPUB_MANIFEST_IMAGE_MAX)) {
                ++image_count;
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
                manifest[i].id);
            int slot = (int)(hash &
                (EPUB_MANIFEST_INDEX_SIZE - 1));

            while(manifest_index[slot] >= 0 &&
                  strcmp(manifest[manifest_index[slot]].id,
                         manifest[i].id) != 0)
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
        if(strcmp(manifest[manifest_index[slot]].id, id) == 0)
            return &manifest[manifest_index[slot]];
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

    if(tag == NULL || (start = strchr(tag, '>')) == NULL)
        return false;
    ++start;
    end = strchr(start, '<');
    return end != NULL &&
        crazypod_epub_html_copy_markup_text(output, size, start, end);
}

static const struct epub_manifest_item *cover_manifest_item(void)
{
    const struct epub_manifest_item *fallback = NULL;
    const char *cursor;
    char cover_id[64];
    int i;

    cover_id[0] = '\0';
    cursor = epub_xml;
    while((cursor = crazypod_epub_find_start_tag(cursor, "meta")) != NULL) {
        const char *end = strchr(cursor, '>');
        char name[64];
        if(end == NULL)
            break;
        name[0] = '\0';
        if(crazypod_epub_extract_attribute(cursor, end, "name",
                             name, sizeof(name)) &&
           crazypod_epub_ascii_equal(name, "cover"))
            crazypod_epub_extract_attribute(cursor, end, "content",
                              cover_id, sizeof(cover_id));
        cursor = end + 1;
    }

    for(i = 0; i < manifest_count; ++i) {
        const struct epub_manifest_item *item = &manifest[i];
        if(!item->image)
            continue;
        if(crazypod_epub_token_contains(item->properties, "cover-image"))
            return item;
        if(cover_id[0] != '\0' &&
           strcmp(item->id, cover_id) == 0)
            fallback = item;
        else if(fallback == NULL &&
                (crazypod_epub_html_find_ascii(item->id, "cover") != NULL ||
                 crazypod_epub_html_find_ascii(item->href, "cover") != NULL))
            fallback = item;
    }
    return fallback;
}

static void parse_package_details(const char *root,
                                  const char *opf_directory)
{
    const struct epub_manifest_item *cover;
    const char *cursor;

    epub_title[0] = '\0';
    epub_author[0] = '\0';
    epub_cover_source[0] = '\0';
    element_text(epub_xml, "title",
                 epub_title, sizeof(epub_title));
    element_text(epub_xml, "creator",
                 epub_author, sizeof(epub_author));

    cover = cover_manifest_item();
    if(cover != NULL)
        crazypod_epub_resolve_href(epub_cover_source, sizeof(epub_cover_source),
                     root, opf_directory, cover->href);

    if(epub_cover_source[0] != '\0')
        return;

    cursor = epub_xml;
    while((cursor = crazypod_epub_find_start_tag(cursor, "reference")) != NULL) {
        const char *end = strchr(cursor, '>');
        char type[64];
        char href[192];
        if(end == NULL)
            break;
        type[0] = '\0';
        href[0] = '\0';
        if(crazypod_epub_extract_attribute(cursor, end, "type",
                             type, sizeof(type)) &&
           crazypod_epub_token_contains(type, "cover") &&
           crazypod_epub_extract_attribute(cursor, end, "href",
                             href, sizeof(href)) &&
           crazypod_epub_resolve_href(epub_cover_source,
                        sizeof(epub_cover_source),
                        root, opf_directory, href))
            return;
        cursor = end + 1;
    }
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
    count = read(fd, chapter_title_buffer,
                 sizeof(chapter_title_buffer) - 1);
    close(fd);
    if(count <= 0)
        return false;
    chapter_title_buffer[count] = '\0';
    start = crazypod_epub_html_find_ascii(chapter_title_buffer, "<title");
    if(start == NULL)
        start = crazypod_epub_html_find_ascii(chapter_title_buffer, "<h1");
    if(start == NULL || (start = strchr(start, '>')) == NULL)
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
              epub_xml, navigation_entries, EPUB_CHAPTER_MAX)
        : crazypod_epub_navigation_parse_ncx(
              epub_xml, navigation_entries, EPUB_CHAPTER_MAX);
    for(i = 0; i < count; ++i) {
        int chapter = chapter_index_for_href(
            root, directory, navigation_entries[i].href);
        if(chapter >= 0) {
            snprintf(epub_chapters[chapter].title,
                     sizeof(epub_chapters[chapter].title),
                     "%s", navigation_entries[i].title);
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
        if(crazypod_epub_token_contains(manifest[i].properties, "nav"))
            navigation = &manifest[i];
        else if(strcmp(manifest[i].media_type,
                       "application/x-dtbncx+xml") == 0)
            ncx = &manifest[i];
    }
    if(navigation == NULL)
        navigation = ncx;
    if(navigation == NULL ||
       !crazypod_epub_resolve_href(navigation_path, sizeof(navigation_path),
                     root, opf_directory, navigation->href) ||
       !read_text_file(navigation_path))
        return;

    apply_navigation(
        root, navigation_path,
        crazypod_epub_token_contains(navigation->properties, "nav"));
}

static bool build_epub_text(const char *root, const char *opf_path,
                            const char *temporary)
{
    char opf_directory[MAX_PATH];
    const char *cursor;
    int output_fd;
    bool wrote = false;
    uint32_t output_offset = 0;
    int chapters_done = 0;
    int last_percent = 72;

    epub_chapter_count = 0;
    memset(epub_chapters, 0, sizeof(epub_chapters));
    memset(chapter_title_from_navigation, 0,
           sizeof(chapter_title_from_navigation));
    navigation_chapter_hint = 0;
    if(!read_text_file(opf_path))
        return false;
    parse_manifest();
    crazypod_epub_directory_of(
        opf_directory, sizeof(opf_directory), opf_path);
    parse_package_details(root, opf_directory);
    output_fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(output_fd < 0)
        return false;
    cursor = epub_xml;
    while((cursor = crazypod_epub_find_start_tag(
               cursor, "itemref")) != NULL) {
        const char *end = strchr(cursor, '>');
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
                uint32_t chapter_offset;
                uint32_t chapter_written = 0;
                bool appended;

                /* Track the offset ourselves instead of an
                 * lseek per chapter. */
                chapter_offset = output_offset + (wrote ? 2 : 0);
                appended = crazypod_epub_html_append_text(
                    chapter, output_fd, wrote, &chapter_written);
                output_offset += chapter_written;
                if(appended) {
                    if(epub_chapter_count < EPUB_CHAPTER_MAX) {
                        struct crazypod_epub_cache_chapter
                            *entry = &epub_chapters[
                                epub_chapter_count++];

                        entry->offset = chapter_offset;
                        snprintf(
                            chapter_paths[epub_chapter_count - 1],
                            sizeof(chapter_paths[0]),
                            "%s", chapter);
                        /*
                         * Navigation titles overwrite these
                         * below, so only fall back to opening
                         * each chapter file for its <title>
                         * when navigation has no title for it.
                         * That removes 301 extra opens for a
                         * complete-series book with an NCX.
                         */
                        chapter_title_from_href(
                            entry->title, sizeof(entry->title),
                            item->href);
                    }
                    wrote = true;
                    ++chapters_done;
                    /*
                     * Keep the progress screen alive during
                     * the long extraction. Reporting only on
                     * a percent change bounds redraws to the
                     * 72-87 range; before, the screen sat at
                     * 72% for the whole build and looked
                     * frozen, so the book was restarted and
                     * the cache never landed.
                     */
                    if(manifest_readable_count > 0) {
                        int percent = 72 + chapters_done * 15 /
                            manifest_readable_count;

                        if(percent > 87)
                            percent = 87;
                        if(percent > last_percent) {
                            last_percent = percent;
                            report_prepare_progress(
                                percent,
                                CP_TR("Building readable text"));
                        }
                    }
                }
            }
        }
        cursor = end + 1;
    }
    if(wrote) {
        int i;

        parse_navigation(root, opf_directory);
        for(i = 0; i < epub_chapter_count; ++i) {
            char html_title[96];

            if(chapter_title_from_navigation[i])
                continue;
            if(chapter_title_from_html(
                   html_title, sizeof(html_title),
                   chapter_paths[i]))
                snprintf(epub_chapters[i].title,
                         sizeof(epub_chapters[i].title),
                         "%s", html_title);
        }
    }
    if(fsync(output_fd) < 0)
        wrote = false;
    close(output_fd);
    return wrote;
}

static bool prepare_epub_resources(const char *epub_path,
                                   const char *extract_root,
                                   const char *opf_path)
{
    char opf_directory[MAX_PATH];
    int count = 0;
    int i;

    if(!read_text_file(opf_path))
        return false;
    parse_manifest();
    crazypod_epub_directory_of(opf_directory, sizeof(opf_directory), opf_path);
    parse_package_details(extract_root, opf_directory);

    for(i = 0; i < manifest_count && count < EPUB_EXTRACT_MAX; ++i) {
        char resolved[MAX_PATH];

        if(!manifest[i].readable &&
           !manifest[i].navigation)
            continue;
        if(crazypod_epub_resolve_href(resolved, sizeof(resolved),
                        extract_root, opf_directory,
                        manifest[i].href) &&
           crazypod_epub_extraction_archive_name(
               epub_extract_entries[count], MAX_PATH,
               extract_root, resolved))
            ++count;
    }
    if(epub_cover_source[0] != '\0' &&
       count < EPUB_EXTRACT_MAX &&
       crazypod_epub_extraction_archive_name(
           epub_extract_entries[count], MAX_PATH,
           extract_root, epub_cover_source))
        ++count;
    if(count == 0 ||
       !crazypod_epub_extraction_entries(
           epub_path, extract_root,
           epub_extract_entries, count))
        return false;

    if(epub_cover_source[0] != '\0') {
        if(!crazypod_epub_cover_is_image(epub_cover_source)) {
            char cover_entry[MAX_PATH];
            if(crazypod_epub_cover_resolve_document(
                   extract_root, epub_cover_source,
                   sizeof(epub_cover_source)) &&
               crazypod_epub_extraction_archive_name(
                   cover_entry, sizeof(cover_entry),
                   extract_root, epub_cover_source))
                crazypod_epub_extraction_entry(
                    epub_path, extract_root, cover_entry);
        }
    }
    return true;
}

bool crazypod_epub_probe(const char *epub_path,
                         uint32_t source_size,
                         uint32_t source_mtime,
                         char *title, size_t title_size,
                         char *author, size_t author_size,
                         char *cover_path, size_t cover_path_size)
{
    static struct crazypod_epub_cache_info info;
    static struct crazypod_epub_cache_paths paths;
    uint32_t hash = crazypod_epub_cache_path_hash(epub_path);
    static char opf_path[MAX_PATH];
    static char opf_entry[MAX_PATH];
    static char cover_entry[MAX_PATH];
    static char opf_directory[MAX_PATH];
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
           epub_path, source_size, source_mtime, paths.info, &info))
        goto publish;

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
    crazypod_epub_directory_of(opf_directory, sizeof(opf_directory), opf_path);
    parse_package_details(root, opf_directory);

    memset(&info, 0, sizeof(info));
    snprintf(info.title, sizeof(info.title), "%s", epub_title);
    snprintf(info.author, sizeof(info.author), "%s", epub_author);

    if(epub_cover_source[0] != '\0' &&
       (directory_book ||
        (crazypod_epub_extraction_archive_name(
             cover_entry, sizeof(cover_entry),
             paths.probe_root, epub_cover_source) &&
         crazypod_epub_extraction_entry(
             epub_path, paths.probe_root, cover_entry)))) {
        if(!directory_book &&
           !crazypod_epub_cover_is_image(epub_cover_source)) {
            if(crazypod_epub_cover_resolve_document(
                   paths.probe_root, epub_cover_source,
                   sizeof(epub_cover_source)) &&
               crazypod_epub_extraction_archive_name(
                   cover_entry, sizeof(cover_entry),
                   paths.probe_root, epub_cover_source))
                crazypod_epub_extraction_entry(
                    epub_path, paths.probe_root, cover_entry);
        }
        crazypod_epub_cover_persist(
            hash, root, epub_cover_source,
            info.cover_path, sizeof(info.cover_path));
    }
    if(!crazypod_epub_cache_save_info(
           epub_path, source_size, source_mtime, paths.info, &info))
        goto done;

publish:
    if(title != NULL && title_size > 0)
        snprintf(title, title_size, "%s", info.title);
    if(author != NULL && author_size > 0)
        snprintf(author, author_size, "%s", info.author);
    if(cover_path != NULL && cover_path_size > 0)
        snprintf(cover_path, cover_path_size,
                 "%s", info.cover_path);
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
    uint32_t hash = crazypod_epub_cache_path_hash(epub_path);
    static char opf_path[MAX_PATH];
    static char opf_entry[MAX_PATH];
    int fd;
    off_t size;
    bool directory_book = source_is_directory_book(epub_path);
    const char *root = directory_book ? epub_path : paths.extract_root;
    bool success = false;
    bool text_renamed = false;

    if(directory_book) {
        source_size = directory_fingerprint(epub_path, source_size);
        source_mtime = 0;
    }
    report_prepare_progress(5, CP_TR("Checking book cache"));
    crazypod_epub_cache_paths(epub_path, &paths);
    snprintf(text_path, text_path_size, "%s", paths.text);
    /*
     * The chapter table for this exact book is already in
     * memory (chapter list, re-opening the reader): do not
     * re-read and re-checksum the metadata record from disk
     * every time. USB invalidation forgets this state.
     */
    if(prepared_valid && epub_chapter_count > 0 &&
       prepared_source_size == source_size &&
       prepared_source_mtime == source_mtime &&
       strcmp(prepared_path, epub_path) == 0) {
        if(text_size != NULL)
            *text_size = cache_book.text_size;
        report_prepare_progress(100, CP_TR("Book ready"));
        return true;
    }
    crazypod_epub_cache_ensure_directory();
    if(crazypod_epub_cache_load_book(
           epub_path, source_size, source_mtime, paths.text,
           paths.metadata, &cache_book)) {
        epub_chapter_count = (int)cache_book.chapter_count;
        memcpy(epub_chapters, cache_book.chapters, sizeof(epub_chapters));
        snprintf(epub_title, sizeof(epub_title), "%s", cache_book.title);
        snprintf(epub_author, sizeof(epub_author), "%s", cache_book.author);
        snprintf(epub_cover_source, sizeof(epub_cover_source),
                 "%s", cache_book.cover_path);
        if(text_size != NULL)
            *text_size = cache_book.text_size;
        remember_prepared(epub_path, source_size, source_mtime);
        report_prepare_progress(100, CP_TR("Book ready"));
        return true;
    }
    prepared_valid = false;

    report_prepare_progress(12, CP_TR("Clearing temporary files"));
    if(!directory_book)
        crazypod_epub_extraction_remove_tree(paths.extract_root);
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
    report_prepare_progress(45, CP_TR("Extracting reading order"));
    if(!directory_book &&
       !prepare_epub_resources(
           epub_path, paths.extract_root, opf_path))
        goto done;
    report_prepare_progress(72, CP_TR("Building readable text"));
    if(!build_epub_text(root, opf_path, paths.temporary))
        goto done;
    report_prepare_progress(88, CP_TR("Saving reading cache"));
    fd = open(paths.temporary, O_RDONLY);
    if(fd < 0)
        goto done;
    size = filesize(fd);
    close(fd);
    if(size <= 0 || rename(paths.temporary, text_path) < 0)
        goto done;
    text_renamed = true;

    memset(&cache_book, 0, sizeof(cache_book));
    cache_book.text_size = (uint32_t)size;
    cache_book.chapter_count = (uint32_t)epub_chapter_count;
    snprintf(cache_book.title, sizeof(cache_book.title),
             "%s", epub_title);
    snprintf(cache_book.author, sizeof(cache_book.author),
             "%s", epub_author);
    /*
     * Probing already persisted the cover for this exact
     * source key; copying it again (plus fsync) on first
     * open is wasted disk work.
     */
    if(!(crazypod_epub_cache_load_info(
             epub_path, source_size, source_mtime,
             paths.info, &info) &&
         info.cover_path[0] != '\0' &&
         file_exists(info.cover_path) &&
         snprintf(cache_book.cover_path,
                  sizeof(cache_book.cover_path),
                  "%s", info.cover_path) > 0))
        crazypod_epub_cover_persist(
            hash, root, epub_cover_source,
            cache_book.cover_path,
            sizeof(cache_book.cover_path));
    memcpy(cache_book.chapters, epub_chapters, sizeof(cache_book.chapters));
    success = crazypod_epub_cache_save_book(
        epub_path, source_size, source_mtime, paths.metadata, &cache_book);
    if(success)
        remember_prepared(epub_path, source_size, source_mtime);
    if(success && text_size != NULL)
        *text_size = cache_book.text_size;
    if(success) {
        memset(&info, 0, sizeof(info));
        snprintf(info.title, sizeof(info.title),
                 "%s", cache_book.title);
        snprintf(info.author, sizeof(info.author),
                 "%s", cache_book.author);
        snprintf(info.cover_path, sizeof(info.cover_path),
                 "%s", cache_book.cover_path);
        crazypod_epub_cache_save_info(
            epub_path, source_size, source_mtime, paths.info, &info);
    }

done:
    report_prepare_progress(
        94,
        success ? CP_TR("Cleaning temporary files")
                : CP_TR("Cleaning failed import"));
    if(!text_renamed)
        remove(paths.temporary);
    /* Never remove a directory book: root is the user's
     * own folder, not a temporary extraction tree. */
    if(!directory_book)
        crazypod_epub_extraction_remove_tree(paths.extract_root);
    report_prepare_progress(
        100,
        success ? CP_TR("Book cache ready")
                : CP_TR("Could not prepare book"));
    return success;
}

void crazypod_epub_text_path(const char *epub_path,
                             char *text_path,
                             size_t text_path_size)
{
    struct crazypod_epub_cache_paths paths;

    if(text_path == NULL || text_path_size == 0)
        return;
    crazypod_epub_cache_paths(epub_path, &paths);
    snprintf(text_path, text_path_size, "%s", paths.text);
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
                             char *author, size_t author_size,
                             char *cover_path, size_t cover_path_size)
{
    if(title != NULL && title_size > 0)
        snprintf(title, title_size, "%s", cache_book.title);
    if(author != NULL && author_size > 0)
        snprintf(author, author_size, "%s", cache_book.author);
    if(cover_path != NULL && cover_path_size > 0)
        snprintf(cover_path, cover_path_size,
                 "%s", cache_book.cover_path);
}

void crazypod_epub_remove_cache(const char *epub_path)
{
    if(prepared_valid &&
       strcmp(prepared_path, epub_path) == 0)
        prepared_valid = false;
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

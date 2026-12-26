#include "config.h"

#include "../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "dir.h"
#include "file.h"
#include "kernel.h"

#include "../crazypod_photos.h"
#include "crazypod_photo_catalog.h"

#define PHOTO_DIRECTORY "/Pictures"
#define PHOTO_DIRECTORY_DEPTH 4
#define PHOTO_STATE_DIRECTORY "/.crazypod"
#define PHOTO_FAVORITES_PATH PHOTO_STATE_DIRECTORY "/photo-favorites.cfg"
#define PHOTO_FAVORITES_TMP PHOTO_STATE_DIRECTORY "/photo-favorites.tmp"
#define PHOTO_CACHE_DIRECTORY PHOTO_STATE_DIRECTORY "/cache"
#define PHOTO_CATALOG_PATH PHOTO_CACHE_DIRECTORY "/photo-catalog.bin"
#define PHOTO_CATALOG_TMP PHOTO_CACHE_DIRECTORY "/photo-catalog.tmp"
#define MEDIA_INVALID_PATH PHOTO_CACHE_DIRECTORY "/media.invalid"
#define PHOTO_CATALOG_MAGIC 0x43505043u
#define PHOTO_CATALOG_VERSION 2u

struct photo_catalog_header {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_size;
    uint32_t count;
    uint32_t checksum;
};

static struct crazypod_photo_catalog_entry
    entries[CRAZYPOD_PHOTO_MAX_FILES];
static int entry_count;
static int favorites;
/* Shared by load_favorites/save_favorites, which never run at the
 * same time; batching avoids one read/write call per byte or line. */
static char favorites_io_buffer[4096];

static uint32_t checksum_update(uint32_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = data;

    while(size-- > 0) {
        hash ^= *bytes++;
        hash *= 16777619u;
    }
    return hash;
}

static uint32_t catalog_checksum(
    const struct photo_catalog_header *source)
{
    struct photo_catalog_header header = *source;
    uint32_t hash = 2166136261u;

    header.checksum = 0;
    hash = checksum_update(hash, &header, sizeof(header));
    return checksum_update(
        hash, entries,
        (size_t)header.count * sizeof(entries[0]));
}

static bool read_exact(int fd, void *data, size_t size)
{
    uint8_t *cursor = data;

    while(size > 0) {
        ssize_t count = read(fd, cursor, size);

        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

static bool write_exact(int fd, const void *data, size_t size)
{
    const uint8_t *cursor = data;

    while(size > 0) {
        ssize_t count = write(fd, cursor, size);

        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

uint32_t crazypod_photo_catalog_key(const char *path)
{
    uint32_t hash = 2166136261u;

    while(path != NULL && *path != '\0') {
        hash ^= (uint8_t)*path++;
        hash *= 16777619u;
    }
    return hash;
}

bool crazypod_photo_catalog_path_supported(const char *path)
{
    const char *extension = path != NULL ? strrchr(path, '.') : NULL;

    return extension != NULL &&
        (strcasecmp(extension, ".jpg") == 0 ||
         strcasecmp(extension, ".jpeg") == 0 ||
         strcasecmp(extension, ".bmp") == 0);
}

static bool directory_supported(const char *name)
{
    const char *extension = name != NULL ? strrchr(name, '.') : NULL;
    size_t length = name != NULL ? strlen(name) : 0;

    if(name == NULL || name[0] == '.')
        return false;
    if(extension != NULL &&
       (strcasecmp(extension, ".photoslibrary") == 0 ||
        strcasecmp(extension, ".photolibrary") == 0 ||
        strcasecmp(extension, ".app") == 0))
        return false;
    return length < 6 ||
        strcasecmp(name + length - 6, "_files") != 0;
}

static bool append_path(char *destination, size_t size,
                        const char *directory, const char *name)
{
    size_t directory_length = strlen(directory);
    size_t name_length = strlen(name);

    if(directory_length + 1 + name_length >= size)
        return false;
    memcpy(destination, directory, directory_length);
    destination[directory_length] = '/';
    memcpy(destination + directory_length + 1, name, name_length + 1);
    return true;
}

static int compare_entries(
    const struct crazypod_photo_catalog_entry *left,
    const struct crazypod_photo_catalog_entry *right)
{
    int path_order;

    if(left->ctime != right->ctime)
        return left->ctime > right->ctime ? -1 : 1;
    if(left->ctime_tenth != right->ctime_tenth)
        return left->ctime_tenth > right->ctime_tenth ? -1 : 1;
    if(left->mtime != right->mtime)
        return left->mtime > right->mtime ? -1 : 1;
    path_order = strcasecmp(left->path, right->path);
    return path_order > 0 ? -1 : path_order < 0 ? 1 : 0;
}

static void insert_entry(const char *path, const struct dirinfo *info)
{
    struct crazypod_photo_catalog_entry entry;
    int position;

    if(entry_count >= CRAZYPOD_PHOTO_MAX_FILES)
        return;
    memset(&entry, 0, sizeof(entry));
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    entry.size = info->size <= 0 ? 0 :
        (uint64_t)info->size > UINT32_MAX ? UINT32_MAX :
        (uint32_t)info->size;
    entry.mtime = info->mtime <= 0 ? 0 :
        (uint64_t)info->mtime > UINT32_MAX ? UINT32_MAX :
        (uint32_t)info->mtime;
    entry.ctime = info->ctime <= 0 ? entry.mtime :
        (uint64_t)info->ctime > UINT32_MAX ? UINT32_MAX :
        (uint32_t)info->ctime;
    entry.ctime_tenth = info->ctime_tenth > 199
        ? 199 : (uint8_t)info->ctime_tenth;
    entry.key = crazypod_photo_catalog_key(entry.path);
    position = entry_count;
    while(position > 0 &&
          compare_entries(&entry, &entries[position - 1]) < 0) {
        entries[position] = entries[position - 1];
        --position;
    }
    entries[position] = entry;
    ++entry_count;
}

static void scan_directory(const char *path, int depth)
{
    DIR *directory;
    struct DIRENT *entry;
    int scanned = 0;

    if(depth > PHOTO_DIRECTORY_DEPTH ||
       entry_count >= CRAZYPOD_PHOTO_MAX_FILES)
        return;
    directory = opendir(path);
    if(directory == NULL)
        return;
    while(entry_count < CRAZYPOD_PHOTO_MAX_FILES &&
          (entry = readdir(directory)) != NULL) {
        struct dirinfo info;
        char child[MAX_PATH];

        if(strcmp(entry->d_name, ".") == 0 ||
           strcmp(entry->d_name, "..") == 0 ||
           entry->d_name[0] == '.')
            continue;
        if(!append_path(child, sizeof(child), path, entry->d_name))
            continue;
        info = dir_get_info(directory, entry);
        if(info.attribute & ATTR_DIRECTORY) {
            if(directory_supported(entry->d_name))
                scan_directory(child, depth + 1);
        }
        else if(crazypod_photo_catalog_path_supported(child))
            insert_entry(child, &info);
        /* Yield per 16 scanned items. Keying this off entry_count
         * yielded on every item while entry_count sat at a multiple
         * of 16 (including 0). */
        if((++scanned & 15) == 0)
            yield();
    }
    closedir(directory);
}

static void match_favorite_line(char *line, int used)
{
    int index;

    if(used <= 0)
        return;
    line[used] = '\0';
    for(index = 0; index < entry_count; ++index) {
        if(strcmp(entries[index].path, line) == 0) {
            if(!entries[index].favorite) {
                entries[index].favorite = true;
                ++favorites;
            }
            break;
        }
    }
}

static void load_favorites(void)
{
    char line[MAX_PATH];
    int fd;
    int used = 0;

    favorites = 0;
    fd = open(PHOTO_FAVORITES_PATH, O_RDONLY);
    if(fd < 0)
        return;
    while(true) {
        ssize_t count = read(fd, favorites_io_buffer,
                             sizeof(favorites_io_buffer));
        ssize_t offset;

        if(count <= 0) {
            /* EOF or error: flush any partial last line. */
            match_favorite_line(line, used);
            break;
        }
        for(offset = 0; offset < count; ++offset) {
            char character = favorites_io_buffer[offset];

            if(character == '\r')
                continue;
            if(character != '\n' && used < MAX_PATH - 1) {
                line[used++] = character;
                continue;
            }
            /* Newline, or a character past a full line: flush the
             * line and drop that character, as before. */
            match_favorite_line(line, used);
            used = 0;
        }
    }
    close(fd);
}

static bool save_favorites(void)
{
    bool complete = true;
    int fd;
    int index;

    mkdir(PHOTO_STATE_DIRECTORY);
    fd = open(PHOTO_FAVORITES_TMP,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    {
        size_t buffered = 0;

        for(index = 0; complete && index < entry_count; ++index) {
            size_t length;

            if(!entries[index].favorite)
                continue;
            length = strlen(entries[index].path) + 1;
            if(buffered + length > sizeof(favorites_io_buffer)) {
                complete = write_exact(fd, favorites_io_buffer,
                                       buffered);
                buffered = 0;
            }
            if(complete) {
                memcpy(favorites_io_buffer + buffered,
                       entries[index].path, length - 1);
                favorites_io_buffer[buffered + length - 1] = '\n';
                buffered += length;
            }
        }
        if(complete && buffered > 0)
            complete = write_exact(fd, favorites_io_buffer, buffered);
    }
    if(complete)
        complete = fsync(fd) >= 0;
    close(fd);
    if(!complete) {
        remove(PHOTO_FAVORITES_TMP);
        return false;
    }
    if(rename(PHOTO_FAVORITES_TMP, PHOTO_FAVORITES_PATH) < 0) {
        remove(PHOTO_FAVORITES_TMP);
        return false;
    }
    return true;
}

static bool load_catalog(void)
{
    struct photo_catalog_header header;
    bool valid;
    uint32_t index;
    int marker_fd = open(MEDIA_INVALID_PATH, O_RDONLY);
    int fd;

    if(marker_fd >= 0) {
        close(marker_fd);
        return false;
    }
    fd = open(PHOTO_CATALOG_PATH, O_RDONLY);
    if(fd < 0)
        return false;
    valid =
        read_exact(fd, &header, sizeof(header)) &&
        header.magic == PHOTO_CATALOG_MAGIC &&
        header.version == PHOTO_CATALOG_VERSION &&
        header.entry_size == sizeof(entries[0]) &&
        header.count <= CRAZYPOD_PHOTO_MAX_FILES &&
        read_exact(
            fd, entries,
            (size_t)header.count * sizeof(entries[0]));
    close(fd);
    if(!valid || header.checksum != catalog_checksum(&header))
        return false;
    for(index = 0; index < header.count; ++index) {
        if(memchr(entries[index].path, '\0',
                  sizeof(entries[index].path)) == NULL ||
           strncmp(entries[index].path, PHOTO_DIRECTORY "/",
                   sizeof(PHOTO_DIRECTORY)) != 0 ||
           strstr(entries[index].path, "/../") != NULL ||
           !crazypod_photo_catalog_path_supported(
               entries[index].path) ||
           entries[index].key !=
               crazypod_photo_catalog_key(entries[index].path))
            return false;
        entries[index].favorite = false;
    }
    entry_count = (int)header.count;
    load_favorites();
    return true;
}

static bool save_catalog(void)
{
    struct photo_catalog_header header;
    bool complete;
    int fd;

    mkdir(PHOTO_STATE_DIRECTORY);
    mkdir(PHOTO_CACHE_DIRECTORY);
    memset(&header, 0, sizeof(header));
    header.magic = PHOTO_CATALOG_MAGIC;
    header.version = PHOTO_CATALOG_VERSION;
    header.entry_size = sizeof(entries[0]);
    header.count = (uint32_t)entry_count;
    header.checksum = catalog_checksum(&header);
    remove(PHOTO_CATALOG_TMP);
    fd = open(PHOTO_CATALOG_TMP,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    complete =
        write_exact(fd, &header, sizeof(header)) &&
        write_exact(
            fd, entries,
            (size_t)entry_count * sizeof(entries[0]));
    close(fd);
    if(!complete ||
       rename(PHOTO_CATALOG_TMP, PHOTO_CATALOG_PATH) < 0) {
        remove(PHOTO_CATALOG_TMP);
        return false;
    }
    return true;
}

void crazypod_photo_catalog_init(void)
{
    mkdir(PHOTO_DIRECTORY);
    mkdir(PHOTO_STATE_DIRECTORY);
    mkdir(PHOTO_CACHE_DIRECTORY);
    entry_count = 0;
    favorites = 0;
    memset(entries, 0, sizeof(entries));
}

bool crazypod_photo_catalog_load(void)
{
    return load_catalog();
}

void crazypod_photo_catalog_refresh(void)
{
    entry_count = 0;
    favorites = 0;
    memset(entries, 0, sizeof(entries));
    scan_directory(PHOTO_DIRECTORY, 0);
    load_favorites();
    (void)save_catalog();
}

void crazypod_photo_catalog_invalidate(void)
{
    remove(PHOTO_CATALOG_TMP);
    remove(PHOTO_CATALOG_PATH);
}

int crazypod_photo_catalog_count(void)
{
    return entry_count;
}

int crazypod_photo_catalog_favorite_count(void)
{
    return favorites;
}

int crazypod_photo_catalog_favorite_index(int favorite_index)
{
    int index;

    if(favorite_index < 0)
        return -1;
    for(index = 0; index < entry_count; ++index) {
        if(entries[index].favorite && favorite_index-- == 0)
            return index;
    }
    return -1;
}

const struct crazypod_photo_catalog_entry *
crazypod_photo_catalog_get(int index)
{
    return index >= 0 && index < entry_count ? &entries[index] : NULL;
}

const char *crazypod_photo_catalog_name(int index)
{
    const struct crazypod_photo_catalog_entry *entry =
        crazypod_photo_catalog_get(index);
    const char *slash;

    if(entry == NULL)
        return "";
    slash = strrchr(entry->path, '/');
    return slash != NULL ? slash + 1 : entry->path;
}

bool crazypod_photo_catalog_toggle_favorite(int index)
{
    struct crazypod_photo_catalog_entry *entry;
    bool previous;

    if(index < 0 || index >= entry_count)
        return false;
    entry = &entries[index];
    previous = entry->favorite;
    entry->favorite = !previous;
    favorites += previous ? -1 : 1;
    if(!save_favorites()) {
        entry->favorite = previous;
        favorites += previous ? 1 : -1;
        return false;
    }
    return true;
}

bool crazypod_photo_catalog_delete(int index)
{
    const char *path;
    size_t path_length;
    bool was_favorite;

    if(index < 0 || index >= entry_count)
        return false;
    path = entries[index].path;
    path_length = strlen(path);
    if(strncmp(path, PHOTO_DIRECTORY "/",
               sizeof(PHOTO_DIRECTORY)) != 0 ||
       strstr(path, "/../") != NULL ||
       (path_length >= 3 &&
        strcmp(path + path_length - 3, "/..") == 0) ||
       !crazypod_photo_catalog_path_supported(path) ||
       remove(path) < 0)
        return false;
    was_favorite = entries[index].favorite;
    if(index + 1 < entry_count)
        memmove(&entries[index], &entries[index + 1],
                (size_t)(entry_count - index - 1) * sizeof(entries[0]));
    --entry_count;
    memset(&entries[entry_count], 0, sizeof(entries[0]));
    if(was_favorite)
        --favorites;
    if(!save_favorites() || !save_catalog())
        crazypod_photo_catalog_invalidate();
    return true;
}

#endif

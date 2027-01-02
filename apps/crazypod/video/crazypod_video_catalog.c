#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dir.h"
#include "file.h"
#include "kernel.h"
#include "pathfuncs.h"

#include "../crazypod_videos.h"
#include "crazypod_video_catalog.h"
#include "crazypod_video_engine.h"

#define VIDEO_DIRECTORY "/Videos"
#define VIDEO_DIRECTORY_DEPTH 4
#define VIDEO_STATE_DIRECTORY "/.crazypod"
#define VIDEO_STATE_PATH VIDEO_STATE_DIRECTORY "/video-resume.bin"
#define VIDEO_STATE_TMP VIDEO_STATE_DIRECTORY "/video-resume.tmp"
#define VIDEO_STATE_MAGIC 0x43505652u
#define VIDEO_STATE_VERSION 1u
#define VIDEO_CACHE_DIRECTORY VIDEO_STATE_DIRECTORY "/cache"
#define VIDEO_CATALOG_PATH VIDEO_CACHE_DIRECTORY "/video-catalog.bin"
#define VIDEO_CATALOG_TMP VIDEO_CACHE_DIRECTORY "/video-catalog.tmp"
#define MEDIA_INVALID_PATH VIDEO_CACHE_DIRECTORY "/media.invalid"
#define VIDEO_CATALOG_MAGIC 0x43505643u
/* Version 2: MP4-family files are now listed (with an explicit
 * not-playable message on open), so a version 1 cache that
 * filtered them out must be rescanned once. The rescan happens
 * on first Videos entry, not at boot. */
#define VIDEO_CATALOG_VERSION 2u

struct video_resume_file_header {
    uint32_t magic;
    uint16_t version;
    uint16_t entry_size;
    uint32_t count;
};

struct video_resume_disk_entry {
    char path[MAX_PATH];
    uint32_t size;
    uint32_t mtime;
    uint32_t resume_ticks;
    uint32_t duration_ticks;
};

struct video_catalog_header {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_size;
    uint32_t count;
    uint32_t checksum;
};

static struct crazypod_video_catalog_entry
    entries[CRAZYPOD_VIDEO_MAX_FILES];
static int entry_count;
/* Disk records are read/written in batches instead of one call per
 * 276-byte record. Shared by the state/catalog load/save paths,
 * which never run at the same time. */
#define VIDEO_DISK_BATCH_RECORDS 16
static struct video_resume_disk_entry
    disk_batch[VIDEO_DISK_BATCH_RECORDS];

static uint32_t checksum_update(uint32_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = data;

    while(size-- > 0) {
        hash ^= *bytes++;
        hash *= 16777619u;
    }
    return hash;
}

static bool write_exact(int fd, const void *data, size_t size)
{
    const uint8_t *cursor = data;

    while(size > 0) {
        ssize_t written = write(fd, cursor, size);
        if(written <= 0)
            return false;
        cursor += written;
        size -= (size_t)written;
    }
    return true;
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

bool crazypod_video_catalog_path_supported(const char *path)
{
    return crazypod_video_engine_path_supported(path);
}

static int compare_entries(
    const struct crazypod_video_catalog_entry *left,
    const struct crazypod_video_catalog_entry *right)
{
    int result = strcasecmp(left->name, right->name);

    return result != 0 ? result : strcasecmp(left->path, right->path);
}

static void name_from_path(char *name, size_t size, const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    char *extension;

    snprintf(name, size, "%s", base);
    extension = strrchr(name, '.');
    if(extension != NULL)
        *extension = '\0';
}

static void poster_path(char *poster, size_t size, const char *path)
{
    char *extension;

    snprintf(poster, size, "%s", path);
    extension = strrchr(poster, '.');
    if(extension != NULL)
        snprintf(
            extension, size - (size_t)(extension - poster), ".bmp");
}

static void disk_entry_from_catalog(
    struct video_resume_disk_entry *disk_entry,
    const struct crazypod_video_catalog_entry *entry)
{
    memset(disk_entry, 0, sizeof(*disk_entry));
    memcpy(disk_entry->path, entry->path,
           sizeof(disk_entry->path));
    disk_entry->path[sizeof(disk_entry->path) - 1] = '\0';
    disk_entry->size = entry->size;
    disk_entry->mtime = entry->mtime;
    disk_entry->resume_ticks = entry->resume_ticks;
    disk_entry->duration_ticks = entry->duration_ticks;
}

static void insert_entry(const char *path, const struct dirinfo *info)
{
    struct crazypod_video_catalog_entry entry;
    int position;

    if(entry_count >= CRAZYPOD_VIDEO_MAX_FILES)
        return;
    memset(&entry, 0, sizeof(entry));
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    poster_path(entry.poster_path, sizeof(entry.poster_path), path);
    name_from_path(entry.name, sizeof(entry.name), path);
    entry.size = info->size;
    entry.mtime = info->mtime;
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
    struct dirent *entry;
    int scanned = 0;

    if(depth > VIDEO_DIRECTORY_DEPTH ||
       entry_count >= CRAZYPOD_VIDEO_MAX_FILES)
        return;
    directory = opendir(path);
    if(directory == NULL) {
#ifdef SIMULATOR
        if(getenv("CRAZYPOD_SIM_VIDEO_DIAGNOSTICS") != NULL)
            fprintf(stderr, "CrazyPod video catalog: cannot open %s\n", path);
#endif
        return;
    }
    while(entry_count < CRAZYPOD_VIDEO_MAX_FILES &&
          (entry = readdir(directory)) != NULL) {
        struct dirinfo info;
        char child[MAX_PATH];

        /* Skip dot entries before paying for dir_get_info. */
        if(entry->d_name[0] == '.')
            continue;
        if(path_append(child, path, entry->d_name, sizeof(child)) >=
           (int)sizeof(child))
            continue;
        info = dir_get_info(directory, entry);
        if(info.attribute & ATTR_DIRECTORY)
            scan_directory(child, depth + 1);
        else if(crazypod_video_catalog_path_supported(child)) {
#ifdef SIMULATOR
            if(getenv("CRAZYPOD_SIM_VIDEO_DIAGNOSTICS") != NULL)
                fprintf(stderr, "CrazyPod video catalog: found %s\n", child);
#endif
            insert_entry(child, &info);
        }
        if((++scanned & 15) == 0)
            yield();
    }
    closedir(directory);
}

static bool entry_matches(int index, const char *path,
                          uint32_t size, uint32_t mtime)
{
    return entries[index].size == size &&
        entries[index].mtime == mtime &&
        strcmp(entries[index].path, path) == 0;
}

static int index_for_path(
    const char *path, uint32_t size, uint32_t mtime, int hint)
{
    int index;

    /* State records are written in entry order, so record N usually
     * still belongs to entry N; try that slot before scanning. */
    if(hint >= 0 && hint < entry_count &&
       entry_matches(hint, path, size, mtime))
        return hint;
    for(index = 0; index < entry_count; ++index) {
        if(index != hint && entry_matches(index, path, size, mtime))
            return index;
    }
    return -1;
}

static void load_state(void)
{
    struct video_resume_file_header header;
    int fd = open(VIDEO_STATE_PATH, O_RDONLY);
    uint32_t record = 0;

    if(fd < 0)
        return;
    if(!read_exact(fd, &header, sizeof(header)) ||
       header.magic != VIDEO_STATE_MAGIC ||
       header.version != VIDEO_STATE_VERSION ||
       header.entry_size != sizeof(struct video_resume_disk_entry) ||
       header.count > CRAZYPOD_VIDEO_MAX_FILES) {
        close(fd);
        return;
    }
    while(record < header.count) {
        uint32_t chunk = header.count - record;
        size_t want;
        size_t got = 0;
        uint32_t complete;
        uint32_t offset;

        if(chunk > VIDEO_DISK_BATCH_RECORDS)
            chunk = VIDEO_DISK_BATCH_RECORDS;
        want = (size_t)chunk * sizeof(disk_batch[0]);
        while(got < want) {
            ssize_t count = read(fd, (uint8_t *)disk_batch + got,
                                 want - got);

            if(count <= 0)
                break;
            got += (size_t)count;
        }
        /* Apply whole records only; a truncated tail record is
         * dropped, matching the old per-record read. */
        complete = (uint32_t)(got / sizeof(disk_batch[0]));
        for(offset = 0; offset < complete; ++offset) {
            struct video_resume_disk_entry *disk_entry =
                &disk_batch[offset];
            int index;

            if(memchr(disk_entry->path, '\0',
                      sizeof(disk_entry->path)) == NULL)
                continue;
            index = index_for_path(
                disk_entry->path, disk_entry->size,
                disk_entry->mtime, (int)(record + offset));
            if(index >= 0) {
                entries[index].resume_ticks =
                    disk_entry->resume_ticks;
                entries[index].duration_ticks =
                    disk_entry->duration_ticks;
            }
        }
        record += chunk;
        if(got < want)
            break;
    }
    close(fd);
}

static bool save_state(void)
{
    struct video_resume_file_header header;
    int fd;
    int index;
    bool complete;

    mkdir(VIDEO_STATE_DIRECTORY);
    fd = open(VIDEO_STATE_TMP, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    header.magic = VIDEO_STATE_MAGIC;
    header.version = VIDEO_STATE_VERSION;
    header.entry_size = sizeof(struct video_resume_disk_entry);
    header.count = (uint32_t)entry_count;
    complete = write_exact(fd, &header, sizeof(header));
    for(index = 0; complete && index < entry_count;) {
        int chunk = entry_count - index;
        int offset;

        if(chunk > VIDEO_DISK_BATCH_RECORDS)
            chunk = VIDEO_DISK_BATCH_RECORDS;
        for(offset = 0; offset < chunk; ++offset)
            disk_entry_from_catalog(&disk_batch[offset],
                                    &entries[index + offset]);
        complete = write_exact(
            fd, disk_batch, (size_t)chunk * sizeof(disk_batch[0]));
        index += chunk;
    }
    if(complete)
        complete = fsync(fd) >= 0;
    close(fd);
    if(!complete) {
        remove(VIDEO_STATE_TMP);
        return false;
    }
    if(rename(VIDEO_STATE_TMP, VIDEO_STATE_PATH) < 0) {
        remove(VIDEO_STATE_TMP);
        return false;
    }
    return true;
}

static uint32_t catalog_checksum(
    const struct video_catalog_header *source)
{
    struct video_catalog_header header = *source;
    struct video_resume_disk_entry disk_entry;
    uint32_t hash = 2166136261u;
    int index;

    header.checksum = 0;
    hash = checksum_update(hash, &header, sizeof(header));
    for(index = 0; index < (int)header.count; ++index) {
        disk_entry_from_catalog(&disk_entry, &entries[index]);
        hash = checksum_update(
            hash, &disk_entry, sizeof(disk_entry));
    }
    return hash;
}

static bool load_catalog(void)
{
    struct video_catalog_header header;
    uint32_t hash;
    uint32_t record = 0;
    int marker_fd = open(MEDIA_INVALID_PATH, O_RDONLY);
    int fd;

    if(marker_fd >= 0) {
        close(marker_fd);
        return false;
    }
    fd = open(VIDEO_CATALOG_PATH, O_RDONLY);
    if(fd < 0)
        return false;
    if(!read_exact(fd, &header, sizeof(header)) ||
       header.magic != VIDEO_CATALOG_MAGIC ||
       header.version != VIDEO_CATALOG_VERSION ||
       header.entry_size != sizeof(struct video_resume_disk_entry) ||
       header.count > CRAZYPOD_VIDEO_MAX_FILES) {
        close(fd);
        return false;
    }
    {
        struct video_catalog_header checksum_header = header;

        checksum_header.checksum = 0;
        hash = checksum_update(
            2166136261u, &checksum_header,
            sizeof(checksum_header));
    }
    while(record < header.count) {
        uint32_t chunk = header.count - record;
        uint32_t offset;

        if(chunk > VIDEO_DISK_BATCH_RECORDS)
            chunk = VIDEO_DISK_BATCH_RECORDS;
        if(!read_exact(fd, disk_batch,
                       (size_t)chunk * sizeof(disk_batch[0]))) {
            close(fd);
            return false;
        }
        for(offset = 0; offset < chunk; ++offset) {
            struct video_resume_disk_entry *disk_entry =
                &disk_batch[offset];
            struct crazypod_video_catalog_entry *entry =
                &entries[record + offset];

            hash = checksum_update(
                hash, disk_entry, sizeof(*disk_entry));
            if(memchr(disk_entry->path, '\0',
                      sizeof(disk_entry->path)) == NULL ||
               disk_entry->path[0] != '/' ||
               !crazypod_video_catalog_path_supported(
                   disk_entry->path)) {
                close(fd);
                return false;
            }
            memset(entry, 0, sizeof(*entry));
            snprintf(entry->path, sizeof(entry->path), "%s",
                     disk_entry->path);
            poster_path(
                entry->poster_path, sizeof(entry->poster_path),
                entry->path);
            name_from_path(
                entry->name, sizeof(entry->name), entry->path);
            entry->size = disk_entry->size;
            entry->mtime = disk_entry->mtime;
            entry->resume_ticks = disk_entry->resume_ticks;
            entry->duration_ticks = disk_entry->duration_ticks;
        }
        record += chunk;
    }
    close(fd);
    if(hash != header.checksum)
        return false;
    entry_count = (int)header.count;
    return true;
}

static bool save_catalog(void)
{
    struct video_catalog_header header;
    bool complete;
    int index;
    int fd;

    mkdir(VIDEO_STATE_DIRECTORY);
    mkdir(VIDEO_CACHE_DIRECTORY);
    memset(&header, 0, sizeof(header));
    header.magic = VIDEO_CATALOG_MAGIC;
    header.version = VIDEO_CATALOG_VERSION;
    header.entry_size = sizeof(disk_batch[0]);
    header.count = (uint32_t)entry_count;
    header.checksum = catalog_checksum(&header);
    remove(VIDEO_CATALOG_TMP);
    fd = open(VIDEO_CATALOG_TMP,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    complete = write_exact(fd, &header, sizeof(header));
    for(index = 0; complete && index < entry_count;) {
        int chunk = entry_count - index;
        int offset;

        if(chunk > VIDEO_DISK_BATCH_RECORDS)
            chunk = VIDEO_DISK_BATCH_RECORDS;
        for(offset = 0; offset < chunk; ++offset)
            disk_entry_from_catalog(&disk_batch[offset],
                                    &entries[index + offset]);
        complete = write_exact(
            fd, disk_batch, (size_t)chunk * sizeof(disk_batch[0]));
        index += chunk;
    }
    if(complete)
        complete = fsync(fd) >= 0;
    close(fd);
    if(!complete ||
       rename(VIDEO_CATALOG_TMP, VIDEO_CATALOG_PATH) < 0) {
        remove(VIDEO_CATALOG_TMP);
        return false;
    }
    return true;
}

void crazypod_video_catalog_init(void)
{
    mkdir(VIDEO_DIRECTORY);
    mkdir(VIDEO_STATE_DIRECTORY);
    mkdir(VIDEO_CACHE_DIRECTORY);
    entry_count = 0;
    memset(entries, 0, sizeof(entries));
}

bool crazypod_video_catalog_load(void)
{
    return load_catalog();
}

void crazypod_video_catalog_refresh(void)
{
    entry_count = 0;
    memset(entries, 0, sizeof(entries));
    scan_directory(VIDEO_DIRECTORY, 0);
    load_state();
    (void)save_catalog();
}

void crazypod_video_catalog_invalidate(void)
{
    remove(VIDEO_CATALOG_TMP);
    remove(VIDEO_CATALOG_PATH);
}

int crazypod_video_catalog_count(void)
{
    return entry_count;
}

const struct crazypod_video_catalog_entry *
crazypod_video_catalog_get(int index)
{
    return index >= 0 && index < entry_count ? &entries[index] : NULL;
}

bool crazypod_video_catalog_update_playback(
    int index, uint32_t resume_ticks, uint32_t duration_ticks)
{
    if(index < 0 || index >= entry_count)
        return false;
    entries[index].resume_ticks = resume_ticks;
    entries[index].duration_ticks = duration_ticks;
    /* Both files are written on purpose (crash consistency between
     * the resume state and the catalog cache); each save is batched
     * internally instead of dropping one write. */
    return save_state() && save_catalog();
}

bool crazypod_video_catalog_delete(int index)
{
    const char *path;
    size_t path_length;

    if(index < 0 || index >= entry_count)
        return false;
    path = entries[index].path;
    path_length = strlen(path);
    if(strncmp(path, VIDEO_DIRECTORY "/",
               sizeof(VIDEO_DIRECTORY)) != 0 ||
       strstr(path, "/../") != NULL ||
       (path_length >= 3 &&
        strcmp(path + path_length - 3, "/..") == 0) ||
       !crazypod_video_catalog_path_supported(path) ||
       remove(path) < 0)
        return false;
    if(index + 1 < entry_count)
        memmove(&entries[index], &entries[index + 1],
                (size_t)(entry_count - index - 1) * sizeof(entries[0]));
    --entry_count;
    memset(&entries[entry_count], 0, sizeof(entries[0]));
    if(!save_state() || !save_catalog())
        crazypod_video_catalog_invalidate();
    return true;
}

#endif

#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "crazypod_checksum.h"
#include "crazypod_notes.h"
#include "dir.h"

#undef opendir
#undef readdir
#undef closedir
#undef dir_get_info
#define DIR posix_dir_t
#include <dirent.h>
#undef DIR

const char *notes_test_root;

const char *crazypod_l10n_text(const char *text)
{
    return text[0] == '\x1f' ? text + 1 : text;
}

/* Directory wrapper used by the notes data layer. */
struct notes_test_directory {
    posix_dir_t *real;
    char path[2048];
    char current[4096];
    struct DIRENT entry;
};

DIR *notes_test_opendir(const char *path)
{
    struct notes_test_directory *directory =
        malloc(sizeof(*directory));

    assert(directory != NULL);
    snprintf(directory->path, sizeof(directory->path),
             "%s%s", notes_test_root, path);
    directory->real = opendir(directory->path);
    if(directory->real == NULL) {
        free(directory);
        return NULL;
    }
    return directory;
}

struct DIRENT *notes_test_readdir(DIR *directory)
{
    struct dirent *entry = readdir(directory->real);

    if(entry == NULL)
        return NULL;
    snprintf(directory->entry.d_name,
             sizeof(directory->entry.d_name),
             "%s", entry->d_name);
    snprintf(directory->current, sizeof(directory->current),
             "%s/%s", directory->path, entry->d_name);
    return &directory->entry;
}

struct dirinfo notes_test_dir_get_info(
    DIR *directory, struct DIRENT *entry)
{
    struct dirinfo info;
    struct stat status;

    (void)entry;
    memset(&info, 0, sizeof(info));
    if(stat(directory->current, &status) == 0) {
        info.size = status.st_size;
        info.mtime = status.st_mtime;
        if(S_ISDIR(status.st_mode))
            info.attribute = ATTR_DIRECTORY;
    }
    return info;
}

int notes_test_closedir(DIR *directory)
{
    int result = closedir(directory->real);

    free(directory);
    return result;
}

/* Legacy on-disk formats, as written by the old editor. */
#define LEGACY_TITLE_SIZE 96
#define LEGACY_BODY_SIZE 4096
#define LEGACY_MAX 64

struct legacy_note_disk {
    uint32_t id;
    uint32_t updated_sequence;
    uint32_t pinned;
    uint32_t deleted;
    char title[LEGACY_TITLE_SIZE];
};

struct legacy_index_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t next_id;
    uint32_t next_sequence;
    struct legacy_note_disk notes[LEGACY_MAX];
    uint32_t checksum;
};

struct legacy_draft_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t source_id;
    char title[LEGACY_TITLE_SIZE];
    char body[LEGACY_BODY_SIZE];
    uint32_t checksum;
};

static void host_path(char *path, size_t size, const char *suffix)
{
    snprintf(path, size, "%s%s", notes_test_root, suffix);
}

static bool host_file_exists(const char *suffix);

static void make_directory(const char *suffix)
{
    char path[2048];

    host_path(path, sizeof(path), suffix);
    assert(mkdir(path, 0700) == 0 || host_file_exists(suffix));
}

static void write_host_file(
    const char *suffix, const void *data, size_t size)
{
    char path[2048];
    FILE *file;

    host_path(path, sizeof(path), suffix);
    file = fopen(path, "wb");
    assert(file != NULL);
    assert(fwrite(data, 1, size, file) == size);
    assert(fclose(file) == 0);
}

static void write_host_text(const char *suffix, const char *text)
{
    write_host_file(suffix, text, strlen(text));
}

static bool host_file_exists(const char *suffix)
{
    char path[2048];
    struct stat status;

    host_path(path, sizeof(path), suffix);
    return stat(path, &status) == 0;
}

static void assert_host_text(const char *suffix, const char *text)
{
    char path[2048];
    char buffer[8192];
    FILE *file;
    size_t count;

    host_path(path, sizeof(path), suffix);
    file = fopen(path, "rb");
    assert(file != NULL);
    count = fread(buffer, 1, sizeof(buffer) - 1, file);
    assert(fclose(file) == 0);
    buffer[count] = '\0';
    assert(strcmp(buffer, text) == 0);
}

static void set_mtime(const char *suffix, time_t when)
{
    char path[2048];
    struct timespec times[2];

    host_path(path, sizeof(path), suffix);
    times[0].tv_sec = when;
    times[0].tv_nsec = 0;
    times[1] = times[0];
    assert(utimensat(AT_FDCWD, path, times, 0) == 0);
}

static const struct crazypod_note *find_title(const char *title)
{
    int i;

    for(i = 0; i < crazypod_notes_count(); ++i) {
        const struct crazypod_note *note = crazypod_note_get(i);

        if(note != NULL && strcmp(note->title, title) == 0)
            return note;
    }
    return NULL;
}

static void write_legacy_data(void)
{
    static struct legacy_index_disk index;
    static struct legacy_draft_disk draft;
    char path[2048];
    FILE *file;

    make_directory("/.crazypod");
    make_directory("/.crazypod/notes");
    memset(&index, 0, sizeof(index));
    index.magic = 0x43504e54u;
    index.version = 1;
    index.size = sizeof(index);
    index.count = 3;
    index.next_id = 4;
    index.next_sequence = 4;
    index.notes[0].id = 1;
    index.notes[0].updated_sequence = 1;
    strcpy(index.notes[0].title, "Shopping");
    index.notes[1].id = 2;
    index.notes[1].updated_sequence = 2;
    index.notes[1].deleted = 1;
    strcpy(index.notes[1].title, "Old");
    index.notes[2].id = 3;
    index.notes[2].updated_sequence = 3;
    strcpy(index.notes[2].title, "Shopping");
    index.checksum = crazypod_checksum_with_zeroed_u32(
        &index, sizeof(index),
        offsetof(struct legacy_index_disk, checksum));
    write_host_file("/.crazypod/notes/index.bin",
                    &index, sizeof(index));
    write_host_text("/.crazypod/notes/1.txt", "milk and eggs");
    write_host_text("/.crazypod/notes/2.txt", "deleted body");
    write_host_text("/.crazypod/notes/3.txt", "second shopping");
    write_host_text("/.crazypod/notes/99.txt", "orphan body");

    memset(&draft, 0, sizeof(draft));
    draft.magic = 0x43504452u;
    draft.version = 1;
    draft.size = sizeof(draft);
    strcpy(draft.title, "Idea");
    strcpy(draft.body, "draft body");
    draft.checksum = crazypod_checksum_with_zeroed_u32(
        &draft, sizeof(draft),
        offsetof(struct legacy_draft_disk, checksum));
    write_host_file("/.crazypod/notes/draft.bin",
                    &draft, sizeof(draft));
    (void)path;
    (void)file;
}

int main(int argc, char **argv)
{
    const struct crazypod_note *note;
    char window[4096];
    char range[64];
    size_t read_count = 0;
    int count;
    int i;

    assert(argc == 2);
    notes_test_root = argv[1];
    assert(mkdir(notes_test_root, 0700) == 0);

    crazypod_notes_init();
    assert(crazypod_notes_count() == 0);

    /* Legacy migration plus computer-copied files. */
    write_legacy_data();
    make_directory("/Notes");
    write_host_text("/Notes/Shopping.txt", "from computer");
    write_host_text("/Notes/Alpha.md", "# Alpha\nhello");
    write_host_text("/Notes/beta.TXT", "beta body");
    write_host_text("/Notes/ignore.png", "not a note");
    write_host_text("/Notes/.hidden.txt", "hidden");
    make_directory("/Notes/Folder.txt");
    set_mtime("/Notes/Alpha.md", 2000000300);
    set_mtime("/Notes/beta.TXT", 2000000200);
    set_mtime("/Notes/Shopping.txt", 2000000100);

    crazypod_notes_scan();
    count = crazypod_notes_count();
    /* Alpha, beta, Shopping (computer), Shopping 2,
     * Shopping 3, Old (Deleted), NOTE 99, Idea (Draft). */
    assert(count == 8);
    note = crazypod_note_get(0);
    assert(note != NULL && strcmp(note->title, "Alpha") == 0);
    assert(note->markdown);
    note = crazypod_note_get(1);
    assert(note != NULL && strcmp(note->title, "beta") == 0);
    assert(!note->markdown);
    assert(find_title("Shopping") != NULL);
    assert(find_title("Shopping 2") != NULL);
    assert(find_title("Shopping 3") != NULL);
    assert(find_title("Old (Deleted)") != NULL);
    assert(find_title("NOTE 99") != NULL);
    assert(find_title("Idea (Draft)") != NULL);
    assert_host_text("/Notes/Shopping.txt", "from computer");
    assert_host_text("/Notes/Shopping 2.txt", "milk and eggs");
    assert_host_text("/Notes/Shopping 3.txt",
                     "second shopping");
    assert_host_text("/Notes/Old (Deleted).txt",
                     "deleted body");
    assert_host_text("/Notes/NOTE 99.txt", "orphan body");
    assert_host_text("/Notes/Idea (Draft).txt", "draft body");
    /* Legacy data is never deleted. */
    assert(host_file_exists("/.crazypod/notes/index.bin"));
    assert(host_file_exists("/.crazypod/notes/1.txt"));
    assert(host_file_exists(
        "/.crazypod/notes/migrated-to-notes-folder"));

    /* Migration is idempotent, even without the marker. */
    crazypod_notes_scan();
    assert(crazypod_notes_count() == count);
    {
        char path[2048];

        host_path(path, sizeof(path),
                  "/.crazypod/notes/migrated-to-notes-folder");
        assert(remove(path) == 0);
    }
    crazypod_notes_scan();
    assert(crazypod_notes_count() == count);
    assert(!host_file_exists("/Notes/Shopping 4.txt"));

    /* Search covers titles and bodies, case-insensitive. */
    assert(crazypod_notes_search_count("ALPHA") == 1);
    assert(crazypod_notes_search_count("milk") == 1);
    note = crazypod_notes_search_get("milk", 0);
    assert(note != NULL &&
           strcmp(note->title, "Shopping 2") == 0);
    assert(crazypod_notes_search_count("no-such-text") == 0);

    /* A note well past 64 KiB reads in segments. */
    {
        char path[2048];
        FILE *file;

        host_path(path, sizeof(path), "/Notes/Big.txt");
        file = fopen(path, "wb");
        assert(file != NULL);
        for(i = 0; i < 6000; ++i)
            fprintf(file, "line %05d abcdefghij\n", i);
        fprintf(file, "final NeedleToken here\n");
        assert(fclose(file) == 0);
    }
    crazypod_notes_scan();
    note = find_title("Big");
    assert(note != NULL && note->size > 65536);
    assert(crazypod_note_line_count(note->id) == 6002);
    assert(crazypod_note_read_window(
        note->id, 4000, window, sizeof(window)));
    assert(strstr(window, "line 04000") != NULL);
    /* Seven-line window: 4000..4006, no more. */
    assert(strstr(window, "line 04006") != NULL);
    assert(strstr(window, "line 04007") == NULL);
    /* Paging backwards rescans from the head correctly. */
    assert(crazypod_note_read_window(
        note->id, 10, window, sizeof(window)));
    assert(strstr(window, "line 00010") != NULL);
    assert(crazypod_note_read_window(
        note->id, 6000, window, sizeof(window)));
    assert(strstr(window, "NeedleToken") != NULL);
    assert(crazypod_note_read_range(
        note->id, 0, range, sizeof(range), &read_count));
    assert(read_count == sizeof(range) - 1);
    assert(strncmp(range, "line 00000", 10) == 0);
    assert(crazypod_notes_search_count("needletoken") == 1);

    /* CRLF and a UTF-8 BOM read as plain lines. */
    write_host_text("/Notes/Windows.txt",
                    "\xef\xbb\xbf" "first\r\nsecond\r\n");
    crazypod_notes_scan();
    note = find_title("Windows");
    assert(note != NULL);
    assert(crazypod_note_read_window(
        note->id, 0, window, sizeof(window)));
    assert(strcmp(window, "first\nsecond\n") == 0);

    /* Wrap matches the reader: 40 half-width units,
     * CJK glyphs count 2. */
    write_host_text("/Notes/Wrap.txt",
                    "1234567890123456789012345678901234567890"
                    "second line");
    write_host_text("/Notes/Cjk.md",
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad\xe6\x96\x87"
                    "\xe4\xb8\xad");
    crazypod_notes_scan();
    note = find_title("Wrap");
    assert(note != NULL && note->markdown == false);
    assert(crazypod_note_line_count(note->id) == 2);
    assert(crazypod_note_read_window(
        note->id, 1, window, sizeof(window)));
    assert(strcmp(window, "second line") == 0);
    note = find_title("Cjk");
    assert(note != NULL && note->markdown);
    assert(crazypod_note_line_count(note->id) == 2);
    assert(crazypod_note_read_window(
        note->id, 1, window, sizeof(window)));
    assert(strcmp(window, "\xe4\xb8\xad") == 0);

    return 0;
}

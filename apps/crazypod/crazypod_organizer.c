#include "config.h"

#include "crazypod_l10n.h"

#ifdef IPOD_6G

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "dir.h"
#include "file.h"

#include "crazypod_organizer.h"

#define CONTACTS_MAX 64
#define EVENTS_MAX 128
#define LOCAL_EVENTS_MAX 64
#define ORGANIZER_LINE_SIZE 384
#define ORGANIZER_DIRECTORY "/.crazypod"
#define CALENDAR_PATH ORGANIZER_DIRECTORY "/calendar.bin"
#define CALENDAR_TEMP_PATH ORGANIZER_DIRECTORY "/calendar.tmp"
#define CALENDAR_MAGIC 0x43504341u
#define CALENDAR_VERSION 1u

struct calendar_event_disk {
    uint32_t id;
    int32_t date;
    char time[16];
    char summary[96];
};

struct calendar_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    struct calendar_event_disk events[LOCAL_EVENTS_MAX];
    uint32_t checksum;
};

static struct crazypod_contact contacts[CONTACTS_MAX];
static struct crazypod_calendar_event events[EVENTS_MAX];
static struct calendar_disk calendar_save_buffer;
static int contact_count;
static int event_count;
static uint32_t next_event_id = 1;
/* Contacts and events load independently: opening
 * Contacts must not parse every calendar file and
 * vice versa. USB invalidation dirties both. */
static bool contacts_loaded;
static bool contacts_dirty = true;
static bool events_loaded;
static bool events_dirty = true;

static uint32_t hash_bytes(uint32_t hash, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    size_t i;

    for(i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

static uint32_t calendar_checksum(const struct calendar_disk *disk)
{
    return hash_bytes(2166136261u, disk,
                      offsetof(struct calendar_disk, checksum));
}

static bool read_exact(int fd, void *buffer, size_t size)
{
    unsigned char *bytes = buffer;
    size_t done = 0;

    while(done < size) {
        ssize_t count = read(fd, bytes + done, size - done);
        if(count <= 0)
            return false;
        done += (size_t)count;
    }
    return true;
}

static bool write_exact(int fd, const void *buffer, size_t size)
{
    const unsigned char *bytes = buffer;
    size_t done = 0;

    while(done < size) {
        ssize_t count = write(fd, bytes + done, size - done);
        if(count <= 0)
            return false;
        done += (size_t)count;
    }
    return true;
}

static bool ends_with_ignore_case(const char *text, const char *suffix)
{
    size_t text_length = strlen(text);
    size_t suffix_length = strlen(suffix);
    size_t i;
    if(text_length < suffix_length)
        return false;
    text += text_length - suffix_length;
    for(i = 0; i < suffix_length; ++i) {
        char left = text[i];
        char right = suffix[i];
        if(left >= 'A' && left <= 'Z')
            left = (char)(left - 'A' + 'a');
        if(right >= 'A' && right <= 'Z')
            right = (char)(right - 'A' + 'a');
        if(left != right)
            return false;
    }
    return true;
}

/*
 * Buffered line reader: vCard/iCalendar files were read
 * one byte per read() call. One file is parsed at a
 * time, so a single static buffer keyed by fd is safe;
 * a new fd (or a reused fd number after close, which
 * the parser always follows with a fresh open at
 * offset 0 while the buffer is drained or reset by
 * the fd change) refills from the current position.
 */
static char read_buffer[4096];
static size_t read_buffer_pos;
static size_t read_buffer_len;
static int read_buffer_fd = -1;

static void read_buffer_reset(void)
{
    read_buffer_fd = -1;
    read_buffer_pos = 0;
    read_buffer_len = 0;
}

static void read_buffer_discard_line(int fd);

static int read_line(int fd, char *line, size_t size)
{
    size_t length = 0;
    bool any = false;

    if(fd != read_buffer_fd) {
        read_buffer_fd = fd;
        read_buffer_pos = 0;
        read_buffer_len = 0;
    }
    for(;;) {
        char value;

        if(length + 1 >= size) {
            /* Overlong line (embedded photo data): the
             * tail is truncated anyway, so skip it by
             * buffer scan instead of byte by byte. */
            read_buffer_discard_line(fd);
            break;
        }
        if(read_buffer_pos >= read_buffer_len) {
            ssize_t count = read(
                fd, read_buffer, sizeof(read_buffer));

            if(count <= 0) {
                read_buffer_fd = -1;
                read_buffer_pos = 0;
                read_buffer_len = 0;
                break;
            }
            read_buffer_pos = 0;
            read_buffer_len = (size_t)count;
        }
        value = read_buffer[read_buffer_pos++];
        any = true;
        if(value == '\n')
            break;
        if(value == '\r')
            continue;
        if(length + 1 < size)
            line[length++] = value;
    }
    line[length] = '\0';
    return any || length > 0 ? (int)length : -1;
}

static bool read_buffer_fill(int fd)
{
    ssize_t count;

    if(fd != read_buffer_fd) {
        read_buffer_fd = fd;
        read_buffer_pos = 0;
        read_buffer_len = 0;
    }
    if(read_buffer_pos < read_buffer_len)
        return true;
    count = read(fd, read_buffer, sizeof(read_buffer));
    if(count <= 0) {
        read_buffer_fd = -1;
        read_buffer_pos = 0;
        read_buffer_len = 0;
        return false;
    }
    read_buffer_pos = 0;
    read_buffer_len = (size_t)count;
    return true;
}

static int read_buffer_peek(int fd)
{
    if(!read_buffer_fill(fd))
        return -1;
    return (unsigned char)read_buffer[read_buffer_pos];
}

/* Discard one physical line by scanning the read buffer
 * for the newline instead of copying byte by byte. */
static void read_buffer_discard_line(int fd)
{
    while(read_buffer_fill(fd)) {
        const char *newline = memchr(
            read_buffer + read_buffer_pos, '\n',
            read_buffer_len - read_buffer_pos);

        if(newline != NULL) {
            read_buffer_pos =
                (size_t)(newline - read_buffer) + 1;
            return;
        }
        read_buffer_pos = read_buffer_len;
    }
}

static bool is_photo_property(const char *line)
{
    static const char name[] = "PHOTO";
    int i;

    for(i = 0; i < 5; ++i) {
        char value = line[i];

        if(value >= 'a' && value <= 'z')
            value = (char)(value - 'a' + 'A');
        if(value != name[i])
            return false;
    }
    return line[5] == ':' || line[5] == ';';
}

static int read_unfolded_line(int fd, char *line, size_t size,
                              char *pending, bool *has_pending)
{
    char next[ORGANIZER_LINE_SIZE];
    size_t length;

    if(*has_pending) {
        snprintf(line, size, "%s", pending);
        *has_pending = false;
    }
    else if(read_line(fd, line, size) < 0)
        return -1;

    if(is_photo_property(line)) {
        /* Embedded photos are base64 blobs the parser
         * ignores; skip the value and its folded
         * continuation lines without copying them. No
         * size cap: the whole property is consumed, so
         * following fields still parse. */
        int next;

        line[5] = '\0';
        while((next = read_buffer_peek(fd)) == ' ' ||
              next == '\t')
            read_buffer_discard_line(fd);
        return 5;
    }
    length = strlen(line);
    while(read_line(fd, next, sizeof(next)) >= 0) {
        if(next[0] == ' ' || next[0] == '\t') {
            size_t continuation = strlen(next + 1);
            if(length + continuation + 1 > size)
                continuation = size - length - 1;
            memcpy(line + length, next + 1, continuation);
            length += continuation;
            line[length] = '\0';
        }
        else {
            snprintf(pending, ORGANIZER_LINE_SIZE, "%s", next);
            *has_pending = true;
            break;
        }
    }
    return (int)length;
}

static const char *property_value(const char *line, const char *name)
{
    const char *colon;
    const char *dot;
    size_t length = strlen(name);
    size_t i;

    /* Grouped properties (item1.TEL) and lowercase
     * names are common in exported vCards. */
    dot = strchr(line, '.');
    colon = strchr(line, ':');
    if(dot != NULL && (colon == NULL || dot < colon) &&
       strchr(line, ';') == NULL)
        line = dot + 1;
    for(i = 0; i < length; ++i) {
        char left = line[i];
        char right = name[i];

        if(left >= 'a' && left <= 'z')
            left = (char)(left - 'a' + 'A');
        if(right >= 'a' && right <= 'z')
            right = (char)(right - 'a' + 'A');
        if(left != right)
            return NULL;
    }
    if(line[length] != ':' && line[length] != ';')
        return NULL;
    colon = strchr(line + length, ':');
    return colon != NULL ? colon + 1 : NULL;
}

static bool property_is_quoted_printable(const char *line)
{
    const char *colon = strchr(line, ':');
    const char *cursor;

    if(colon == NULL)
        return false;
    for(cursor = line; cursor < colon; ++cursor) {
        if((cursor[0] == 'Q' || cursor[0] == 'q') &&
           strncasecmp(cursor, "QUOTED-PRINTABLE", 16) == 0)
            return true;
    }
    return false;
}

static int hex_value(char value)
{
    if(value >= '0' && value <= '9')
        return value - '0';
    if(value >= 'a' && value <= 'f')
        return value - 'a' + 10;
    if(value >= 'A' && value <= 'F')
        return value - 'A' + 10;
    return -1;
}

static void copy_text(char *destination, size_t size, const char *source)
{
    size_t used = 0;

    if(size == 0)
        return;
    if(source == NULL)
        source = "";
    while(source[used] != '\0') {
        unsigned char lead = (unsigned char)source[used];
        size_t bytes = lead < 0x80 ? 1 :
            (lead & 0xe0) == 0xc0 ? 2 :
            (lead & 0xf0) == 0xe0 ? 3 :
            (lead & 0xf8) == 0xf0 ? 4 : 1;

        if(used + bytes >= size)
            break;
        memcpy(destination + used, source + used, bytes);
        used += bytes;
    }
    destination[used] = '\0';
}

static bool valid_time_text(const char *time)
{
    int hour;
    int minute;

    if(time == NULL || strlen(time) != 5 || time[2] != ':')
        return false;
    if(time[0] < '0' || time[0] > '9' ||
       time[1] < '0' || time[1] > '9' ||
       time[3] < '0' || time[3] > '9' ||
       time[4] < '0' || time[4] > '9')
        return false;
    hour = (time[0] - '0') * 10 + time[1] - '0';
    minute = (time[3] - '0') * 10 + time[4] - '0';
    return hour <= 23 && minute <= 59;
}

static void copy_unescaped_text(char *destination, size_t size,
                                const char *source)
{
    size_t output = 0;

    if(size == 0)
        return;
    while(source != NULL && *source != '\0' && output + 1 < size) {
        char value = *source++;
        if(value == '\\' && *source != '\0') {
            value = *source++;
            if(value == 'n' || value == 'N')
                value = ' ';
        }
        destination[output++] = value;
    }
    while(output > 0 &&
          ((unsigned char)destination[output] & 0xc0) == 0x80)
        --output;
    destination[output] = '\0';
}

static void copy_property_text(
    char *destination, size_t size, const char *line,
    const char *value)
{
    char decoded[ORGANIZER_LINE_SIZE];
    size_t output = 0;

    if(value == NULL) {
        if(size > 0)
            destination[0] = '\0';
        return;
    }
    if(!property_is_quoted_printable(line)) {
        copy_unescaped_text(destination, size, value);
        return;
    }
    while(*value != '\0' && output + 1 < sizeof(decoded)) {
        if(value[0] == '=' &&
            hex_value(value[1]) >= 0 &&
            hex_value(value[2]) >= 0) {
            decoded[output++] = (char)(
                hex_value(value[1]) * 16 + hex_value(value[2]));
            value += 3;
        }
        else
            decoded[output++] = *value++;
    }
    decoded[output] = '\0';
    copy_unescaped_text(destination, size, decoded);
}

static bool valid_date(int date)
{
    static const int days_per_month[] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };
    int year = date / 10000;
    int month = date / 100 % 100;
    int day = date % 100;
    int maximum;

    if(year < 1970 || year > 2199 ||
       month < 1 || month > 12 || day < 1)
        return false;
    maximum = days_per_month[month - 1];
    if(month == 2 &&
       ((year % 4 == 0 && year % 100 != 0) ||
        year % 400 == 0))
        maximum = 29;
    return day <= maximum;
}

static int compare_event(const struct crazypod_calendar_event *left,
                         const struct crazypod_calendar_event *right)
{
    int result;

    if(left->date != right->date)
        return left->date < right->date ? -1 : 1;
    result = strcmp(left->time, right->time);
    if(result != 0)
        return result;
    return strcmp(left->summary, right->summary);
}

static void sort_events(void)
{
    int i;

    for(i = 1; i < event_count; ++i) {
        struct crazypod_calendar_event value = events[i];
        int position = i;
        while(position > 0 &&
              compare_event(&value, &events[position - 1]) < 0) {
            events[position] = events[position - 1];
            --position;
        }
        events[position] = value;
    }
}

static void load_local_events(void)
{
    static struct calendar_disk disk;
    int fd = open(CALENDAR_PATH, O_RDONLY);
    uint32_t i;

    if(fd < 0)
        return;
    if(!read_exact(fd, &disk, sizeof(disk)) ||
       disk.magic != CALENDAR_MAGIC ||
       disk.version != CALENDAR_VERSION ||
       disk.size != sizeof(disk) ||
       disk.count > LOCAL_EVENTS_MAX ||
       disk.checksum != calendar_checksum(&disk)) {
        close(fd);
        return;
    }
    close(fd);

    for(i = 0; i < disk.count && event_count < EVENTS_MAX; ++i) {
        struct crazypod_calendar_event *event;
        const struct calendar_event_disk *stored = &disk.events[i];

        if(stored->id == 0 || !valid_date(stored->date))
            continue;
        event = &events[event_count++];
        memset(event, 0, sizeof(*event));
        event->id = stored->id;
        event->date = stored->date;
        copy_text(event->time, sizeof(event->time),
                  valid_time_text(stored->time)
                      ? stored->time : "");
        copy_text(event->summary, sizeof(event->summary),
                  stored->summary[0] != '\0'
                      ? stored->summary : CP_TR("Calendar Event"));
        event->editable = true;
        if(event->id >= next_event_id)
            next_event_id = event->id + 1;
    }
}

static bool save_local_events(void)
{
    struct calendar_disk *disk = &calendar_save_buffer;
    int fd;
    int i;
    bool success;

    memset(disk, 0, sizeof(*disk));
    disk->magic = CALENDAR_MAGIC;
    disk->version = CALENDAR_VERSION;
    disk->size = sizeof(*disk);
    for(i = 0; i < event_count &&
               disk->count < LOCAL_EVENTS_MAX; ++i) {
        struct calendar_event_disk *stored;
        if(!events[i].editable || events[i].id == 0)
            continue;
        stored = &disk->events[disk->count++];
        stored->id = events[i].id;
        stored->date = events[i].date;
        copy_text(stored->time, sizeof(stored->time), events[i].time);
        copy_text(stored->summary, sizeof(stored->summary),
                  events[i].summary);
    }
    disk->checksum = calendar_checksum(disk);

    mkdir(ORGANIZER_DIRECTORY);
    fd = open(CALENDAR_TEMP_PATH,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    success = write_exact(fd, disk, sizeof(*disk));
    if(fsync(fd) < 0)
        success = false;
    close(fd);
    return success && rename(CALENDAR_TEMP_PATH, CALENDAR_PATH) == 0;
}

static void parse_vcard(const char *path)
{
    struct crazypod_contact current;
    char line[ORGANIZER_LINE_SIZE];
    char pending[ORGANIZER_LINE_SIZE];
    bool active = false;
    bool has_pending = false;
    int fd = open(path, O_RDONLY);

    if(fd < 0)
        return;
    read_buffer_reset();
    memset(&current, 0, sizeof(current));
    while(read_unfolded_line(fd, line, sizeof(line),
                             pending, &has_pending) >= 0 &&
          contact_count < CONTACTS_MAX) {
        const char *value;
        if(strlen(line) >= 3 &&
           (unsigned char)line[0] == 0xef &&
           (unsigned char)line[1] == 0xbb &&
           (unsigned char)line[2] == 0xbf)
            memmove(line, line + 3, strlen(line + 3) + 1);
        if(strcmp(line, "BEGIN:VCARD") == 0) {
            memset(&current, 0, sizeof(current));
            active = true;
        }
        else if(active && strcmp(line, "END:VCARD") == 0) {
            if(current.name[0] == '\0')
                copy_text(current.name, sizeof(current.name),
                          current.phone[0] != '\0'
                              ? current.phone : CP_TR("Unnamed Contact"));
            contacts[contact_count++] = current;
            active = false;
        }
        else if(active &&
                (value = property_value(line, "FN")) != NULL)
            copy_property_text(
                current.name, sizeof(current.name), line, value);
        else if(active && current.name[0] == '\0' &&
                (value = property_value(line, "N")) != NULL) {
            /* N is Family;Given;... when FN is absent. */
            char structured[128];
            char *separator;

            copy_property_text(
                structured, sizeof(structured), line, value);
            separator = strchr(structured, ';');
            if(separator != NULL && separator[1] != '\0') {
                char given[64];
                char *end;

                copy_text(given, sizeof(given), separator + 1);
                end = strchr(given, ';');
                if(end != NULL)
                    *end = '\0';
                *separator = '\0';
                snprintf(current.name, sizeof(current.name),
                         "%s %s", given, structured);
            }
            else
                copy_text(current.name, sizeof(current.name),
                          structured);
        }
        else if(active && current.phone[0] == '\0' &&
                (value = property_value(line, "TEL")) != NULL) {
            if(strncasecmp(value, "tel:", 4) == 0)
                value += 4;
            copy_property_text(
                current.phone, sizeof(current.phone), line, value);
        }
        else if(active && current.email[0] == '\0' &&
                (value = property_value(line, "EMAIL")) != NULL)
            copy_property_text(
                current.email, sizeof(current.email), line, value);
    }
    close(fd);
}

static int parse_date(const char *value, char *time, size_t time_size)
{
    int year;
    int month;
    int day;
    int i;

    if(value == NULL || strlen(value) < 8 || time_size == 0)
        return 0;
    for(i = 0; i < 8; ++i) {
        if(value[i] < '0' || value[i] > '9')
            return 0;
    }
    year = (value[0] - '0') * 1000 + (value[1] - '0') * 100 +
           (value[2] - '0') * 10 + value[3] - '0';
    month = (value[4] - '0') * 10 + value[5] - '0';
    day = (value[6] - '0') * 10 + value[7] - '0';
    time[0] = '\0';
    if(strlen(value) >= 13 && value[8] == 'T') {
        char candidate[6];

        snprintf(candidate, sizeof(candidate), "%c%c:%c%c",
                 value[9], value[10], value[11], value[12]);
        /* Invalid imported times become all-day instead
         * of displaying/sorting as 25:99. */
        if(valid_time_text(candidate))
            copy_text(time, time_size, candidate);
    }
    return year * 10000 + month * 100 + day;
}

static void parse_ics(const char *path)
{
    struct crazypod_calendar_event current;
    char line[ORGANIZER_LINE_SIZE];
    char pending[ORGANIZER_LINE_SIZE];
    bool active = false;
    bool has_pending = false;
    int fd = open(path, O_RDONLY);

    if(fd < 0)
        return;
    read_buffer_reset();
    memset(&current, 0, sizeof(current));
    while(read_unfolded_line(fd, line, sizeof(line),
                             pending, &has_pending) >= 0 &&
          event_count < EVENTS_MAX) {
        const char *value;
        if(strlen(line) >= 3 &&
           (unsigned char)line[0] == 0xef &&
           (unsigned char)line[1] == 0xbb &&
           (unsigned char)line[2] == 0xbf)
            memmove(line, line + 3, strlen(line + 3) + 1);
        if(strcmp(line, "BEGIN:VEVENT") == 0) {
            memset(&current, 0, sizeof(current));
            active = true;
        }
        else if(active && strcmp(line, "END:VEVENT") == 0) {
            if(valid_date(current.date)) {
                if(current.summary[0] == '\0')
                    copy_text(current.summary, sizeof(current.summary),
                              CP_TR("Calendar Event"));
                current.id = 0;
                current.editable = false;
                events[event_count++] = current;
            }
            active = false;
        }
        else if(active &&
                (value = property_value(line, "DTSTART")) != NULL)
            current.date = parse_date(value, current.time,
                                      sizeof(current.time));
        else if(active &&
                (value = property_value(line, "SUMMARY")) != NULL)
            copy_property_text(current.summary,
                               sizeof(current.summary), line, value);
    }
    close(fd);
}

static void scan_directory(const char *path, const char *suffix,
                           void (*parse)(const char *),
                           const int *count, int maximum)
{
    DIR *directory;
    struct DIRENT *entry;

    if(*count >= maximum)
        return;
    directory = opendir(path);
    if(directory == NULL)
        return;
    while((entry = readdir(directory)) != NULL) {
        /* Domain full: later files cannot contribute,
         * so stop opening them. */
        if(*count >= maximum)
            break;
        char child[MAX_PATH];
        struct dirinfo info;
        int result;
        if(entry->d_name[0] == '.')
            continue;
        /* Suffix first: unrelated files in these folders
         * should not cost a FAT directory query each. */
        if(!ends_with_ignore_case(entry->d_name, suffix))
            continue;
        result = snprintf(child, sizeof(child), "%s/%s",
                          path, entry->d_name);
        if(result <= 0 || result >= (int)sizeof(child))
            continue;
        info = dir_get_info(directory, entry);
        if(!(info.attribute & ATTR_DIRECTORY))
            parse(child);
    }
    closedir(directory);
}

static void scan_contacts(void)
{
    contact_count = 0;
    memset(contacts, 0, sizeof(contacts));
    scan_directory(
        "/Contacts", ".vcf", parse_vcard,
        &contact_count, CONTACTS_MAX);
    contacts_loaded = true;
    contacts_dirty = false;
}

static void scan_events(void)
{
    event_count = 0;
    next_event_id = 1;
    memset(events, 0, sizeof(events));
    load_local_events();
    scan_directory(
        "/Calendars", ".ics", parse_ics,
        &event_count, EVENTS_MAX);
    scan_directory(
        "/Calendar", ".ics", parse_ics,
        &event_count, EVENTS_MAX);
    sort_events();
    events_loaded = true;
    events_dirty = false;
}

void crazypod_organizer_scan(void)
{
    scan_contacts();
    scan_events();
}

void crazypod_contacts_ensure_loaded(void)
{
    if(!contacts_loaded || contacts_dirty)
        scan_contacts();
}

void crazypod_calendar_ensure_loaded(void)
{
    if(!events_loaded || events_dirty)
        scan_events();
}

void crazypod_organizer_ensure_loaded(void)
{
    crazypod_contacts_ensure_loaded();
    crazypod_calendar_ensure_loaded();
}

void crazypod_organizer_invalidate(void)
{
    contacts_dirty = true;
    events_dirty = true;
}

int crazypod_contacts_count(void)
{
    crazypod_contacts_ensure_loaded();
    return contact_count;
}

const struct crazypod_contact *crazypod_contact_get(int index)
{
    crazypod_contacts_ensure_loaded();
    return index >= 0 && index < contact_count ? &contacts[index] : NULL;
}

int crazypod_calendar_event_count(void)
{
    crazypod_calendar_ensure_loaded();
    return event_count;
}

const struct crazypod_calendar_event *crazypod_calendar_event_get(int index)
{
    crazypod_calendar_ensure_loaded();
    return index >= 0 && index < event_count ? &events[index] : NULL;
}

const struct crazypod_calendar_event *crazypod_calendar_event_find(
    uint32_t id)
{
    int i;

    crazypod_calendar_ensure_loaded();
    if(id == 0)
        return NULL;
    for(i = 0; i < event_count; ++i)
        if(events[i].id == id)
            return &events[i];
    return NULL;
}

uint32_t crazypod_calendar_event_add(int date, const char *time,
                                     const char *summary)
{
    struct crazypod_calendar_event *event;
    uint32_t id;
    int local_count = 0;
    int i;

    crazypod_calendar_ensure_loaded();
    if(!valid_date(date) || summary == NULL || summary[0] == '\0' ||
       event_count >= EVENTS_MAX)
        return 0;
    for(i = 0; i < event_count; ++i)
        if(events[i].editable)
            ++local_count;
    if(local_count >= LOCAL_EVENTS_MAX)
        return 0;
    if(next_event_id == 0)
        next_event_id = 1;

    event = &events[event_count++];
    memset(event, 0, sizeof(*event));
    id = next_event_id++;
    event->id = id;
    event->date = date;
    event->editable = true;
    copy_text(event->time, sizeof(event->time), time);
    copy_text(event->summary, sizeof(event->summary), summary);
    sort_events();
    if(!save_local_events()) {
        for(i = 0; i < event_count; ++i) {
            if(events[i].id == id) {
                memmove(&events[i], &events[i + 1],
                        (size_t)(event_count - i - 1) *
                            sizeof(events[0]));
                --event_count;
                break;
            }
        }
        return 0;
    }
    return id;
}

bool crazypod_calendar_event_update(uint32_t id, int date,
                                    const char *time,
                                    const char *summary)
{
    int i;

    crazypod_calendar_ensure_loaded();
    if(id == 0 || !valid_date(date) ||
       summary == NULL || summary[0] == '\0')
        return false;
    for(i = 0; i < event_count; ++i) {
        struct crazypod_calendar_event before;
        if(events[i].id != id || !events[i].editable)
            continue;
        before = events[i];
        events[i].date = date;
        copy_text(events[i].time, sizeof(events[i].time), time);
        copy_text(events[i].summary, sizeof(events[i].summary), summary);
        sort_events();
        if(save_local_events())
            return true;
        for(i = 0; i < event_count; ++i) {
            if(events[i].id == id) {
                events[i] = before;
                sort_events();
                break;
            }
        }
        return false;
    }
    return false;
}

bool crazypod_calendar_event_delete(uint32_t id)
{
    int i;

    crazypod_calendar_ensure_loaded();
    if(id == 0)
        return false;
    for(i = 0; i < event_count; ++i) {
        struct crazypod_calendar_event removed;
        if(events[i].id != id || !events[i].editable)
            continue;
        removed = events[i];
        memmove(&events[i], &events[i + 1],
                (size_t)(event_count - i - 1) *
                    sizeof(events[0]));
        --event_count;
        if(save_local_events())
            return true;
        events[event_count++] = removed;
        sort_events();
        return false;
    }
    return false;
}

#endif

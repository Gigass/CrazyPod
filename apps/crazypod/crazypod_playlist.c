#include "config.h"

#ifdef IPOD_6G

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "core_alloc.h"
#include "metadata.h"
#include "playlist.h"
#include "settings.h"
#include "iap-usb.h"

#include "crazypod_playlist.h"
#include "crazypod_state.h"

static int queue_storage_handle;
static int queue_capacity;
/* Each path is stored once, in original (unshuffled) order. The play
 * order is an index array into it, so shuffling swaps ints instead of
 * copying MAX_PATH rows and queue_replace copies every path once. */
static char (*original_paths)[MAX_PATH];
static int *queue_order;
static int queue_length;
static int queue_index;
static bool queue_started;
static bool queue_shuffle;
static uint32_t shuffle_state = 0x43505f36;
static unsigned queue_generation;
static struct playlist_info queue_info;
static crazypod_queue_audio_hook queue_audio_hook;
static void queue_set_shuffle_locked(bool enabled);

void crazypod_queue_set_audio_hook(crazypod_queue_audio_hook hook)
{
    queue_audio_hook = hook;
}

/* Runs the audio sends for a queue change, on the playback command
 * thread when a hook is registered so the caller never waits on the
 * audio thread. The queue contents are already updated either way. */
static void queue_audio_action(
    enum crazypod_queue_audio_action action,
    unsigned long elapsed, unsigned long offset)
{
    if(queue_audio_hook != NULL) {
        queue_audio_hook(action, elapsed, offset);
        return;
    }
    if(action != CRAZYPOD_QUEUE_AUDIO_PLAY)
        audio_stop();
    if(action != CRAZYPOD_QUEUE_AUDIO_STOP) {
        audio_play(elapsed, offset);
        audio_resume();
    }
}

/* Play-order path for a queue index. Caller holds the queue mutex. */
static const char *queue_path_at(int index)
{
    return original_paths[queue_order[index]];
}

static void queue_lock(void)
{
    mutex_lock(&queue_info.mutex);
}

static void queue_unlock(void)
{
    mutex_unlock(&queue_info.mutex);
}

static bool queue_storage_reserve(int required)
{
    char (*new_original_paths)[MAX_PATH];
    int *new_order;
    size_t row_bytes = sizeof(*original_paths);
    size_t order_bytes;
    size_t bytes;
    int new_capacity;
    int new_handle;

    if(required <= queue_capacity)
        return true;
    if(required <= 0 ||
       (size_t)required >
           SIZE_MAX / (row_bytes + sizeof(int)))
        return false;

    new_capacity = queue_capacity > 0 ? queue_capacity : 64;
    while(new_capacity < required) {
        if(new_capacity > INT_MAX / 2) {
            new_capacity = required;
            break;
        }
        new_capacity *= 2;
    }
    /* Order array first so it stays int-aligned ahead of the rows. */
    order_bytes = (size_t)new_capacity * sizeof(int);
    bytes = order_bytes + (size_t)new_capacity * row_bytes;
    new_handle = core_alloc(bytes);
    if(new_handle <= 0)
        return false;
    core_pin(new_handle);
    new_order = core_get_data(new_handle);
    new_original_paths = (char (*)[MAX_PATH])
        ((char *)new_order + order_bytes);
    if(queue_length > 0) {
        queue_order = core_get_data(queue_storage_handle);
        original_paths = (char (*)[MAX_PATH])
            ((char *)queue_order +
             (size_t)queue_capacity * sizeof(int));
        memcpy(new_order, queue_order,
               (size_t)queue_length * sizeof(int));
        memcpy(new_original_paths, original_paths,
               (size_t)queue_length * row_bytes);
    }
    if(queue_storage_handle > 0) {
        core_unpin(queue_storage_handle);
        queue_storage_handle = core_free(queue_storage_handle);
    }
    queue_storage_handle = new_handle;
    queue_capacity = new_capacity;
    queue_order = new_order;
    original_paths = new_original_paths;
    return true;
}

static int normalize_index(int index, bool allow_repeat)
{
    if(queue_length <= 0)
        return -1;

    if(index >= 0 && index < queue_length)
        return index;

    if(allow_repeat && global_settings.repeat_mode == REPEAT_ALL) {
        index %= queue_length;
        if(index < 0)
            index += queue_length;
        return index;
    }

    return -1;
}

static uint32_t next_random(void)
{
    shuffle_state = shuffle_state * 1664525u + 1013904223u;
    return shuffle_state;
}

static void copy_path(char *destination, const char *source)
{
    size_t length = 0;

    if(source == NULL)
        source = "";
    while(length + 1 < MAX_PATH && source[length] != '\0')
        ++length;
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static bool path_is_disabled_ipod_music(const char *path)
{
    static const char directory[] = "/iPod_Control/Music";
    size_t length = sizeof(directory) - 1;

    return !crazypod_state_read_ipod_music() && path != NULL &&
        strncmp(path, directory, length) == 0 &&
        (path[length] == '\0' || path[length] == '/');
}

void playlist_init(void)
{
    if(queue_storage_handle > 0) {
        core_unpin(queue_storage_handle);
        queue_storage_handle = core_free(queue_storage_handle);
    }
    queue_capacity = 0;
    queue_order = NULL;
    original_paths = NULL;
    memset(&queue_info, 0, sizeof(queue_info));
    mutex_init(&queue_info.mutex);
    queue_info.index = 0;
    queue_info.max_playlist_size = INT_MAX;
    queue_info.fd = -1;
    queue_info.control_fd = -1;
    queue_length = 0;
    queue_index = 0;
    queue_started = false;
    queue_shuffle = false;
    queue_generation = 1;
}

void playlist_shutdown(void)
{
    audio_stop();
}

int playlist_create(const char *dir, const char *file)
{
    (void)dir;
    (void)file;
    queue_lock();
    queue_length = 0;
    queue_index = 0;
    queue_started = false;
    queue_info.amount = 0;
    queue_info.index = 0;
    queue_info.started = false;
    ++queue_generation;
    queue_unlock();
    iap_on_tracks_count(0);
    queue_audio_action(CRAZYPOD_QUEUE_AUDIO_STOP, 0, 0);
    return 0;
}

int playlist_insert_track(struct playlist_info *playlist, const char *filename,
                          int position, bool queued, bool sync)
{
    int count;
    int insert_at;
    int i;

    (void)playlist;
    (void)queued;
    (void)sync;

    queue_lock();
    if(filename == NULL || path_is_disabled_ipod_music(filename) ||
       queue_length == INT_MAX ||
       !queue_storage_reserve(queue_length + 1)) {
        queue_unlock();
        return -1;
    }

    if(position == PLAYLIST_PREPEND || position == PLAYLIST_INSERT_FIRST)
        insert_at = 0;
    else if(position >= 0 && position <= queue_length)
        insert_at = position;
    else
        insert_at = queue_length;

    /* The new track joins the original order at the same position,
     * matching the previous two-array layout. */
    memmove(&original_paths[insert_at + 1],
            &original_paths[insert_at],
            (size_t)(queue_length - insert_at) *
                sizeof(original_paths[0]));
    memmove(&queue_order[insert_at + 1],
            &queue_order[insert_at],
            (size_t)(queue_length - insert_at) * sizeof(int));
    for(i = 0; i <= queue_length; ++i) {
        if(i != insert_at && queue_order[i] >= insert_at)
            ++queue_order[i];
    }
    copy_path(original_paths[insert_at], filename);
    queue_order[insert_at] = insert_at;
    ++queue_length;
    count = queue_length;
    queue_info.amount = queue_length;
    ++queue_generation;
    queue_unlock();
    iap_on_tracks_count(count);
    return insert_at;
}

const char *playlist_peek(int steps, char *buffer, size_t buffer_size)
{
    int index;
    const char *path;

    queue_lock();
    index = normalize_index(queue_index + steps, true);
    if(index < 0) {
        queue_unlock();
        return NULL;
    }

    path = queue_path_at(index);
    if(buffer != NULL && buffer_size > 0) {
        size_t length = strlen(path);

        if(length >= buffer_size)
            length = buffer_size - 1;
        memcpy(buffer, path, length);
        buffer[length] = '\0';
        queue_unlock();
        return buffer;
    }

    /* In this build all no-buffer callers only test existence. Returning a
     * queue pointer after releasing the mutex would reintroduce a lifetime
     * race with shuffle/reallocation. */
    queue_unlock();
    return (const char *)1;
}

bool playlist_check(int steps)
{
    bool valid;

    queue_lock();
    valid = normalize_index(queue_index + steps, false) >= 0;
    queue_unlock();
    return valid;
}

int playlist_next(int steps)
{
    int next;

    queue_lock();
    if(global_settings.repeat_mode == REPEAT_ONE && steps != 0)
        next = queue_index;
    else
        next = normalize_index(queue_index + steps, true);

    if(next < 0) {
        queue_unlock();
        return -1;
    }

    queue_index = next;
    queue_info.index = next;
    queue_unlock();
    return next;
}

bool playlist_next_dir(int direction)
{
    (void)direction;
    return false;
}

void playlist_skip_entry(struct playlist_info *playlist, int steps)
{
    int count;
    int index;
    int i;

    (void)playlist;
    queue_lock();
    index = normalize_index(queue_index + steps, false);
    if(index < 0) {
        queue_unlock();
        return;
    }

    {
        int removed = queue_order[index];

        memmove(&queue_order[index], &queue_order[index + 1],
                (size_t)(queue_length - index - 1) * sizeof(int));
        memmove(&original_paths[removed],
                &original_paths[removed + 1],
                (size_t)(queue_length - removed - 1) *
                    sizeof(original_paths[0]));
        for(i = 0; i + 1 < queue_length; ++i) {
            if(queue_order[i] > removed)
                --queue_order[i];
        }
    }

    --queue_length;
    if(queue_length <= 0)
        queue_index = 0;
    else if(queue_index >= queue_length)
        queue_index = queue_length - 1;
    queue_info.amount = queue_length;
    queue_info.index = queue_index;
    ++queue_generation;
    count = queue_length;
    queue_unlock();
    iap_on_tracks_count(count);
}

int playlist_update_resume_info(const struct mp3entry *id3)
{
    queue_lock();
    global_status.resume_index = queue_index;
    if(id3 != NULL) {
        global_status.resume_elapsed = id3->elapsed;
        global_status.resume_offset = id3->offset;
    }
    queue_unlock();
    return 0;
}

static bool queue_start_prepare(int start_index)
{
    int index;

    queue_lock();
    index = normalize_index(start_index, false);
    if(index < 0) {
        queue_unlock();
        return false;
    }

    queue_index = index;
    queue_started = true;
    queue_info.index = index;
    queue_info.started = true;
    queue_unlock();
    return true;
}

void playlist_start(int start_index, unsigned long elapsed,
                    unsigned long offset)
{
    /* Index updates synchronously for optimistic UI; the audio sends
     * run on the playback command thread via the hook. */
    if(queue_start_prepare(start_index))
        queue_audio_action(
            CRAZYPOD_QUEUE_AUDIO_PLAY, elapsed, offset);
}

void crazypod_queue_start_now(int start_index,
                              unsigned long elapsed,
                              unsigned long offset)
{
    if(queue_start_prepare(start_index)) {
        audio_play(elapsed, offset);
        audio_resume();
    }
}

int playlist_amount(void)
{
    int amount;

    queue_lock();
    amount = queue_length;
    queue_unlock();
    return amount;
}

int playlist_get_display_index(void)
{
    int index;

    queue_lock();
    index = queue_length > 0 ? queue_index + 1 : 0;
    queue_unlock();
    return index;
}

int playlist_get_track_info(
    struct playlist_info *playlist, int index,
    struct playlist_track_info *info)
{
    (void)playlist;
    if(info == NULL)
        return -1;
    queue_lock();
    if(index < 0 || index >= queue_length) {
        queue_unlock();
        return -1;
    }
    memset(info, 0, sizeof(*info));
    copy_path(info->filename, queue_path_at(index));
    info->index = index;
    info->display_index = index + 1;
    queue_unlock();
    return 0;
}

struct playlist_info *playlist_get_current(void)
{
    return &queue_info;
}

bool playlist_allow_dirplay(const struct playlist_info *playlist)
{
    (void)playlist;
    return false;
}

int playlist_get_resume_info(int *resume_index)
{
    int result;

    queue_lock();
    if(resume_index != NULL)
        *resume_index = queue_index;
    result = queue_started ? 0 : -1;
    queue_unlock();
    return result;
}

void playlist_resume_track(int start_index, unsigned int crc,
                           unsigned long elapsed, unsigned long offset)
{
    (void)crc;
    playlist_start(start_index, elapsed, offset);
}

static bool queue_replace(const char *const *paths, int count,
                          int start_index, bool preserve_selected,
                          bool force_shuffle, unsigned int seed)
{
    char selected[MAX_PATH];
    bool previous_shuffle;
    uint32_t previous_shuffle_state;
    bool start_playback;
    int i;

    if(count < 0 || (count > 0 && paths == NULL))
        return false;
    queue_lock();
    previous_shuffle = queue_shuffle;
    previous_shuffle_state = shuffle_state;
    if(force_shuffle) {
        shuffle_state ^= (uint32_t)seed + 0x9e3779b9u +
            (shuffle_state << 6) + (shuffle_state >> 2);
        queue_shuffle = true;
        global_settings.playlist_shuffle = true;
    }
    if(count > 0 && !queue_storage_reserve(count)) {
        if(force_shuffle) {
            shuffle_state = previous_shuffle_state;
            queue_shuffle = previous_shuffle;
            global_settings.playlist_shuffle = previous_shuffle;
        }
        queue_unlock();
        return false;
    }
    queue_length = 0;
    queue_index = 0;
    queue_started = false;

    for(i = 0; i < count; ++i) {
        copy_path(original_paths[i], paths[i]);
        queue_order[i] = i;
    }

    queue_length = count;
    queue_info.amount = count;
    queue_info.index = 0;
    queue_info.started = false;

    if(start_index < 0 || start_index >= queue_length)
        start_index = 0;
    if(queue_length > 0 && preserve_selected)
        copy_path(selected, original_paths[start_index]);
    else
        selected[0] = '\0';

    if(queue_shuffle)
        queue_set_shuffle_locked(true);

    if(queue_shuffle && preserve_selected) {
        for(i = 0; i < queue_length; ++i) {
            if(strcmp(queue_path_at(i), selected) == 0) {
                start_index = i;
                break;
            }
        }
    }
    ++queue_generation;
    start_playback = queue_length > 0;
    if(start_playback) {
        queue_index = start_index;
        queue_started = true;
        queue_info.index = start_index;
        queue_info.started = true;
    }
    queue_unlock();
    iap_on_tracks_count(count);
    iap_on_shuffle_state(crazypod_queue_shuffle());
    queue_audio_action(
        start_playback ? CRAZYPOD_QUEUE_AUDIO_STOP_AND_PLAY
                       : CRAZYPOD_QUEUE_AUDIO_STOP,
        0, 0);
    return true;
}

bool crazypod_queue_replace(const char *const *paths, int count,
                            int start_index)
{
    return queue_replace(paths, count, start_index, true, false, 0);
}

bool crazypod_queue_replace_shuffled(const char *const *paths, int count,
                                     unsigned int seed)
{
    return queue_replace(paths, count, 0, false, true, seed);
}

void crazypod_queue_restore_begin(void)
{
    queue_lock();
    queue_length = 0;
    queue_index = 0;
    queue_started = false;
    queue_shuffle = false;
    queue_info.amount = 0;
    queue_info.index = 0;
    queue_info.started = false;
    queue_unlock();
}

bool crazypod_queue_restore_add(const char *path)
{
    bool added = false;

    queue_lock();
    if(path == NULL || path[0] != '/' ||
       path_is_disabled_ipod_music(path) ||
       queue_length == INT_MAX ||
       !queue_storage_reserve(queue_length + 1)) {
        queue_unlock();
        return false;
    }
    copy_path(original_paths[queue_length], path);
    queue_order[queue_length] = queue_length;
    ++queue_length;
    queue_info.amount = queue_length;
    added = true;
    queue_unlock();
    return added;
}

void crazypod_queue_restore_finish(int selected_index, bool shuffled)
{
    queue_lock();
    if(selected_index < 0 || selected_index >= queue_length)
        selected_index = 0;
    queue_index = selected_index;
    queue_shuffle = shuffled;
    queue_info.index = selected_index;
    global_settings.playlist_shuffle = shuffled;
    ++queue_generation;
    queue_unlock();
    iap_on_tracks_count(playlist_amount());
    iap_on_shuffle_state(shuffled);
}

int crazypod_queue_count(void)
{
    return playlist_amount();
}

int crazypod_queue_index(void)
{
    int index;

    queue_lock();
    index = queue_index;
    queue_unlock();
    return index;
}

bool crazypod_queue_copy_path(int index, char *buffer,
                              size_t buffer_size)
{
    bool copied = false;

    if(buffer == NULL || buffer_size == 0)
        return false;
    buffer[0] = '\0';
    queue_lock();
    if(index >= 0 && index < queue_length) {
        const char *path = queue_path_at(index);
        size_t length = strlen(path);

        if(length >= buffer_size)
            length = buffer_size - 1;
        memcpy(buffer, path, length);
        buffer[length] = '\0';
        copied = true;
    }
    queue_unlock();
    return copied;
}

static void queue_set_shuffle_locked(bool enabled)
{
    int current;
    int i;

    if(queue_length <= 0) {
        queue_shuffle = enabled;
        global_settings.playlist_shuffle = enabled;
        return;
    }

    /* Track the current entry by original index so duplicate paths
     * keep pointing at the same queue entry across the reorder. */
    current = queue_order[queue_index];

    if(enabled) {
        for(i = queue_length - 1; i > 0; --i) {
            int candidate = (int)(next_random() % (uint32_t)(i + 1));
            int temporary = queue_order[i];

            queue_order[i] = queue_order[candidate];
            queue_order[candidate] = temporary;
        }
    }
    else {
        for(i = 0; i < queue_length; ++i)
            queue_order[i] = i;
    }

    for(i = 0; i < queue_length; ++i) {
        if(queue_order[i] == current) {
            queue_index = i;
            break;
        }
    }

    queue_info.index = queue_index;
    queue_shuffle = enabled;
    global_settings.playlist_shuffle = enabled;
    ++queue_generation;
}

void crazypod_queue_set_shuffle(bool enabled)
{
    queue_lock();
    queue_set_shuffle_locked(enabled);
    queue_unlock();
    iap_on_shuffle_state(enabled);
}

bool crazypod_queue_shuffle(void)
{
    bool shuffled;

    queue_lock();
    shuffled = queue_shuffle;
    queue_unlock();
    return shuffled;
}

void crazypod_queue_set_repeat(int repeat_mode)
{
    if(repeat_mode < REPEAT_OFF || repeat_mode > REPEAT_ONE)
        repeat_mode = REPEAT_OFF;
    queue_lock();
    global_settings.repeat_mode = repeat_mode;
    /* Repeat does not change queue contents: no generation bump, so
     * state saving only rewrites the small state file. Callers mark
     * the state dirty. */
    queue_unlock();
    iap_on_repeat_state(repeat_mode);
}

int crazypod_queue_repeat(void)
{
    int repeat_mode;

    queue_lock();
    repeat_mode = global_settings.repeat_mode;
    queue_unlock();
    return repeat_mode;
}

unsigned crazypod_queue_generation(void)
{
    unsigned generation;

    queue_lock();
    generation = queue_generation;
    queue_unlock();
    return generation;
}

#endif

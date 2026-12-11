#ifndef CRAZYPOD_PLAYLIST_H
#define CRAZYPOD_PLAYLIST_H

#include <stdbool.h>

#include "file.h"

/* Audio actions the queue needs after its contents change. The queue
 * itself never blocks on the audio thread when a hook is registered:
 * the playback command thread performs these sends in command order.
 * Without a hook (host tests, early boot) they run synchronously. */
enum crazypod_queue_audio_action {
    CRAZYPOD_QUEUE_AUDIO_STOP = 1,
    CRAZYPOD_QUEUE_AUDIO_STOP_AND_PLAY,
    CRAZYPOD_QUEUE_AUDIO_PLAY,
};

typedef void (*crazypod_queue_audio_hook)(
    enum crazypod_queue_audio_action action,
    unsigned long elapsed, unsigned long offset);

void crazypod_queue_set_audio_hook(crazypod_queue_audio_hook hook);
/* Synchronous playlist_start for the playback command thread itself. */
void crazypod_queue_start_now(int start_index,
                              unsigned long elapsed,
                              unsigned long offset);
bool crazypod_queue_replace(const char *const *paths, int count,
                            int start_index);
bool crazypod_queue_replace_shuffled(const char *const *paths, int count,
                                     unsigned int seed);
void crazypod_queue_restore_begin(void);
bool crazypod_queue_restore_add(const char *path);
void crazypod_queue_restore_finish(int selected_index, bool shuffled);
int crazypod_queue_count(void);
int crazypod_queue_index(void);
bool crazypod_queue_copy_path(int index, char *buffer, size_t buffer_size);
void crazypod_queue_set_shuffle(bool enabled);
bool crazypod_queue_shuffle(void);
void crazypod_queue_set_repeat(int repeat_mode);
int crazypod_queue_repeat(void);
/* Bumps only when queue contents or order change, never for repeat. */
unsigned crazypod_queue_generation(void);

#endif

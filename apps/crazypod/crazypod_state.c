#include "config.h"

#ifdef IPOD_6G

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "audio.h"
#include "backlight.h"
#include "dir.h"
#include "file.h"
#include "kernel.h"
#include "metadata.h"
#include "powermgmt.h"
#include "settings.h"
#include "sound.h"
#include "storage.h"
#include "usb.h"

#include "crazypod_audio_shims.h"
#include "crazypod_apps.h"
#include "crazypod_checksum.h"
#include "crazypod_l10n.h"
#include "crazypod_playlist.h"
#include "crazypod_state.h"

#define STATE_DIRECTORY "/.crazypod"
#define STATE_PATH STATE_DIRECTORY "/state.bin"
#define STATE_TEMP_PATH STATE_DIRECTORY "/state.tmp"
#define QUEUE_PATH STATE_DIRECTORY "/queue.m3u8"
#define QUEUE_TEMP_PATH STATE_DIRECTORY "/queue.tmp"
#define STATE_MAGIC 0x43505354u
#define STATE_VERSION 18u
#define STATE_SAVE_INTERVAL (30 * HZ)
/* Settings/queue changes coalesce for this long before the tick
 * writes them, so confirming a setting never fsyncs on the UI
 * thread. Continuous changes still flush at the max delay, and
 * forced saves (shutdown, USB) always write immediately. Crash
 * window: at most STATE_SAVE_MAX_DELAY of changes, typically the
 * debounce interval after the last change. */
#define STATE_SAVE_DEBOUNCE (2 * HZ)
#define STATE_SAVE_MAX_DELAY (10 * HZ)
/* A due save whose disk is asleep waits for the next natural
 * wake (audio refill, browsing, the reader's prefetch batch)
 * instead of spinning the HDD up for one small file, up to
 * this cap from the first pending change. Forced saves
 * (shutdown, USB, screen-off entry) always write at once,
 * and SSD mode never defers: waking flash is cheap. */
#define STATE_SAVE_PIGGYBACK_MAX_DELAY (5 * 60 * HZ)
#define STATE_SAVE_PIGGYBACK_RECHECK (2 * HZ)
#define STATE_SAVE_RETRY_INTERVAL (30 * HZ)
#define STATE_SAVE_MAX_RETRY_SHIFT 3
#define CRAZYPOD_EQ_GAIN_MIN (-240)
#define CRAZYPOD_EQ_GAIN_MAX 240
#define CRAZYPOD_EQ_Q_MIN 1
#define CRAZYPOD_EQ_Q_MAX 64
#define CRAZYPOD_EQ_CUTOFF_MIN 20
#define CRAZYPOD_EQ_CUTOFF_MAX 22040

struct crazypod_state_disk_v1 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    uint32_t checksum;
};

struct crazypod_state_disk_v2 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    uint32_t checksum;
};

struct crazypod_state_disk_v3 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    uint32_t checksum;
};

struct crazypod_state_eq_band_disk {
    int32_t cutoff;
    int32_t q;
    int32_t gain;
};

struct crazypod_state_disk_v4 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t checksum;
};

struct crazypod_state_disk_v5 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t checksum;
};

struct crazypod_state_disk_v6 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[12];
    uint32_t checksum;
};

struct crazypod_state_disk_v7 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    uint32_t checksum;
};

struct crazypod_state_disk_v8 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    uint32_t checksum;
};

struct crazypod_state_disk_v9 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    uint32_t checksum;
};

struct crazypod_state_disk_v10 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    uint32_t checksum;
};

struct crazypod_state_disk_v11 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    int32_t poweroff;
    uint32_t checksum;
};

struct crazypod_state_disk_v12 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    int32_t poweroff;
    int32_t headphone_popup_style;
    uint32_t checksum;
};

struct crazypod_state_disk_v15 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    int32_t poweroff;
    int32_t headphone_popup_style;
    int32_t lyrics_mode;
    uint32_t checksum;
};

/* Version 16 used a 16-entry application menu. Keep its exact layout so
 * devices upgrading to the independent GB / GBC app can migrate settings. */
struct crazypod_state_disk_v16 {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_LEGACY_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    int32_t poweroff;
    int32_t headphone_popup_style;
    int32_t lyrics_mode;
    int32_t read_ipod_music;
    uint32_t checksum;
};

struct crazypod_state_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    int32_t volume;
    int32_t repeat_mode;
    uint32_t shuffled;
    int32_t queue_index;
    uint32_t queue_count;
    uint32_t queue_hash;
    uint32_t elapsed;
    int32_t eq_enabled;
    int32_t bass;
    int32_t treble;
    int32_t balance;
    int32_t brightness;
    int32_t backlight_timeout;
    int32_t backlight_timeout_plugged;
    int32_t lcd_sleep_after_backlight_off;
    int32_t sleeptimer_duration;
    int32_t sleeptimer_on_startup;
    int32_t keypress_restarts_sleeptimer;
    int32_t usb_charging;
    int32_t beep;
    int32_t keyclick;
    int32_t keyclick_repeats;
    int32_t keyclick_hardware;
    int32_t eq_precut;
    struct crazypod_state_eq_band_disk eq_bands[EQ_NUM_BANDS];
    uint32_t menu_count;
    uint32_t menu_enabled_mask;
    uint8_t menu_order[CRAZYPOD_APP_STORAGE_COUNT];
    int32_t reduce_motion;
    int32_t storage_mode;
    int32_t language;
    int32_t poweroff;
    int32_t headphone_popup_style;
    int32_t lyrics_mode;
    int32_t read_ipod_music;
    uint32_t checksum;
};

static unsigned long resume_elapsed;
static unsigned long last_saved_elapsed;
static long last_save_tick;
static long last_save_attempt_tick;
/* When a checkpoint is skipped because the disk has spun
 * down, the next checkpoint check is deferred to this tick
 * instead of leaving the deadline in the past (which pinned
 * the screen-off wait at one tick). last_save_tick is not
 * advanced, so the checkpoint still lands once the disk is
 * active again or a save is forced. */
static long checkpoint_defer_until_tick;
static bool checkpoint_deferred;
static long pending_defer_until_tick;
static bool pending_deferred;
static unsigned saved_queue_generation;
static uint32_t saved_queue_hash;
static uint32_t saved_queue_count;
static int saved_queue_index;
static bool saved_queue_snapshot_valid;
static unsigned state_save_failures;
static bool state_dirty;
static unsigned state_dirty_generation;
static long state_dirty_first_tick;
static long state_dirty_last_tick;
static bool queue_pending_seen;
static long queue_pending_first_tick;
static bool reduce_motion;
/* Queue restore deferred past the lock screen's first
 * frame: reading queue.m3u8 costs one file_exists()
 * FAT lookup per track, which scales with queue size
 * and is the largest unbounded disk cost on the boot
 * path, while the lock screen's first frame does not
 * read the queue (media is inactive until playback
 * starts). crazypod_state_load() records what the
 * restore must reproduce; the UI completes it in its
 * first idle slice after the lock frame, and every
 * entry point that could observe or overwrite the
 * queue (save, resume take/forget) completes it
 * synchronously first. */
static bool queue_restore_pending;
static uint32_t queue_restore_count;
static uint32_t queue_restore_hash;
static int queue_restore_index;
static bool queue_restore_shuffled;
static unsigned long queue_restore_elapsed;
static bool queue_restore_migrated;
static bool lyrics_mode = true;
static bool read_ipod_music = true;
static enum crazypod_headphone_popup_style headphone_popup_style;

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

static long state_save_retry_interval(void)
{
    unsigned shift =
        state_save_failures > 0 ? state_save_failures - 1 : 0;

    if(shift > STATE_SAVE_MAX_RETRY_SHIFT)
        shift = STATE_SAVE_MAX_RETRY_SHIFT;
    return STATE_SAVE_RETRY_INTERVAL << shift;
}

static void state_save_failed(void)
{
    if(state_save_failures <= STATE_SAVE_MAX_RETRY_SHIFT)
        ++state_save_failures;
}

static uint32_t state_checksum(const struct crazypod_state_disk *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk, checksum));
}

static uint32_t state_v15_checksum(
    const struct crazypod_state_disk_v15 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v15, checksum));
}

static uint32_t state_v16_checksum(
    const struct crazypod_state_disk_v16 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v16, checksum));
}

static uint32_t state_v1_checksum(const struct crazypod_state_disk_v1 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v1, checksum));
}

static uint32_t state_v2_checksum(const struct crazypod_state_disk_v2 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v2, checksum));
}

static uint32_t state_v3_checksum(const struct crazypod_state_disk_v3 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v3, checksum));
}

static uint32_t state_v4_checksum(const struct crazypod_state_disk_v4 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v4, checksum));
}

static uint32_t state_v5_checksum(const struct crazypod_state_disk_v5 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v5, checksum));
}

static uint32_t state_v6_checksum(const struct crazypod_state_disk_v6 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v6, checksum));
}

static uint32_t state_v7_checksum(const struct crazypod_state_disk_v7 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v7, checksum));
}

static uint32_t state_v8_checksum(const struct crazypod_state_disk_v8 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v8, checksum));
}

static uint32_t state_v9_checksum(const struct crazypod_state_disk_v9 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v9, checksum));
}

static uint32_t state_v10_checksum(
    const struct crazypod_state_disk_v10 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v10, checksum));
}

static uint32_t state_v11_checksum(
    const struct crazypod_state_disk_v11 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v11, checksum));
}

static uint32_t state_v12_checksum(
    const struct crazypod_state_disk_v12 *state)
{
    return crazypod_checksum_with_zeroed_u32(
        state, sizeof(*state),
        offsetof(struct crazypod_state_disk_v12, checksum));
}

static void expand_legacy_menu_order(
    struct crazypod_state_disk *state, size_t old_checksum_offset)
{
    const size_t menu_offset = offsetof(
        struct crazypod_state_disk, menu_order);
    const size_t old_suffix_offset =
        menu_offset + CRAZYPOD_APP_LEGACY_COUNT;
    const size_t new_suffix_offset = offsetof(
        struct crazypod_state_disk, reduce_motion);
    const size_t suffix_size = old_checksum_offset - old_suffix_offset;

    memmove((unsigned char *)state + new_suffix_offset,
            (unsigned char *)state + old_suffix_offset, suffix_size);
    memset((unsigned char *)state + old_suffix_offset, 0,
           new_suffix_offset - old_suffix_offset);
    state->menu_order[CRAZYPOD_APP_LEGACY_COUNT] = CRAZYPOD_APP_GAMEBOY_RETIRED;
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

static char state_read_buffer[4096];
static size_t state_read_pos;
static size_t state_read_len;
static int state_read_fd = -1;

static int read_line(int fd, char *line, size_t size)
{
    size_t length = 0;
    bool any = false;

    if(fd != state_read_fd) {
        state_read_fd = fd;
        state_read_pos = 0;
        state_read_len = 0;
    }
    for(;;) {
        char character;

        if(state_read_pos >= state_read_len) {
            ssize_t count = read(
                fd, state_read_buffer,
                sizeof(state_read_buffer));

            if(count <= 0) {
                state_read_fd = -1;
                state_read_pos = 0;
                state_read_len = 0;
                break;
            }
            state_read_pos = 0;
            state_read_len = (size_t)count;
        }
        character = state_read_buffer[state_read_pos++];
        any = true;
        if(character == '\n')
            break;
        if(character == '\r')
            continue;
        if(length + 1 < size)
            line[length++] = character;
    }
    line[length] = '\0';
    return any || length > 0 ? (int)length : -1;
}

static void copy_current_eq_settings(struct crazypod_state_disk *state)
{
    int i;

    state->eq_precut = global_settings.eq_precut;
    for(i = 0; i < EQ_NUM_BANDS; ++i) {
        state->eq_bands[i].cutoff =
            global_settings.eq_band_settings[i].cutoff;
        state->eq_bands[i].q = global_settings.eq_band_settings[i].q;
        state->eq_bands[i].gain = global_settings.eq_band_settings[i].gain;
    }
}

static bool load_header(
    struct crazypod_state_disk *state, bool *migrated)
{
    int fd = open(STATE_PATH, O_RDONLY);
    uint32_t header[3];
    bool valid = false;

    *migrated = false;
    if(fd < 0)
        return false;
    if(!read_exact(fd, header, sizeof(header)) ||
       lseek(fd, 0, SEEK_SET) < 0) {
        close(fd);
        return false;
    }

    memset(state, 0, sizeof(*state));
    if(header[0] == STATE_MAGIC &&
       header[1] == STATE_VERSION &&
       header[2] == sizeof(*state)) {
        valid = read_exact(fd, state, sizeof(*state)) &&
                state->checksum == state_checksum(state);
    }
    /* v18 keeps the v17 layout; it only records that the
     * one-time auto-screen-off migration below has run, so
     * a later explicit always-on choice persists. */
    else if(header[0] == STATE_MAGIC &&
            header[1] == 17u &&
            header[2] == sizeof(*state)) {
        valid = read_exact(fd, state, sizeof(*state)) &&
                state->checksum == state_checksum(state);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    /* A development build briefly wrote the expanded layout as v16. Accept
     * it so upgrading from that build does not discard the user's settings. */
    else if(header[0] == STATE_MAGIC &&
            header[1] == 16u &&
            header[2] == sizeof(*state)) {
        valid = read_exact(fd, state, sizeof(*state)) &&
                state->checksum == state_checksum(state);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 16u &&
            header[2] == sizeof(struct crazypod_state_disk_v16)) {
        struct crazypod_state_disk_v16 state_v16;

        valid = read_exact(fd, &state_v16, sizeof(state_v16)) &&
                state_v16.checksum == state_v16_checksum(&state_v16);
        if(valid) {
            memcpy(state, &state_v16,
                   offsetof(struct crazypod_state_disk_v16, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v16, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 15u &&
            header[2] == sizeof(struct crazypod_state_disk_v15)) {
        struct crazypod_state_disk_v15 state_v15;

        valid = read_exact(fd, &state_v15, sizeof(state_v15)) &&
                state_v15.checksum == state_v15_checksum(&state_v15);
        if(valid) {
            memcpy(state, &state_v15,
                   offsetof(struct crazypod_state_disk_v15, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v15, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            (header[1] == 12u || header[1] == 13u ||
             header[1] == 14u) &&
            header[2] == sizeof(struct crazypod_state_disk_v12)) {
        struct crazypod_state_disk_v12 state_v12;

        valid = read_exact(fd, &state_v12, sizeof(state_v12)) &&
                state_v12.checksum == state_v12_checksum(&state_v12);
        if(valid) {
            memcpy(state, &state_v12,
                   offsetof(struct crazypod_state_disk_v12, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v12, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            /* v12 and transient v13 both migrate to the new default. */
            if((header[1] == 12u &&
                state_v12.headphone_popup_style == 1) ||
               (header[1] == 13u &&
                state_v12.headphone_popup_style == 2))
                state->headphone_popup_style =
                    CRAZYPOD_HEADPHONE_POPUP_AIRPODS;
            else if(header[1] < 14u)
                state->headphone_popup_style =
                    CRAZYPOD_HEADPHONE_POPUP_WIRED_EARBUDS;
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 11u &&
            header[2] == sizeof(struct crazypod_state_disk_v11)) {
        struct crazypod_state_disk_v11 state_v11;

        valid = read_exact(fd, &state_v11, sizeof(state_v11)) &&
                state_v11.checksum == state_v11_checksum(&state_v11);
        if(valid) {
            memcpy(state, &state_v11,
                   offsetof(struct crazypod_state_disk_v11, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v11, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 10u &&
            header[2] == sizeof(struct crazypod_state_disk_v10)) {
        struct crazypod_state_disk_v10 state_v10;

        valid = read_exact(fd, &state_v10, sizeof(state_v10)) &&
                state_v10.checksum == state_v10_checksum(&state_v10);
        if(valid) {
            memcpy(state, &state_v10,
                   offsetof(struct crazypod_state_disk_v10, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v10, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 9u &&
            header[2] == sizeof(struct crazypod_state_disk_v9)) {
        struct crazypod_state_disk_v9 state_v9;

        valid = read_exact(fd, &state_v9, sizeof(state_v9)) &&
                state_v9.checksum == state_v9_checksum(&state_v9);
        if(valid) {
            memcpy(state, &state_v9,
                   offsetof(struct crazypod_state_disk_v9, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v9, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->language = CRAZYPOD_LANGUAGE_ENGLISH;
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 8u &&
            header[2] == sizeof(struct crazypod_state_disk_v8)) {
        struct crazypod_state_disk_v8 state_v8;

        valid = read_exact(fd, &state_v8, sizeof(state_v8)) &&
                state_v8.checksum == state_v8_checksum(&state_v8);
        if(valid) {
            memcpy(state, &state_v8,
                   offsetof(struct crazypod_state_disk_v8, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v8, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->storage_mode = 0;
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 7u &&
            header[2] == sizeof(struct crazypod_state_disk_v7)) {
        struct crazypod_state_disk_v7 state_v7;

        valid = read_exact(fd, &state_v7, sizeof(state_v7)) &&
                state_v7.checksum == state_v7_checksum(&state_v7);
        if(valid) {
            memcpy(state, &state_v7,
                   offsetof(struct crazypod_state_disk_v7, checksum));
            expand_legacy_menu_order(
                state, offsetof(struct crazypod_state_disk_v7, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->reduce_motion = 0;
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 6u &&
            header[2] == sizeof(struct crazypod_state_disk_v6)) {
        struct crazypod_state_disk_v6 state_v6;

        valid = read_exact(fd, &state_v6, sizeof(state_v6)) &&
                state_v6.checksum == state_v6_checksum(&state_v6);
        if(valid) {
            size_t menu_count = state_v6.menu_count < 12u
                ? state_v6.menu_count : 12u;
            memcpy(state, &state_v6,
                   offsetof(struct crazypod_state_disk_v6, menu_order));
            memcpy(state->menu_order, state_v6.menu_order, menu_count);
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->menu_count = (uint32_t)menu_count;
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 5u &&
            header[2] == sizeof(struct crazypod_state_disk_v5)) {
        struct crazypod_state_disk_v5 state_v5;

        valid = read_exact(fd, &state_v5, sizeof(state_v5)) &&
                state_v5.checksum == state_v5_checksum(&state_v5);
        if(valid) {
            memcpy(state, &state_v5,
                   offsetof(struct crazypod_state_disk_v5, checksum));
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 4u &&
            header[2] == sizeof(struct crazypod_state_disk_v4)) {
        struct crazypod_state_disk_v4 state_v4;

        valid = read_exact(fd, &state_v4, sizeof(state_v4)) &&
                state_v4.checksum == state_v4_checksum(&state_v4);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->volume = state_v4.volume;
            state->repeat_mode = state_v4.repeat_mode;
            state->shuffled = state_v4.shuffled;
            state->queue_index = state_v4.queue_index;
            state->queue_count = state_v4.queue_count;
            state->queue_hash = state_v4.queue_hash;
            state->elapsed = state_v4.elapsed;
            state->eq_enabled = state_v4.eq_enabled;
            state->bass = state_v4.bass;
            state->treble = state_v4.treble;
            state->balance = state_v4.balance;
            state->brightness = state_v4.brightness;
            state->backlight_timeout = state_v4.backlight_timeout;
            state->backlight_timeout_plugged =
                state_v4.backlight_timeout_plugged;
            state->lcd_sleep_after_backlight_off =
                state_v4.lcd_sleep_after_backlight_off;
            state->sleeptimer_duration = state_v4.sleeptimer_duration;
            state->sleeptimer_on_startup = state_v4.sleeptimer_on_startup;
            state->keypress_restarts_sleeptimer =
                state_v4.keypress_restarts_sleeptimer;
            state->usb_charging = global_settings.usb_charging;
            state->beep = state_v4.beep;
            state->keyclick = state_v4.keyclick;
            state->keyclick_repeats = state_v4.keyclick_repeats;
            state->keyclick_hardware = state_v4.keyclick_hardware;
            state->eq_precut = state_v4.eq_precut;
            memcpy(state->eq_bands, state_v4.eq_bands,
                   sizeof(state->eq_bands));
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 3u &&
            header[2] == sizeof(struct crazypod_state_disk_v3)) {
        struct crazypod_state_disk_v3 state_v3;

        valid = read_exact(fd, &state_v3, sizeof(state_v3)) &&
                state_v3.checksum == state_v3_checksum(&state_v3);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->volume = state_v3.volume;
            state->repeat_mode = state_v3.repeat_mode;
            state->shuffled = state_v3.shuffled;
            state->queue_index = state_v3.queue_index;
            state->queue_count = state_v3.queue_count;
            state->queue_hash = state_v3.queue_hash;
            state->elapsed = state_v3.elapsed;
            state->eq_enabled = state_v3.eq_enabled;
            state->bass = state_v3.bass;
            state->treble = state_v3.treble;
            state->balance = state_v3.balance;
            state->brightness = state_v3.brightness;
            state->backlight_timeout = state_v3.backlight_timeout;
            state->backlight_timeout_plugged =
                state_v3.backlight_timeout_plugged;
            state->lcd_sleep_after_backlight_off =
                state_v3.lcd_sleep_after_backlight_off;
            state->sleeptimer_duration = state_v3.sleeptimer_duration;
            state->sleeptimer_on_startup = state_v3.sleeptimer_on_startup;
            state->keypress_restarts_sleeptimer =
                state_v3.keypress_restarts_sleeptimer;
            state->usb_charging = global_settings.usb_charging;
            state->beep = state_v3.beep;
            state->keyclick = state_v3.keyclick;
            state->keyclick_repeats = state_v3.keyclick_repeats;
            state->keyclick_hardware = state_v3.keyclick_hardware;
            copy_current_eq_settings(state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 2u &&
            header[2] == sizeof(struct crazypod_state_disk_v2)) {
        struct crazypod_state_disk_v2 state_v2;

        valid = read_exact(fd, &state_v2, sizeof(state_v2)) &&
                state_v2.checksum == state_v2_checksum(&state_v2);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->volume = state_v2.volume;
            state->repeat_mode = state_v2.repeat_mode;
            state->shuffled = state_v2.shuffled;
            state->queue_index = state_v2.queue_index;
            state->queue_count = state_v2.queue_count;
            state->queue_hash = state_v2.queue_hash;
            state->elapsed = state_v2.elapsed;
            state->eq_enabled = state_v2.eq_enabled;
            state->bass = state_v2.bass;
            state->treble = state_v2.treble;
            state->balance = state_v2.balance;
            state->brightness = state_v2.brightness;
            state->backlight_timeout = state_v2.backlight_timeout;
            state->backlight_timeout_plugged =
                state_v2.backlight_timeout_plugged;
            state->lcd_sleep_after_backlight_off =
                state_v2.lcd_sleep_after_backlight_off;
            state->sleeptimer_duration = state_v2.sleeptimer_duration;
            state->sleeptimer_on_startup = state_v2.sleeptimer_on_startup;
            state->keypress_restarts_sleeptimer =
                state_v2.keypress_restarts_sleeptimer;
            state->usb_charging = global_settings.usb_charging;
            state->beep = state_v2.beep;
            state->keyclick = state_v2.keyclick;
            state->keyclick_repeats = state_v2.keyclick_repeats;
            state->keyclick_hardware = 1;
            copy_current_eq_settings(state);
        }
    }
    else if(header[0] == STATE_MAGIC &&
            header[1] == 1u &&
            header[2] == sizeof(struct crazypod_state_disk_v1)) {
        struct crazypod_state_disk_v1 state_v1;

        valid = read_exact(fd, &state_v1, sizeof(state_v1)) &&
                state_v1.checksum == state_v1_checksum(&state_v1);
        if(valid) {
            state->magic = STATE_MAGIC;
            state->version = STATE_VERSION;
            state->size = sizeof(*state);
            state->volume = state_v1.volume;
            state->repeat_mode = state_v1.repeat_mode;
            state->shuffled = state_v1.shuffled;
            state->queue_index = state_v1.queue_index;
            state->queue_count = state_v1.queue_count;
            state->queue_hash = state_v1.queue_hash;
            state->elapsed = state_v1.elapsed;
            state->bass = global_settings.bass;
            state->treble = global_settings.treble;
            state->balance = global_settings.balance;
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
            state->brightness = global_settings.brightness;
#endif
            state->backlight_timeout = global_settings.backlight_timeout;
#if CONFIG_CHARGING
            state->backlight_timeout_plugged =
                global_settings.backlight_timeout_plugged;
#endif
            state->lcd_sleep_after_backlight_off =
                global_settings.lcd_sleep_after_backlight_off;
            state->sleeptimer_duration =
                global_settings.sleeptimer_duration;
            state->usb_charging = global_settings.usb_charging;
            state->beep = global_settings.beep;
            state->keyclick = global_settings.keyclick;
            state->keyclick_hardware = 1;
            copy_current_eq_settings(state);
        }
    }
    if(valid && header[1] < STATE_VERSION) {
        if(header[1] < 11u)
            state->poweroff = global_settings.poweroff;
        if(header[1] < 12u)
            state->headphone_popup_style =
                CRAZYPOD_HEADPHONE_POPUP_WIRED_EARBUDS;
        if(header[1] < 15u)
            state->lyrics_mode = 1;
        if(header[1] < 16u)
            state->read_ipod_music = 0;
        if(header[1] < 18u) {
            /* Auto screen-off is the expected behaviour
             * everywhere except the book reader, which is
             * exempt at runtime. A stored always-on (or
             * legacy always-off) timeout would silently
             * defeat it, so migrate it once to the
             * defaults; choosing always-on again in
             * settings afterwards is kept. */
            if(state->backlight_timeout <= 0)
                state->backlight_timeout = 30;
            if(state->backlight_timeout_plugged <= 0)
                state->backlight_timeout_plugged = 60;
        }
        *migrated = true;
    }
    close(fd);

    return valid;
}

static int clamp_int(int value, int minimum, int maximum)
{
    if(value < minimum)
        return minimum;
    if(value > maximum)
        return maximum;
    return value;
}

static void apply_runtime_settings(void)
{
    /* The iPod 6G display is unreadable without its backlight. Rockbox's
     * negative timeout means "always off", so migrate legacy CrazyPod values
     * to the supported "always on" value before applying them. */
    if(global_settings.backlight_timeout < 0) {
        global_settings.backlight_timeout = 0;
        state_dirty = true;
    }
#if CONFIG_CHARGING
    if(global_settings.backlight_timeout_plugged < 0) {
        global_settings.backlight_timeout_plugged = 0;
        state_dirty = true;
    }
#endif
    sound_set_volume(global_status.volume);
    sound_settings_apply();
    crazypod_eq_settings_apply();
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    backlight_set_brightness(global_settings.brightness);
#endif
    backlight_set_timeout(global_settings.backlight_timeout);
#if CONFIG_CHARGING
    backlight_set_timeout_plugged(
        global_settings.backlight_timeout_plugged);
#endif
    lcd_set_sleep_after_backlight_off(
        global_settings.lcd_sleep_after_backlight_off);
    storage_set_storage_mode(global_settings.storage_mode);
    set_poweroff_timeout(global_settings.poweroff);
    reset_poweroff_timer();
    if(global_settings.sleeptimer_on_startup)
        set_sleeptimer_duration(global_settings.sleeptimer_duration);
    set_keypress_restarts_sleep_timer(
        global_settings.keypress_restarts_sleeptimer);
#ifdef HAVE_USB_CHARGING_ENABLE
    usb_charging_enable(global_settings.usb_charging);
#endif
}

static void clamp_and_apply_settings(const struct crazypod_state_disk *state)
{
    int volume = state->volume;
    int repeat = state->repeat_mode;
    int i;

    volume = clamp_int(volume, sound_min(SOUND_VOLUME),
                       sound_max(SOUND_VOLUME));
    if(repeat < REPEAT_OFF || repeat > REPEAT_ONE)
        repeat = REPEAT_OFF;

    global_status.volume = volume;
    global_settings.repeat_mode = repeat;
    global_settings.eq_enabled = state->eq_enabled != 0;
    global_settings.bass = clamp_int(state->bass, sound_min(SOUND_BASS),
                                     sound_max(SOUND_BASS));
    global_settings.treble = clamp_int(state->treble,
                                       sound_min(SOUND_TREBLE),
                                       sound_max(SOUND_TREBLE));
    global_settings.balance = clamp_int(state->balance,
                                        sound_min(SOUND_BALANCE),
                                        sound_max(SOUND_BALANCE));
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    global_settings.brightness =
        clamp_int(state->brightness, MIN_BRIGHTNESS_SETTING,
                  MAX_BRIGHTNESS_SETTING);
#endif
    if(state->backlight_timeout < 0)
        state_dirty = true;
    global_settings.backlight_timeout =
        clamp_int(state->backlight_timeout, 0, 7200);
#if CONFIG_CHARGING
    if(state->backlight_timeout_plugged < 0)
        state_dirty = true;
    global_settings.backlight_timeout_plugged =
        clamp_int(state->backlight_timeout_plugged, 0, 7200);
#endif
    global_settings.lcd_sleep_after_backlight_off =
        clamp_int(state->lcd_sleep_after_backlight_off, -1, 7200);
    if(global_settings.lcd_sleep_after_backlight_off == 0)
        global_settings.lcd_sleep_after_backlight_off = 1;
    global_settings.storage_mode =
        clamp_int(state->storage_mode, 0, 2);
    global_settings.poweroff = clamp_int(state->poweroff, 0, 60);
    global_settings.sleeptimer_duration =
        clamp_int(state->sleeptimer_duration, 0, 300);
    global_settings.sleeptimer_on_startup =
        state->sleeptimer_on_startup != 0;
    global_settings.keypress_restarts_sleeptimer =
        state->keypress_restarts_sleeptimer != 0;
#ifdef HAVE_USB_CHARGING_ENABLE
    global_settings.usb_charging =
        clamp_int(state->usb_charging, USB_CHARGING_DISABLE,
                  USB_CHARGING_FORCE);
#endif
    global_settings.beep = clamp_int(state->beep, 0, 3);
    global_settings.keyclick = clamp_int(state->keyclick, 0, 3);
    global_settings.keyclick_repeats = state->keyclick_repeats != 0;
#ifdef HAVE_HARDWARE_CLICK
    global_settings.keyclick_hardware = state->keyclick_hardware != 0;
#endif
    global_settings.eq_precut = clamp_int(state->eq_precut, 0, 240);
    for(i = 0; i < EQ_NUM_BANDS; ++i) {
        global_settings.eq_band_settings[i].cutoff =
            clamp_int(state->eq_bands[i].cutoff,
                      CRAZYPOD_EQ_CUTOFF_MIN,
                      CRAZYPOD_EQ_CUTOFF_MAX);
        global_settings.eq_band_settings[i].q =
            clamp_int(state->eq_bands[i].q,
                      CRAZYPOD_EQ_Q_MIN,
                      CRAZYPOD_EQ_Q_MAX);
        global_settings.eq_band_settings[i].gain =
            clamp_int(state->eq_bands[i].gain,
                      CRAZYPOD_EQ_GAIN_MIN,
                      CRAZYPOD_EQ_GAIN_MAX);
    }

    apply_runtime_settings();
}

void crazypod_state_restore_queue(void)
{
    uint32_t queue_hash = 2166136261u;
    unsigned queue_count = 0;
    char line[MAX_PATH];
    int fd;

    if(!queue_restore_pending)
        return;
    queue_restore_pending = false;
    crazypod_queue_restore_begin();
    fd = open(QUEUE_PATH, O_RDONLY);
    if(fd >= 0) {
        while(read_line(fd, line, sizeof(line)) >= 0) {
            size_t length = strlen(line);
            if(length == 0 || line[0] != '/' || !file_exists(line))
                continue;
            if(crazypod_queue_restore_add(line)) {
                queue_hash = hash_bytes(queue_hash, line, length);
                queue_hash = hash_bytes(queue_hash, "\n", 1);
                ++queue_count;
            }
        }
        close(fd);
    }

    if(queue_count == queue_restore_count &&
       queue_hash == queue_restore_hash) {
        crazypod_queue_restore_finish(queue_restore_index,
                                      queue_restore_shuffled);
        resume_elapsed = queue_restore_elapsed;
        last_saved_elapsed = queue_restore_elapsed;
    }
    else {
        crazypod_queue_restore_finish(0, false);
    }
    saved_queue_generation = crazypod_queue_generation();
    saved_queue_hash = queue_hash;
    saved_queue_count = queue_count;
    saved_queue_index = crazypod_queue_index();
    saved_queue_snapshot_valid = true;
    if(queue_restore_migrated)
        crazypod_state_save(true);
}

void crazypod_state_load(void)
{
    struct crazypod_state_disk state;
    bool migrated;

    resume_elapsed = 0;
    last_saved_elapsed = 0;
    last_save_tick = current_tick;
    last_save_attempt_tick = current_tick;
    checkpoint_deferred = false;
    saved_queue_generation = crazypod_queue_generation();
    saved_queue_hash = 2166136261u;
    saved_queue_count = 0;
    saved_queue_snapshot_valid = true;
    queue_restore_pending = false;
    state_save_failures = 0;
    state_dirty = false;
    state_dirty_generation = 0;
    state_dirty_first_tick = current_tick;
    state_dirty_last_tick = current_tick;
    queue_pending_seen = false;
    queue_pending_first_tick = current_tick;
    reduce_motion = false;
    lyrics_mode = true;
    read_ipod_music = true;
    headphone_popup_style =
        CRAZYPOD_HEADPHONE_POPUP_WIRED_EARBUDS;
    crazypod_language_set(CRAZYPOD_LANGUAGE_ENGLISH);
    global_settings.storage_mode = 0;
    storage_set_storage_mode(global_settings.storage_mode);

    crazypod_apps_reset();
    if(!load_header(&state, &migrated)) {
        apply_runtime_settings();
        return;
    }
    state_dirty = migrated;

    reduce_motion = state.reduce_motion != 0;
    lyrics_mode = state.lyrics_mode != 0;
    read_ipod_music = state.read_ipod_music != 0;
    if(state.headphone_popup_style >= 0 &&
       state.headphone_popup_style <
           CRAZYPOD_HEADPHONE_POPUP_STYLE_COUNT) {
        headphone_popup_style =
            (enum crazypod_headphone_popup_style)
                state.headphone_popup_style;
    }
    else {
        headphone_popup_style =
            CRAZYPOD_HEADPHONE_POPUP_WIRED_EARBUDS;
        state_dirty = true;
    }
    crazypod_language_set(crazypod_language_valid(state.language)
        ? (enum crazypod_language)state.language
        : CRAZYPOD_LANGUAGE_ENGLISH);
    clamp_and_apply_settings(&state);
    if(state.menu_count > 0 &&
       state.menu_count <= CRAZYPOD_APP_STORAGE_COUNT)
        crazypod_apps_restore(state.menu_order, state.menu_count,
                              state.menu_enabled_mask);
    /* Defer the queue file walk (see queue_restore_pending);
     * settings above are everything the lock screen needs. */
    queue_restore_count = state.queue_count;
    queue_restore_hash = state.queue_hash;
    queue_restore_index = state.queue_index;
    queue_restore_shuffled = state.shuffled != 0;
    queue_restore_elapsed = state.elapsed;
    queue_restore_migrated = migrated;
    queue_restore_pending = true;
}

void crazypod_state_mark_dirty(void)
{
    if(!state_dirty)
        state_dirty_first_tick = current_tick;
    state_dirty_last_tick = current_tick;
    state_dirty = true;
    ++state_dirty_generation;
}

/* Earliest tick at which pending changes should be written. */
static long state_save_due_tick(void)
{
    long due = last_save_tick + STATE_SAVE_INTERVAL;

    if(checkpoint_deferred &&
       TIME_AFTER(checkpoint_defer_until_tick, due))
        due = checkpoint_defer_until_tick;
    if(state_dirty) {
        long debounce_due =
            state_dirty_last_tick + STATE_SAVE_DEBOUNCE;
        long max_due =
            state_dirty_first_tick + STATE_SAVE_MAX_DELAY;

        if(TIME_BEFORE(max_due, debounce_due))
            debounce_due = max_due;
        if(TIME_BEFORE(debounce_due, due))
            due = debounce_due;
    }
    if(queue_pending_seen) {
        long queue_due =
            queue_pending_first_tick + STATE_SAVE_DEBOUNCE;

        if(TIME_BEFORE(queue_due, due))
            due = queue_due;
    }
    if(pending_deferred &&
       (state_dirty || queue_pending_seen) &&
       TIME_AFTER(pending_defer_until_tick, due))
        due = pending_defer_until_tick;
    return due;
}

static bool state_save_pending(void)
{
    bool queue_pending =
        crazypod_queue_generation() != saved_queue_generation;

    if(queue_pending && !queue_pending_seen) {
        queue_pending_seen = true;
        queue_pending_first_tick = current_tick;
    }
    else if(!queue_pending)
        queue_pending_seen = false;
    return state_dirty || queue_pending;
}

bool crazypod_state_reduce_motion(void)
{
    return reduce_motion;
}

void crazypod_state_set_reduce_motion(bool enabled)
{
    if(reduce_motion == enabled)
        return;
    reduce_motion = enabled;
    crazypod_state_mark_dirty();
}

bool crazypod_state_lyrics_mode(void)
{
    return lyrics_mode;
}

void crazypod_state_set_lyrics_mode(bool enabled)
{
    if(lyrics_mode == enabled)
        return;
    lyrics_mode = enabled;
    crazypod_state_mark_dirty();
}

bool crazypod_state_read_ipod_music(void)
{
    return read_ipod_music;
}

void crazypod_state_set_read_ipod_music(bool enabled)
{
    if(read_ipod_music == enabled)
        return;
    read_ipod_music = enabled;
    crazypod_state_mark_dirty();
}

enum crazypod_headphone_popup_style
crazypod_state_headphone_popup_style(void)
{
    return headphone_popup_style;
}

void crazypod_state_set_headphone_popup_style(
    enum crazypod_headphone_popup_style style)
{
    if((unsigned)style >=
           (unsigned)CRAZYPOD_HEADPHONE_POPUP_STYLE_COUNT ||
       headphone_popup_style == style)
        return;
    headphone_popup_style = style;
    crazypod_state_mark_dirty();
}

void crazypod_state_forget_resume(void)
{
    /* Restore first, or it would resurrect the resume
     * point this call is forgetting. */
    crazypod_state_restore_queue();
    resume_elapsed = 0;
    last_saved_elapsed = 0;
    crazypod_state_mark_dirty();
}

unsigned long crazypod_state_take_resume_elapsed(void)
{
    unsigned long elapsed;

    crazypod_state_restore_queue();
    elapsed = resume_elapsed;
    resume_elapsed = 0;
    return elapsed;
}

static bool save_queue(uint32_t *hash_out, uint32_t *count_out)
{
    uint32_t hash = 2166136261u;
    uint32_t count = 0;
    int fd;
    int i;
    int total;
    bool success = true;
    char path[MAX_PATH];
    /* Static: saves run on one thread at a time and the UI stack
     * should not carry a 4 KiB write buffer. */
    static char buffer[4096];
    size_t used = 0;

    mkdir(STATE_DIRECTORY);
    fd = open(QUEUE_TEMP_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;

    total = crazypod_queue_count();
    for(i = 0; i < total; ++i) {
        size_t length;
        if(!crazypod_queue_copy_path(i, path, sizeof(path)) ||
           path[0] != '/')
            continue;
        length = strlen(path);
        hash = hash_bytes(hash, path, length);
        hash = hash_bytes(hash, "\n", 1);
        ++count;
        if(used + length + 1 > sizeof(buffer)) {
            if(!write_exact(fd, buffer, used)) {
                success = false;
                break;
            }
            used = 0;
        }
        memcpy(buffer + used, path, length);
        buffer[used + length] = '\n';
        used += length + 1;
    }
    if(success && used > 0)
        success = write_exact(fd, buffer, used);
    if(fsync(fd) < 0)
        success = false;
    close(fd);
    if(!success || rename(QUEUE_TEMP_PATH, QUEUE_PATH) < 0)
        return false;

    *hash_out = hash;
    *count_out = count;
    return true;
}

void crazypod_state_save(bool force)
{
    struct crazypod_state_disk state;
    struct mp3entry *id3;
    uint32_t queue_hash;
    uint32_t queue_count;
    unsigned long elapsed;
    unsigned queue_generation;
    unsigned dirty_generation;
    int fd;
    int i;
    bool success;

    /* A save before the deferred restore would rewrite
     * queue.m3u8 from the still-empty queue. */
    crazypod_state_restore_queue();
    id3 = audio_current_track();
    elapsed = id3 != NULL ? id3->elapsed : resume_elapsed;
    queue_generation = crazypod_queue_generation();
    dirty_generation = state_dirty_generation;
    if(!state_dirty &&
       queue_generation == saved_queue_generation &&
       crazypod_queue_index() == saved_queue_index &&
       (force ? elapsed == last_saved_elapsed
              : elapsed / 30000 == last_saved_elapsed / 30000)) {
        /* Nothing to persist. This keeps the USB-acknowledge and
         * shutdown paths from rewriting files that are already
         * current; any real change still flushes below. */
        last_save_tick = current_tick;
        checkpoint_deferred = false;
        pending_deferred = false;
        return;
    }

    last_save_attempt_tick = current_tick;
    if(saved_queue_snapshot_valid &&
       queue_generation == saved_queue_generation) {
        queue_hash = saved_queue_hash;
        queue_count = saved_queue_count;
    }
    else {
        if(!save_queue(&queue_hash, &queue_count)) {
            state_save_failed();
            return;
        }
        saved_queue_hash = queue_hash;
        saved_queue_count = queue_count;
        /* Snapshot generation: if the queue changed again while
         * writing, it stays pending for the next save. */
        saved_queue_generation = queue_generation;
        saved_queue_snapshot_valid = true;
        if(crazypod_queue_generation() == queue_generation)
            queue_pending_seen = false;
    }

    memset(&state, 0, sizeof(state));
    state.magic = STATE_MAGIC;
    state.version = STATE_VERSION;
    state.size = sizeof(state);
    state.volume = global_status.volume;
    state.repeat_mode = crazypod_queue_repeat();
    state.shuffled = crazypod_queue_shuffle();
    state.queue_index = crazypod_queue_index();
    state.queue_count = queue_count;
    state.queue_hash = queue_hash;
    state.elapsed = elapsed;
    state.eq_enabled = global_settings.eq_enabled ? 1 : 0;
    state.bass = global_settings.bass;
    state.treble = global_settings.treble;
    state.balance = global_settings.balance;
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    state.brightness = global_settings.brightness;
#endif
    state.backlight_timeout = global_settings.backlight_timeout;
#if CONFIG_CHARGING
    state.backlight_timeout_plugged =
        global_settings.backlight_timeout_plugged;
#endif
    state.lcd_sleep_after_backlight_off =
        global_settings.lcd_sleep_after_backlight_off;
    state.sleeptimer_duration = global_settings.sleeptimer_duration;
    state.sleeptimer_on_startup =
        global_settings.sleeptimer_on_startup ? 1 : 0;
    state.keypress_restarts_sleeptimer =
        global_settings.keypress_restarts_sleeptimer ? 1 : 0;
#ifdef HAVE_USB_CHARGING_ENABLE
    state.usb_charging = global_settings.usb_charging;
#endif
    state.beep = global_settings.beep;
    state.keyclick = global_settings.keyclick;
    state.keyclick_repeats = global_settings.keyclick_repeats ? 1 : 0;
#ifdef HAVE_HARDWARE_CLICK
    state.keyclick_hardware = global_settings.keyclick_hardware ? 1 : 0;
#endif
    state.eq_precut = global_settings.eq_precut;
    for(i = 0; i < EQ_NUM_BANDS; ++i) {
        state.eq_bands[i].cutoff =
            global_settings.eq_band_settings[i].cutoff;
        state.eq_bands[i].q = global_settings.eq_band_settings[i].q;
        state.eq_bands[i].gain = global_settings.eq_band_settings[i].gain;
    }
    state.menu_count = CRAZYPOD_APP_STORAGE_COUNT;
    memset(state.menu_order, 0, sizeof(state.menu_order));
    crazypod_apps_export(state.menu_order, sizeof(state.menu_order),
                         &state.menu_enabled_mask);
    state.reduce_motion = reduce_motion ? 1 : 0;
    state.storage_mode = global_settings.storage_mode;
    state.language = crazypod_language_current();
    state.poweroff = global_settings.poweroff;
    state.headphone_popup_style = headphone_popup_style;
    state.lyrics_mode = lyrics_mode ? 1 : 0;
    state.read_ipod_music = read_ipod_music ? 1 : 0;
    state.checksum = state_checksum(&state);

    fd = open(STATE_TEMP_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0) {
        state_save_failed();
        return;
    }
    success = write_exact(fd, &state, sizeof(state));
    if(fsync(fd) < 0)
        success = false;
    close(fd);
    if(!success || rename(STATE_TEMP_PATH, STATE_PATH) < 0) {
        state_save_failed();
        return;
    }

    state_save_failures = 0;
    if(state_dirty_generation == dirty_generation)
        state_dirty = false;
    last_saved_elapsed = elapsed;
    last_save_tick = current_tick;
    checkpoint_deferred = false;
    pending_deferred = false;
    saved_queue_generation = queue_generation;
    saved_queue_hash = queue_hash;
    saved_queue_count = queue_count;
    saved_queue_index = state.queue_index;
    saved_queue_snapshot_valid = true;
}

void crazypod_state_tick(void)
{
    bool pending = state_save_pending();

    if(state_save_failures > 0 &&
       !TIME_AFTER(current_tick,
                   last_save_attempt_tick +
                       state_save_retry_interval()))
        return;
    if(pending) {
        if(TIME_AFTER(current_tick, state_save_due_tick())) {
            long first_pending = current_tick;

            if(state_dirty &&
               TIME_BEFORE(state_dirty_first_tick,
                           first_pending))
                first_pending = state_dirty_first_tick;
            if(queue_pending_seen &&
               TIME_BEFORE(queue_pending_first_tick,
                           first_pending))
                first_pending = queue_pending_first_tick;
            if(!storage_disk_is_active() &&
               !storage_get_ssd_mode() &&
               current_tick - first_pending <
                   STATE_SAVE_PIGGYBACK_MAX_DELAY) {
                pending_defer_until_tick =
                    current_tick +
                    STATE_SAVE_PIGGYBACK_RECHECK;
                pending_deferred = true;
                return;
            }
            crazypod_state_save(false);
        }
        return;
    }
    if(TIME_AFTER(current_tick,
                  last_save_tick + STATE_SAVE_INTERVAL) &&
       (!checkpoint_deferred ||
        TIME_AFTER(current_tick,
                   checkpoint_defer_until_tick))) {
        /*
         * Do not wake a sleeping disk solely to advance the
         * elapsed-time crash-recovery checkpoint; a later audio
         * refill or forced shutdown save persists the newest
         * elapsed value. Defer the next check by one save
         * interval so the wait deadline moves with it;
         * advancing last_save_tick instead would lose the
         * checkpoint entirely.
         */
        if(!storage_disk_is_active()) {
            last_save_attempt_tick = current_tick;
            checkpoint_defer_until_tick =
                current_tick + STATE_SAVE_INTERVAL;
            checkpoint_deferred = true;
            return;
        }
        crazypod_state_save(false);
    }
}

int crazypod_state_wait_ticks(void)
{
    long deadline;
    long retry_deadline;
    long remaining;
    int status = audio_status();
    bool playback_running =
        (status & AUDIO_STATUS_PLAY) != 0 &&
        (status & AUDIO_STATUS_PAUSE) == 0;
    bool save_pending = state_save_pending();

    if(!playback_running && !save_pending)
        return TIMEOUT_BLOCK;

    deadline = state_save_due_tick();
    if(state_save_failures > 0) {
        retry_deadline = last_save_attempt_tick +
            state_save_retry_interval();
        if(TIME_AFTER(retry_deadline, deadline))
            deadline = retry_deadline;
    }
    if(TIME_AFTER(current_tick, deadline))
        return 1;
    remaining = deadline - current_tick + 1;
    if(remaining <= 0)
        return 1;
    if(remaining > INT_MAX)
        return INT_MAX;
    return (int)remaining;
}

#endif

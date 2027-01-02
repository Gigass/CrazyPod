#ifndef CRAZYPOD_MP4_PROBE_H
#define CRAZYPOD_MP4_PROBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Lazy, allocation-free ISO-BMFF (MP4/M4V/MOV) identification.
 *
 * This is deliberately not a demuxer and not a decoder: it only walks
 * box headers (seeking over mdat and friends) to report what a file
 * actually contains, so the video engine can give an honest,
 * specific "not playable" message on hardware that has no H.264 /
 * MPEG-4 Part 2 decoder driver. It runs only when the user opens a
 * file, never during catalog scans, boot, or audio playback.
 *
 * The reader callback keeps the parser pure and host-testable:
 * read_at must fill exactly size bytes at offset and return true, or
 * return false without partial results being trusted.
 */
typedef bool (*crazypod_mp4_read_at_fn)(
    void *context, uint64_t offset, void *buffer, size_t size);

struct crazypod_mp4_info {
    /* An ftyp or moov box was found: this really is MP4-family. */
    bool is_mp4;
    bool has_video;
    bool has_audio;
    /* Sample-entry fourccs, NUL-terminated, non-printables as '?'. */
    char video_codec[5];
    char audio_codec[5];
    uint16_t width;
    uint16_t height;
    /* From avcC when present; 0 when unknown. Level is the raw
     * level_idc (e.g. 30 means Level 3.0, 13 means Level 1.3). */
    uint8_t avc_profile;
    uint8_t avc_level;
    uint32_t duration_ms;
};

bool crazypod_mp4_probe(
    crazypod_mp4_read_at_fn read_at, void *context,
    uint64_t file_size, struct crazypod_mp4_info *info);

#endif

#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "file.h"

#include "crazypod_mp4_probe.h"
#include "crazypod_video_engine.h"
#include "crazypod_video_engine_internal.h"

static const struct crazypod_video_engine_host *engine_host;
static const struct crazypod_video_engine_ops *engine_ops;

static const char *path_extension(const char *path)
{
    return path != NULL ? strrchr(path, '.') : NULL;
}

static bool extension_is(const char *extension, const char *expected)
{
    return extension != NULL && strcasecmp(extension, expected) == 0;
}

static bool extension_is_mpeg(const char *extension)
{
    return extension_is(extension, ".mpg") ||
        extension_is(extension, ".mpeg");
}

static bool extension_is_mp4(const char *extension)
{
    return extension_is(extension, ".mp4") ||
        extension_is(extension, ".m4v") ||
        extension_is(extension, ".mov");
}

/*
 * MP4-family files are listed on hardware too, so the user can see
 * and select them; opening one reports exactly why it cannot play
 * yet (see report_mp4_unsupported) instead of the file silently
 * vanishing from the catalog. Listing costs one extension compare
 * per directory entry, the same as .mpg already paid.
 */
bool crazypod_video_engine_path_supported(const char *path)
{
    const char *extension = path_extension(path);

    return extension_is_mpeg(extension) ||
        extension_is_mp4(extension);
}

void crazypod_video_engine_set_host(
    const struct crazypod_video_engine_host *host)
{
    engine_host = host;
}

#ifndef SIMULATOR
/*
 * Hardware has no H.264/MPEG-4 decoder driver: the S5L8702 block
 * exists, but only a register-probe PoC (apps/plugins/h264_poc.c,
 * slice submission disabled), and a generic C H.264 decoder cannot
 * hold 320x240 realtime on the 216 MHz ARM926 alongside AAC audio
 * and LCD output. So probe the container (box headers only, on
 * open, never during scans) and say precisely what the file is
 * and what conversion will play, instead of pretending support.
 */
struct probe_file {
    int fd;
};

static bool probe_read_at(
    void *context, uint64_t offset, void *buffer, size_t size)
{
    struct probe_file *file = context;
    uint8_t *cursor = buffer;

    if(offset > (uint64_t)0x7fffffffu ||
       lseek(file->fd, (off_t)offset, SEEK_SET) < 0)
        return false;
    while(size > 0) {
        ssize_t count = read(file->fd, cursor, size);

        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

static const char *codec_display_name(const char codec[5])
{
    if(strcmp(codec, "avc1") == 0 || strcmp(codec, "avc3") == 0)
        return "H.264";
    if(strcmp(codec, "mp4v") == 0)
        return "MPEG-4";
    if(strcmp(codec, "hvc1") == 0 || strcmp(codec, "hev1") == 0)
        return "H.265";
    if(strcmp(codec, "jpeg") == 0 || strcmp(codec, "mjpa") == 0 ||
       strcmp(codec, "mjpb") == 0)
        return "MJPEG";
    return codec;
}

/* Returns true when the file really is MP4-family. */
static bool report_mp4_unsupported(const char *path)
{
    struct probe_file file;
    struct crazypod_mp4_info info;
    char message[96];
    off_t size;

    file.fd = open(path, O_RDONLY);
    if(file.fd < 0)
        return false;
    size = filesize(file.fd);
    if(size < 0 ||
       !crazypod_mp4_probe(probe_read_at, &file,
                           (uint64_t)size, &info)) {
        close(file.fd);
        return false;
    }
    close(file.fd);

    if(info.has_video && info.width != 0 && info.height != 0)
        snprintf(message, sizeof(message),
                 "%s %ux%u cannot play yet. "
                 "Convert to MPEG-1/2 .mpg 320x240",
                 codec_display_name(info.video_codec),
                 info.width, info.height);
    else if(info.has_video)
        snprintf(message, sizeof(message),
                 "%s video cannot play yet. "
                 "Convert to MPEG-1/2 .mpg 320x240",
                 codec_display_name(info.video_codec));
    else
        snprintf(message, sizeof(message),
                 "No video track in this MP4 file");
    if(engine_host != NULL && engine_host->set_error != NULL)
        engine_host->set_error(message);
    return true;
}
#endif /* !SIMULATOR */

enum crazypod_video_engine_result
crazypod_video_engine_open(const char *path)
{
    const char *extension = path_extension(path);
    enum crazypod_video_engine_result result;

    crazypod_video_engine_close();
    if(extension_is_mpeg(extension))
        engine_ops = crazypod_video_engine_mpeg_ops();
    else if(extension_is_mp4(extension)) {
#ifdef SIMULATOR
        engine_ops = crazypod_video_engine_ffmpeg_ops();
#else
        if(!report_mp4_unsupported(path) &&
           engine_host != NULL && engine_host->set_error != NULL)
            engine_host->set_error(
                "Not a valid MP4 file. "
                "Convert to MPEG-1/2 .mpg 320x240");
        return CRAZYPOD_VIDEO_ENGINE_UNSUPPORTED;
#endif
    } else
        return CRAZYPOD_VIDEO_ENGINE_UNSUPPORTED;

    result = engine_ops->open(path, engine_host);
#ifndef SIMULATOR
    /* A renamed MP4 with a .mpg name fails inside libmpeg2; only
     * on that failure path, identify it so the message can say
     * what the file really is. Successful opens pay nothing. */
    if(result == CRAZYPOD_VIDEO_ENGINE_UNSUPPORTED)
        (void)report_mp4_unsupported(path);
#endif
    return result;
}

enum crazypod_video_engine_result crazypod_video_engine_play(void)
{
    return engine_ops != NULL
        ? engine_ops->play() : CRAZYPOD_VIDEO_ENGINE_ERROR;
}

void crazypod_video_engine_service(void)
{
    if(engine_ops != NULL && engine_ops->service != NULL)
        engine_ops->service();
}

void crazypod_video_engine_pause(void)
{
    if(engine_ops != NULL)
        engine_ops->pause();
}

void crazypod_video_engine_resume(void)
{
    if(engine_ops != NULL)
        engine_ops->resume();
}

void crazypod_video_engine_seek(uint32_t position_ms)
{
    if(engine_ops != NULL)
        engine_ops->seek(position_ms);
}

void crazypod_video_engine_redraw(void)
{
    if(engine_ops != NULL)
        engine_ops->redraw();
}

void crazypod_video_engine_close(void)
{
    if(engine_ops != NULL)
        engine_ops->close();
    engine_ops = NULL;
}

enum crazypod_video_engine_status crazypod_video_engine_status(void)
{
    return engine_ops != NULL
        ? engine_ops->status() : CRAZYPOD_VIDEO_ENGINE_STOPPED;
}

uint32_t crazypod_video_engine_position_ms(void)
{
    return engine_ops != NULL ? engine_ops->position_ms() : 0;
}

uint32_t crazypod_video_engine_duration_ms(void)
{
    return engine_ops != NULL ? engine_ops->duration_ms() : 0;
}

#endif

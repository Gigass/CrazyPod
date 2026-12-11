#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "file.h"

#include "crazypod_miniapp_asset_font.h"
#include "crazypod_miniapps.h"
#include "crazypod_runtime_font.h"

#define ASSET_FONT_MAX (4u * 1024u * 1024u)
#define ASSET_FONT_PATH_SIZE (CRAZYPOD_MINIAPP_PATH_SIZE + 48u)

static bool valid_id(const char *id)
{
    size_t index;
    size_t length;

    if(id == NULL)
        return false;
    length = strlen(id);
    if(length == 0 || length >= CP_NATIVE_RESOURCE_ID_SIZE ||
       id[0] < 'a' || id[0] > 'z')
        return false;
    for(index = 1; index < length; ++index) {
        char value = id[index];

        if(!((value >= 'a' && value <= 'z') ||
             (value >= '0' && value <= '9') ||
             value == '_' || value == '-' || value == '.'))
            return false;
    }
    return true;
}

static bool materialize(
    const char *id, const char *path, const char *temporary)
{
    int fd;
    bool success;

    (void)remove(temporary);
    fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if(fd < 0)
        return false;
    /* One open of the assets container, streamed in
     * 8 KB chunks, instead of a re-open and index
     * scan per 1 KB resource_read. */
    success = crazypod_miniapps_resource_copy(id, fd) ==
        CRAZYPOD_MINIAPP_OK;
    if(fsync(fd) < 0)
        success = false;
    if(close(fd) < 0)
        success = false;
    if(!success || rename(temporary, path) < 0) {
        (void)remove(temporary);
        return false;
    }
    return true;
}

/*
 * Last resolved asset font. Scene rendering asks for
 * the same font id on every frame; the memo skips
 * the resource stat, the materialized-file probe and
 * the runtime slot scan. Keyed by id and install
 * path so a different app cannot inherit it, and
 * cleared wherever asset fonts are reset.
 */
static struct {
    char id[CP_NATIVE_RESOURCE_ID_SIZE];
    char install_path[CRAZYPOD_MINIAPP_PATH_SIZE];
    const lv_font_t *font;
} asset_font_memo;

const lv_font_t *crazypod_miniapp_asset_font(const char *id)
{
    const struct crazypod_miniapp_metadata *metadata;
    struct cp_resource_info info = {
        .struct_size = sizeof(struct cp_resource_info),
    };
    char path[ASSET_FONT_PATH_SIZE];
    char temporary[ASSET_FONT_PATH_SIZE];
    const lv_font_t *font;
    int length;
    int fd;

    if(!valid_id(id))
        return NULL;
    metadata = crazypod_miniapps_current_metadata();
    if(metadata == NULL)
        return NULL;
    if(asset_font_memo.font != NULL &&
       strcmp(asset_font_memo.id, id) == 0 &&
       strcmp(asset_font_memo.install_path,
              metadata->install_path) == 0)
        return asset_font_memo.font;
    if(crazypod_miniapps_resource_stat(id, &info) !=
           CRAZYPOD_MINIAPP_OK ||
       info.type != CP_RESOURCE_FONT ||
       info.size < 36u || info.size > ASSET_FONT_MAX)
        return NULL;
    length = snprintf(
        path, sizeof(path), "%s/.font-%s-%08lx.fnt",
        metadata->install_path, id, (unsigned long)info.crc32);
    if(length < 0 || (size_t)length >= sizeof(path))
        return NULL;
    length = snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if(length < 0 || (size_t)length >= sizeof(temporary))
        return NULL;
    fd = open(path, O_RDONLY);
    if(fd >= 0) {
        bool expected_size = filesize(fd) == (int)info.size;

        close(fd);
        if(expected_size) {
            font = crazypod_runtime_asset_font(id, path);
            if(font != NULL) {
                snprintf(asset_font_memo.id,
                         sizeof(asset_font_memo.id), "%s", id);
                snprintf(asset_font_memo.install_path,
                         sizeof(asset_font_memo.install_path),
                         "%s", metadata->install_path);
                asset_font_memo.font = font;
                return font;
            }
        }
        (void)remove(path);
    }
    if(!materialize(id, path, temporary))
        return NULL;
    font = crazypod_runtime_asset_font(id, path);
    if(font == NULL)
        (void)remove(path);
    else {
        snprintf(asset_font_memo.id,
                 sizeof(asset_font_memo.id), "%s", id);
        snprintf(asset_font_memo.install_path,
                 sizeof(asset_font_memo.install_path),
                 "%s", metadata->install_path);
        asset_font_memo.font = font;
    }
    return font;
}

void crazypod_miniapp_asset_fonts_reset(void)
{
    memset(&asset_font_memo, 0, sizeof(asset_font_memo));
    crazypod_runtime_asset_fonts_reset();
}

#endif

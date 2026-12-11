#define _DEFAULT_SOURCE 1

#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "crazypod_miniapp_resource_host.h"
#include "crazypod_miniapp_resource_validator.h"
#include "crc32.h"

static void write_le16(unsigned char *value, unsigned number)
{
    value[0] = (unsigned char)number;
    value[1] = (unsigned char)(number >> 8);
}

static void write_le32(unsigned char *value, unsigned long number)
{
    value[0] = (unsigned char)number;
    value[1] = (unsigned char)(number >> 8);
    value[2] = (unsigned char)(number >> 16);
    value[3] = (unsigned char)(number >> 24);
}

int main(void)
{
    unsigned char container[72] = { 0 };
    unsigned char font_container[106] = { 0 };
    struct crazypod_miniapp_metadata metadata = { 0 };
    struct cp_resource_info info = { .struct_size = sizeof(info) };
    char path[] = "/tmp/crazypod-resource-XXXXXX";
    unsigned char payload[4] = { 1, 2, 3, 4 };
    unsigned char result[4] = { 0 };
    int fd = mkstemp(path);

    assert(fd >= 0);
    write_le32(container, 0x53525043);
    write_le16(container + 4, 1);
    write_le16(container + 6, 1);
    write_le32(container + 8, sizeof(container));
    strcpy((char *)container + 16, "icon");
    container[48] = CP_RESOURCE_BITMAP_RGB565;
    write_le16(container + 50, 2);
    write_le16(container + 52, 1);
    write_le32(container + 56, 68);
    write_le32(container + 60, 4);
    write_le32(container + 64,
               ~crc_32r(payload, sizeof(payload), 0xffffffffu));
    memcpy(container + 68, payload, sizeof(payload));
    write_le32(container + 12,
               ~crc_32r(container + 16, 52, 0xffffffffu));
    assert(write(fd, container, sizeof(container)) ==
           (ssize_t)sizeof(container));
    close(fd);

    write_le32(font_container, 0x53525043);
    write_le16(font_container + 4, 1);
    write_le16(font_container + 6, 1);
    write_le32(font_container + 8, sizeof(font_container));
    strcpy((char *)font_container + 16, "headline");
    font_container[48] = CP_RESOURCE_FONT;
    write_le32(font_container + 56, 68);
    write_le32(font_container + 60, 38);
    memcpy(font_container + 68, "RB12", 4);
    write_le16(font_container + 72, 8);
    write_le16(font_container + 74, 8);
    write_le16(font_container + 76, 7);
    write_le16(font_container + 78, 0);
    write_le32(font_container + 80, 65);
    write_le32(font_container + 84, 65);
    write_le32(font_container + 88, 1);
    write_le32(font_container + 92, 1);
    font_container[104] = 0xff;
    write_le32(font_container + 64,
               ~crc_32r(font_container + 68, 38, 0xffffffffu));
    write_le32(font_container + 12,
               ~crc_32r(font_container + 16, 52, 0xffffffffu));
    fd = open(path, O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, font_container, sizeof(font_container)) ==
           (ssize_t)sizeof(font_container));
    close(fd);
    fd = open(path, O_RDONLY);
    assert(fd >= 0);
    assert(crazypod_miniapp_resource_container_valid(
        fd, 0, sizeof(font_container)));
    close(fd);

    write_le32(font_container + 84, 66);
    write_le32(font_container + 64,
               ~crc_32r(font_container + 68, 38, 0xffffffffu));
    write_le32(font_container + 12,
               ~crc_32r(font_container + 16, 52, 0xffffffffu));
    fd = open(path, O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, font_container, sizeof(font_container)) ==
           (ssize_t)sizeof(font_container));
    close(fd);
    fd = open(path, O_RDONLY);
    assert(fd >= 0);
    assert(!crazypod_miniapp_resource_container_valid(
        fd, 0, sizeof(font_container)));
    close(fd);

    fd = open(path, O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, container, sizeof(container)) ==
           (ssize_t)sizeof(container));
    close(fd);

    metadata.package_format = CP_NATIVE_PACKAGE_FORMAT;
    strcpy(metadata.assets_path, path);
    fd = open(path, O_RDONLY);
    assert(fd >= 0);
    assert(crazypod_miniapp_resource_container_valid(
        fd, 0, sizeof(container)));
    close(fd);
    assert(crazypod_miniapp_resource_stat(
        &metadata, "icon", &info) == CRAZYPOD_MINIAPP_OK);
    assert(info.width == 2 && info.height == 1 && info.size == 4);
    assert(info.frame_count == 0 && info.frame_duration_ms == 0);
    assert(crazypod_miniapp_resource_read(
        &metadata, "icon", 0, result, sizeof(result)) == 4);
    assert(memcmp(result, payload, sizeof(result)) == 0);
    assert(crazypod_miniapp_resource_read(
        &metadata, "icon", 5, result, sizeof(result)) ==
        CRAZYPOD_MINIAPP_ERROR_LIMIT);

    container[48] = CP_RESOURCE_SPRITE_SHEET;
    container[49] = 1;
    write_le16(container + 54, 75);
    write_le32(container + 12,
               ~crc_32r(container + 16, 52, 0xffffffffu));
    fd = open(path, O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, container, sizeof(container)) ==
           (ssize_t)sizeof(container));
    close(fd);
    fd = open(path, O_RDONLY);
    assert(fd >= 0);
    assert(crazypod_miniapp_resource_container_valid(
        fd, 0, sizeof(container)));
    close(fd);
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    assert(crazypod_miniapp_resource_stat(
        &metadata, "icon", &info) == CRAZYPOD_MINIAPP_OK);
    assert(info.frame_count == 1 && info.frame_duration_ms == 75);

    container[71] ^= 1;
    fd = open(path, O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, container, sizeof(container)) ==
           (ssize_t)sizeof(container));
    close(fd);
    fd = open(path, O_RDONLY);
    assert(fd >= 0);
    assert(!crazypod_miniapp_resource_container_valid(
        fd, 0, sizeof(container)));
    close(fd);
    /* Binary search over several sorted entries and
     * streaming copy of a middle entry. */
    {
        static const char *ids[5] = {
            "alpha", "bravo", "charlie", "delta", "echo"
        };
        unsigned char multi[16 + 5 * 52 + 5 * 3] = { 0 };
        unsigned char copied[3] = { 0 };
        char copy_path[] = "/tmp/crazypod-copy-XXXXXX";
        int copy_fd;
        int index;

        write_le32(multi, 0x53525043);
        write_le16(multi + 4, 1);
        write_le16(multi + 6, 5);
        write_le32(multi + 8, sizeof(multi));
        for(index = 0; index < 5; ++index) {
            unsigned char *entry = multi + 16 + index * 52;
            unsigned char *data =
                multi + 16 + 5 * 52 + index * 3;

            strcpy((char *)entry, ids[index]);
            entry[32] = CP_RESOURCE_BLOB;
            write_le32(entry + 40, 16 + 5 * 52 + index * 3);
            write_le32(entry + 44, 3);
            data[0] = (unsigned char)(index + 1);
            data[1] = (unsigned char)(index + 2);
            data[2] = (unsigned char)(index + 3);
            write_le32(entry + 48,
                       ~crc_32r(data, 3, 0xffffffffu));
        }
        write_le32(multi + 12,
                   ~crc_32r(multi + 16, 5 * 52, 0xffffffffu));
        fd = open(path, O_WRONLY | O_TRUNC);
        assert(fd >= 0);
        assert(write(fd, multi, sizeof(multi)) ==
               (ssize_t)sizeof(multi));
        close(fd);
        fd = open(path, O_RDONLY);
        assert(fd >= 0);
        assert(crazypod_miniapp_resource_container_valid(
            fd, 0, sizeof(multi)));
        close(fd);
        for(index = 0; index < 5; ++index) {
            memset(&info, 0, sizeof(info));
            info.struct_size = sizeof(info);
            assert(crazypod_miniapp_resource_stat(
                &metadata, ids[index], &info) ==
                CRAZYPOD_MINIAPP_OK);
            assert(info.size == 3);
        }
        memset(&info, 0, sizeof(info));
        info.struct_size = sizeof(info);
        assert(crazypod_miniapp_resource_stat(
            &metadata, "aardvark", &info) ==
            CRAZYPOD_MINIAPP_ERROR_FORMAT);
        assert(crazypod_miniapp_resource_stat(
            &metadata, "charlie2", &info) ==
            CRAZYPOD_MINIAPP_ERROR_FORMAT);
        assert(crazypod_miniapp_resource_stat(
            &metadata, "zebra", &info) ==
            CRAZYPOD_MINIAPP_ERROR_FORMAT);
        copy_fd = mkstemp(copy_path);
        assert(copy_fd >= 0);
        assert(crazypod_miniapp_resource_copy(
            &metadata, "charlie", copy_fd) ==
            CRAZYPOD_MINIAPP_OK);
        assert(lseek(copy_fd, 0, SEEK_SET) == 0);
        assert(read(copy_fd, copied, sizeof(copied)) == 3);
        assert(copied[0] == 3 && copied[1] == 4 &&
               copied[2] == 5);
        close(copy_fd);
        unlink(copy_path);
    }
    unlink(path);
    return 0;
}

#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "crazypod_miniapps.h"
#include "crazypod_miniapp_storage.h"

int main(void)
{
    static const uint8_t state[] = { 1, 2, 3, 4, 5 };
    static const uint8_t next_state[] = { 6, 7, 8 };
    static const uint8_t file[] = { 9, 8, 7, 6 };
    uint8_t buffer[32];
    char exported[512];

    assert(crazypod_miniapp_storage_write(
               "test-app", state, sizeof(state)) ==
           CRAZYPOD_MINIAPP_OK);
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "test-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    assert(memcmp(buffer, state, sizeof(state)) == 0);
    assert(crazypod_miniapp_storage_write(
               "test-app", next_state, sizeof(next_state)) ==
           CRAZYPOD_MINIAPP_OK);
    {
        const char *state_path =
            MINIAPP_DATA_ROOT "/test-app/state.bin";
        int fd = open(state_path, O_WRONLY | O_TRUNC);

        assert(fd >= 0);
        assert(close(fd) == 0);
    }
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "test-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    assert(memcmp(buffer, state, sizeof(state)) == 0);

    assert(crazypod_miniapp_storage_write(
               "test-app", next_state, sizeof(next_state)) ==
           CRAZYPOD_MINIAPP_OK);
    {
        static const uint8_t corruption[] = { 0, 0, 0, 0 };
        const char *state_path =
            MINIAPP_DATA_ROOT "/test-app/state.bin";
        int fd = open(state_path, O_WRONLY | O_TRUNC);

        assert(fd >= 0);
        assert(write(fd, corruption, sizeof(corruption)) ==
               (ssize_t)sizeof(corruption));
        assert(close(fd) == 0);
    }
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "test-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    assert(memcmp(buffer, state, sizeof(state)) == 0);

    assert(crazypod_miniapp_file_write(
               "test-app", "saves/slot-1.bin",
               file, sizeof(file)) == CRAZYPOD_MINIAPP_OK);
    assert(crazypod_miniapp_file_size(
               "test-app", "saves/slot-1.bin") ==
           (int)sizeof(file));
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_file_read(
               "test-app", "saves/slot-1.bin",
               buffer, sizeof(buffer)) == (int)sizeof(file));
    assert(memcmp(buffer, file, sizeof(file)) == 0);
    assert(crazypod_miniapp_file_remove(
               "test-app", "saves/slot-1.bin") ==
           CRAZYPOD_MINIAPP_OK);

    assert(crazypod_miniapp_file_write(
               "test-app", "../state.bin",
               file, sizeof(file)) == CRAZYPOD_MINIAPP_ERROR_STATE);
    assert(crazypod_miniapp_file_write(
               "test-app", "/.rockbox/config.cfg",
               file, sizeof(file)) == CRAZYPOD_MINIAPP_ERROR_STATE);
    assert(crazypod_miniapp_file_write(
               "TEST", "file.bin",
               file, sizeof(file)) == CRAZYPOD_MINIAPP_ERROR_STATE);

    assert(crazypod_miniapp_user_file_export(
               "test-app", "result.bin",
               file, sizeof(file),
               exported, sizeof(exported)) ==
           CRAZYPOD_MINIAPP_OK);
    assert(crazypod_miniapp_user_file_size(exported) ==
           (int)sizeof(file));
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_user_file_read(
               exported, 1, buffer, 2) == 2);
    assert(buffer[0] == 8 && buffer[1] == 7);
    assert(crazypod_miniapp_user_file_export(
               "test-app", "../result.bin",
               file, sizeof(file),
               exported, sizeof(exported)) ==
           CRAZYPOD_MINIAPP_ERROR_STATE);
    assert(crazypod_miniapp_user_file_size(
               "/.rockbox/config.cfg") ==
           CRAZYPOD_MINIAPP_ERROR_STATE);
    assert(crazypod_miniapp_user_file_read(
               "/.crazypod/private.bin", 0,
               buffer, sizeof(buffer)) ==
           CRAZYPOD_MINIAPP_ERROR_STATE);
    assert(crazypod_miniapp_user_file_size(
               "/MiniApps/example.cpk") ==
           CRAZYPOD_MINIAPP_ERROR_STATE);

    /* Primary/backup combinations and the
     * same-content write memo. */
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) == 0);
    assert(crazypod_miniapp_storage_write(
               "memo-app", state, sizeof(state)) ==
           CRAZYPOD_MINIAPP_OK);
    assert(crazypod_miniapp_storage_write(
               "memo-app", next_state, sizeof(next_state)) ==
           CRAZYPOD_MINIAPP_OK);
    /* Identical rewrite is memoized: the backup must
     * still hold the previous state afterwards. */
    assert(crazypod_miniapp_storage_write(
               "memo-app", next_state, sizeof(next_state)) ==
           CRAZYPOD_MINIAPP_OK);
    {
        const char *state_path =
            MINIAPP_DATA_ROOT "/memo-app/state.bin";
        int fd = open(state_path, O_WRONLY | O_TRUNC);

        assert(fd >= 0);
        assert(close(fd) == 0);
    }
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    assert(memcmp(buffer, state, sizeof(state)) == 0);
    /* The backup read cleared the memo, so writing
     * the backup content really restores the primary. */
    assert(crazypod_miniapp_storage_write(
               "memo-app", state, sizeof(state)) ==
           CRAZYPOD_MINIAPP_OK);
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    assert(memcmp(buffer, state, sizeof(state)) == 0);
    /* Missing primary, valid backup. */
    assert(unlink(
               MINIAPP_DATA_ROOT "/memo-app/state.bin") == 0);
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    /* Invalid primary and invalid backup. */
    {
        int fd = open(
            MINIAPP_DATA_ROOT "/memo-app/state.bin",
            O_WRONLY | O_CREAT | O_TRUNC, 0666);

        assert(fd >= 0);
        assert(close(fd) == 0);
        fd = open(
            MINIAPP_DATA_ROOT "/memo-app/state.bak",
            O_WRONLY | O_TRUNC);
        assert(fd >= 0);
        assert(close(fd) == 0);
    }
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           CRAZYPOD_MINIAPP_ERROR_STATE);
    /* Invalid primary, no backup. */
    assert(unlink(
               MINIAPP_DATA_ROOT "/memo-app/state.bak") == 0);
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           CRAZYPOD_MINIAPP_ERROR_STATE);
    /* After invalidation the same content writes
     * again instead of hitting the memo. */
    assert(crazypod_miniapp_storage_write(
               "memo-app", state, sizeof(state)) ==
           CRAZYPOD_MINIAPP_OK);
    crazypod_miniapp_storage_invalidate();
    assert(unlink(
               MINIAPP_DATA_ROOT "/memo-app/state.bin") == 0);
    assert(crazypod_miniapp_storage_write(
               "memo-app", state, sizeof(state)) ==
           CRAZYPOD_MINIAPP_OK);
    memset(buffer, 0, sizeof(buffer));
    assert(crazypod_miniapp_storage_read(
               "memo-app", buffer, sizeof(buffer)) ==
           (int)sizeof(state));
    return 0;
}

#ifndef CRAZYPOD_BOOK_COVER_TEST_FILE_H
#define CRAZYPOD_BOOK_COVER_TEST_FILE_H
#include <fcntl.h>
#include <stdbool.h>
#include <sys/types.h>
#include <unistd.h>
#ifndef O_RDONLY
#define O_RDONLY 0
#endif
off_t filesize(int fd);

static inline bool file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}
#endif

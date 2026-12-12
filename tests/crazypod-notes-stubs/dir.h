#ifndef CRAZYPOD_NOTES_HOST_DIR_H
#define CRAZYPOD_NOTES_HOST_DIR_H

#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#define ATTR_DIRECTORY 16

typedef struct notes_test_directory DIR;

struct DIRENT {
    char d_name[260];
};

struct dirinfo {
    unsigned int attribute;
    off_t size;
    time_t mtime;
    time_t ctime;
    unsigned int ctime_tenth;
};

DIR *notes_test_opendir(const char *path);
struct DIRENT *notes_test_readdir(DIR *directory);
struct dirinfo notes_test_dir_get_info(
    DIR *directory, struct DIRENT *entry);
int notes_test_closedir(DIR *directory);

#define opendir notes_test_opendir
#define readdir notes_test_readdir
#define closedir notes_test_closedir
#define dir_get_info notes_test_dir_get_info

#endif

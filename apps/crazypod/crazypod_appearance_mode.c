#include "config.h"

#ifdef IPOD_6G

#include <stddef.h>
#include <string.h>

#include "dir.h"
#include "file.h"

#include "crazypod_appearance_mode.h"

#define MODE_DIRECTORY "/.crazypod"
#define MODE_PATH MODE_DIRECTORY "/appearance-mode"
#define MODE_TEMP_PATH MODE_DIRECTORY "/appearance-mode.tmp"
#define LEGACY_MODE_PATH MODE_DIRECTORY "/notes-appearance"

static bool dark_mode;
static bool mode_loaded;

static bool read_dark_file(const char *path, bool *dark)
{
    char text[16];
    int fd = open(path, O_RDONLY);
    ssize_t count;

    if(fd < 0)
        return false;
    count = read(fd, text, sizeof(text) - 1);
    close(fd);
    if(count <= 0)
        return false;
    text[count] = '\0';
    if(strncmp(text, "dark", 4) == 0) {
        *dark = true;
        return true;
    }
    if(strncmp(text, "light", 5) == 0) {
        *dark = false;
        return true;
    }
    return false;
}

static void mode_load(void)
{
    bool dark = false;

    mode_loaded = true;
    if(read_dark_file(MODE_PATH, &dark) ||
       read_dark_file(LEGACY_MODE_PATH, &dark))
        dark_mode = dark;
    else
        dark_mode = false;
}

bool crazypod_appearance_dark(void)
{
    if(!mode_loaded)
        mode_load();
    return dark_mode;
}

bool crazypod_appearance_set_dark(bool dark)
{
    static const char dark_text[] = "dark\n";
    static const char light_text[] = "light\n";
    const char *text = dark ? dark_text : light_text;
    size_t length = strlen(text);
    int fd;
    bool success;

    /* Update the cache first so the page recolors even
     * if the state file cannot be written. */
    dark_mode = dark;
    mode_loaded = true;
    mkdir(MODE_DIRECTORY);
    fd = open(MODE_TEMP_PATH, O_WRONLY | O_CREAT | O_TRUNC,
              0666);
    if(fd < 0)
        return false;
    success = write(fd, text, length) == (ssize_t)length;
    if(fsync(fd) < 0)
        success = false;
    if(close(fd) < 0)
        success = false;
    if(!success || rename(MODE_TEMP_PATH, MODE_PATH) < 0) {
        remove(MODE_TEMP_PATH);
        return false;
    }
    return true;
}

bool crazypod_appearance_toggle_dark(void)
{
    return crazypod_appearance_set_dark(
        !crazypod_appearance_dark());
}

void crazypod_appearance_toggle_dark_void(void)
{
    (void)crazypod_appearance_toggle_dark();
}

void crazypod_appearance_mode_reload(void)
{
    mode_loaded = false;
    (void)crazypod_appearance_dark();
}

#endif

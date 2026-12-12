#ifndef CRAZYPOD_APPEARANCE_MODE_H
#define CRAZYPOD_APPEARANCE_MODE_H

#include <stdbool.h>

/* Global light/dark appearance for every app.  The state
 * is cached in memory after the first load, so rendering
 * never touches the disk.  Persisted as "dark"/"light"
 * text in /.crazypod/appearance-mode; the legacy
 * notes-only file /.crazypod/notes-appearance is read
 * as a fallback so an existing choice carries over. */
bool crazypod_appearance_dark(void);
/* Every route is light in light mode, dark in dark
 * mode; kept pure so host tests can pin the rule. */
static inline bool crazypod_appearance_route_light(
    bool dark_mode)
{
    return !dark_mode;
}
bool crazypod_appearance_set_dark(bool dark);
bool crazypod_appearance_toggle_dark(void);
void crazypod_appearance_toggle_dark_void(void);
/* Drop the cache and reload from disk (tests, init). */
void crazypod_appearance_mode_reload(void);

#endif

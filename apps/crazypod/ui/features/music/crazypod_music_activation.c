#include "config.h"

#ifdef IPOD_6G

#include <string.h>

#include "../../../crazypod_music.h"
#include "../../../crazypod_state.h"
#include "../../presentation/crazypod_ui_text.h"
#include "crazypod_music_activation.h"

#define SEARCH_QUERY_SIZE 33
#define EDITOR_CHARACTER_COUNT 36

/* Plain ASCII, never CP_TR: the tagged form carries a
 * leading localization marker byte, and appending it
 * put that marker into the query itself, so a typed
 * letter could never match a track (only X and the
 * digits, which were untagged, searched) and backspace
 * removed the letter but left the marker behind. The
 * row labels in the feature file keep CP_TR for
 * display; every locale maps these letters to
 * themselves. */
static const char *const editor_characters[EDITOR_CHARACTER_COUNT] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J",
    "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
    "U", "V", "W", "X", "Y", "Z",
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

static char search_query[SEARCH_QUERY_SIZE];

static struct crazypod_music_activation_result result(
    enum crazypod_music_activation_kind kind,
    enum crazypod_route route, int group)
{
    const struct crazypod_music_activation_result value = {
        .kind = kind,
        .route = route,
        .group = group,
    };

    return value;
}

const char *crazypod_music_search_query(void)
{
    return search_query;
}

void crazypod_music_search_backspace(void)
{
    crazypod_ui_text_backspace(search_query);
}

static bool is_podcast_path(const char *path)
{
    return path != NULL &&
        (strstr(path, "/Podcasts/") != NULL ||
         strstr(path, "/podcasts/") != NULL);
}

int crazypod_music_podcast_track_index(int position)
{
    int visible = 0;
    int tracks = crazypod_music_track_count();
    int index;

    if(position < 0)
        return -1;
    for(index = 0; index < tracks; ++index) {
        struct crazypod_track track;

        if(crazypod_music_copy_track(index, &track) &&
           is_podcast_path(track.path) &&
           visible++ == position)
            return index;
    }
    return -1;
}

static struct crazypod_music_activation_result activate_menu(
    int selected)
{
    static const enum crazypod_route routes[] = {
        MUSIC_ROUTE_NOW_PLAYING,
        MUSIC_ROUTE_ALBUM_FLOW,
        MUSIC_ROUTE_ALL,
        MUSIC_ROUTE_PLAYLISTS,
        MUSIC_ROUTE_ARTISTS,
        MUSIC_ROUTE_ALBUMS,
        MUSIC_ROUTE_SONGS,
        MUSIC_ROUTE_SEARCH,
    };

    if(selected < 0 ||
       selected >= (int)(sizeof(routes) / sizeof(routes[0])))
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_NONE, MUSIC_ROUTE_MENU, -1);
    if(selected == 0)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_REQUEST_NOW_PLAYING,
            routes[selected], -1);
    if(selected == 1)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_OPEN_ALBUM_FLOW,
            routes[selected], -1);
    if(selected == 7)
        search_query[0] = '\0';
    return result(
        CRAZYPOD_MUSIC_ACTIVATION_PUSH, routes[selected], -1);
}

static struct crazypod_music_activation_result activate_search(
    int selected)
{
    if(selected >= 0 && selected < EDITOR_CHARACTER_COUNT)
        crazypod_ui_text_append(
            search_query, sizeof(search_query),
            editor_characters[selected]);
    else if(selected == EDITOR_CHARACTER_COUNT)
        crazypod_ui_text_append(
            search_query, sizeof(search_query), " ");
    else if(selected == EDITOR_CHARACTER_COUNT + 1)
        crazypod_ui_text_backspace(search_query);
    else if(search_query[0] != '\0' &&
            crazypod_music_search_count(search_query) > 0)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_PUSH,
            MUSIC_ROUTE_SEARCH_RESULTS, -1);
    return result(
        CRAZYPOD_MUSIC_ACTIVATION_RENDER, MUSIC_ROUTE_SEARCH, -1);
}

struct crazypod_music_activation_result
crazypod_music_activation_execute(const struct route_state *state)
{
    if(state->route == MUSIC_ROUTE_MENU)
        return activate_menu(state->selected);
    if(state->route == MUSIC_ROUTE_SEARCH)
        return activate_search(state->selected);
    if(state->route == MUSIC_ROUTE_PLAYLISTS)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_PUSH,
            MUSIC_ROUTE_PLAYLIST_SONGS, state->selected);
    if(state->route == MUSIC_ROUTE_ARTISTS)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_PUSH,
            MUSIC_ROUTE_ARTIST_SONGS, state->selected);
    if(state->route == MUSIC_ROUTE_ALBUMS ||
       state->route == MUSIC_ROUTE_ALBUM_FLOW)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_PUSH,
            MUSIC_ROUTE_ALBUM_SONGS, state->selected);
    if(state->route == MUSIC_ROUTE_NOW_PLAYING)
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_SHOW_NOW_ACTIONS,
            state->route, -1);
    if(state->route == PODCASTS_ROUTE_MENU) {
        int track_index =
            crazypod_music_podcast_track_index(state->selected);

        if(track_index >= 0 &&
           crazypod_music_play(
               CRAZYPOD_SCOPE_ALL, 0, track_index)) {
            crazypod_state_forget_resume();
            crazypod_state_mark_dirty();
            return result(
                CRAZYPOD_MUSIC_ACTIVATION_REQUEST_NOW_PLAYING,
                state->route, -1);
        }
        return result(
            CRAZYPOD_MUSIC_ACTIVATION_NONE, state->route, -1);
    }
    return result(
        CRAZYPOD_MUSIC_ACTIVATION_UNHANDLED, state->route, -1);
}

#endif

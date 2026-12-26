#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../crazypod_collation.h"
#include "../../../crazypod_music.h"
#include "../../../crazypod_playlist.h"
#include "crazypod_music_activation.h"
#include "crazypod_music_input.h"
#include "crazypod_music_item_preview.h"
#include "crazypod_music_root_preview.h"
#include "crazypod_album_flow_screen.h"
#include "crazypod_search_screen.h"
#include "crazypod_music_feature.h"
#include "../../presentation/crazypod_ui_text.h"

#define EDITOR_ACTION_COUNT 3
#define EDITOR_CHARACTER_COUNT 36

static const char *const editor_characters[EDITOR_CHARACTER_COUNT] = {
    CP_TR("A"), CP_TR("B"), CP_TR("C"), CP_TR("D"), CP_TR("E"), CP_TR("F"), CP_TR("G"), CP_TR("H"), CP_TR("I"), CP_TR("J"),
    CP_TR("K"), CP_TR("L"), CP_TR("M"), CP_TR("N"), CP_TR("O"), CP_TR("P"), CP_TR("Q"), CP_TR("R"), CP_TR("S"), CP_TR("T"),
    CP_TR("U"), CP_TR("V"), CP_TR("W"), "X", CP_TR("Y"), CP_TR("Z"),
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

static bool is_podcast_path(const char *path)
{
    return path != NULL &&
        (strstr(path, "/Podcasts/") != NULL ||
         strstr(path, "/podcasts/") != NULL);
}

/*
 * Podcast positions and duplicate album titles are
 * recomputed once per scan generation. The render
 * path asks for them per visible row, and the old
 * code rescanned (and copied) the whole catalog for
 * every row of every frame.
 */
#define MUSIC_INDEX_CACHE_MAX 2048
static unsigned index_cache_generation;
static bool index_cache_valid;
static int podcast_cache_count;
static int podcast_cache_indices[MUSIC_INDEX_CACHE_MAX];
static int album_cache_count;
static bool album_duplicate[MUSIC_INDEX_CACHE_MAX];
static uint32_t album_title_hash[MUSIC_INDEX_CACHE_MAX];
static int album_title_order[MUSIC_INDEX_CACHE_MAX];

static uint32_t album_title_hash_of(const char *title)
{
    uint32_t hash = 2166136261u;

    while(*title != '\0') {
        hash ^= (unsigned char)*title++;
        hash *= 16777619u;
    }
    return hash;
}

static int compare_album_title_order(const void *left,
                                     const void *right)
{
    int a = *(const int *)left;
    int b = *(const int *)right;

    if(album_title_hash[a] != album_title_hash[b])
        return album_title_hash[a] < album_title_hash[b] ? -1 : 1;
    return a < b ? -1 : a > b;
}

/*
 * Duplicate flags for the cached albums. Comparing every
 * pair copied both album structs (152 bytes plus a catalog
 * mutex round trip each) per pair: a duplicate-free library
 * of 500 albums paid 250,000 copies on the first album row,
 * 2,048 albums over four million. Hash each title once,
 * sort the cached indices by hash, then walk every album
 * once and exact-verify only the cached albums sharing its
 * hash. Albums past the cache cap still count as duplicates
 * of cached ones, exactly as the pairwise scan did.
 */
static void refresh_album_duplicates(int albums)
{
    int cached = albums < MUSIC_INDEX_CACHE_MAX
        ? albums : MUSIC_INDEX_CACHE_MAX;
    int ordered = 0;
    int i;
    int j;

    album_cache_count = albums;
    for(i = 0; i < cached; ++i) {
        struct crazypod_album album;

        album_duplicate[i] = false;
        if(crazypod_music_copy_album(i, &album)) {
            album_title_hash[i] =
                album_title_hash_of(album.title);
            album_title_order[ordered++] = i;
        }
    }
    qsort(album_title_order, (size_t)ordered,
          sizeof(album_title_order[0]),
          compare_album_title_order);
    for(j = 0; j < albums; ++j) {
        struct crazypod_album album;
        uint32_t hash;
        int low = 0;
        int high = ordered;

        if(!crazypod_music_copy_album(j, &album))
            continue;
        hash = album_title_hash_of(album.title);
        while(low < high) {
            int middle = low + (high - low) / 2;

            if(album_title_hash[album_title_order[middle]] < hash)
                low = middle + 1;
            else
                high = middle;
        }
        for(i = low; i < ordered &&
             album_title_hash[album_title_order[i]] == hash; ++i) {
            int candidate = album_title_order[i];
            struct crazypod_album other;

            if(candidate != j && !album_duplicate[candidate] &&
               crazypod_music_copy_album(candidate, &other) &&
               strcmp(other.title, album.title) == 0)
                album_duplicate[candidate] = true;
        }
    }
}

static void music_index_cache_refresh(void)
{
    unsigned generation = crazypod_music_scan_generation();
    int tracks = crazypod_music_track_count();
    int albums = crazypod_music_album_count();
    int i;

    if(index_cache_valid &&
       index_cache_generation == generation)
        return;
    index_cache_valid = true;
    index_cache_generation = generation;
    podcast_cache_count = 0;
    for(i = 0; i < tracks; ++i) {
        struct crazypod_track track;

        if(crazypod_music_copy_track(i, &track) &&
           is_podcast_path(track.path)) {
            if(podcast_cache_count < MUSIC_INDEX_CACHE_MAX)
                podcast_cache_indices[podcast_cache_count] = i;
            ++podcast_cache_count;
        }
    }
    refresh_album_duplicates(albums);
}

static int podcast_count(void)
{
    music_index_cache_refresh();
    return podcast_cache_count;
}

static int podcast_track_index(int position)
{
    music_index_cache_refresh();
    if(position < 0 || position >= podcast_cache_count)
        return -1;
    if(position < MUSIC_INDEX_CACHE_MAX)
        return podcast_cache_indices[position];
    {
        int visible = 0;
        int i;

        for(i = 0; i < crazypod_music_track_count(); ++i) {
            struct crazypod_track track;

            if(crazypod_music_copy_track(i, &track) &&
               is_podcast_path(track.path) &&
               visible++ == position)
                return i;
        }
    }
    return -1;
}

static bool album_title_duplicate(int index)
{
    music_index_cache_refresh();
    if(index >= 0 && index < MUSIC_INDEX_CACHE_MAX &&
       index < album_cache_count)
        return album_duplicate[index];
    {
        struct crazypod_album album;
        int i;
        int albums = crazypod_music_album_count();

        if(!crazypod_music_copy_album(index, &album))
            return false;
        for(i = 0; i < albums; ++i) {
            struct crazypod_album other;

            if(i != index &&
               crazypod_music_copy_album(i, &other) &&
               strcmp(other.title, album.title) == 0)
                return true;
        }
    }
    return false;
}

static const char *editor_title(int index)
{
    if(index >= 0 && index < EDITOR_CHARACTER_COUNT)
        return editor_characters[index];
    if(index == EDITOR_CHARACTER_COUNT)
        return CP_TR("Space");
    if(index == EDITOR_CHARACTER_COUNT + 1)
        return CP_TR("Delete");
    if(index == EDITOR_CHARACTER_COUNT + 2)
        return CP_TR("View Results");
    return "";
}

int crazypod_music_feature_item_count(
    const struct route_state *state, const char *search_query)
{
    switch(state->route) {
    case MUSIC_ROUTE_MENU:
        return 8;
    case MUSIC_ROUTE_ALBUM_FLOW:
    case MUSIC_ROUTE_ALBUMS:
        return crazypod_music_album_count();
    case MUSIC_ROUTE_ALL:
    case MUSIC_ROUTE_SONGS:
        return crazypod_music_track_count();
    case MUSIC_ROUTE_SEARCH:
        return EDITOR_CHARACTER_COUNT + EDITOR_ACTION_COUNT;
    case MUSIC_ROUTE_SEARCH_RESULTS:
        return crazypod_music_search_count(search_query);
    case MUSIC_ROUTE_PLAYLISTS:
        return crazypod_music_playlist_count();
    case MUSIC_ROUTE_PLAYLIST_SONGS: {
        struct crazypod_playlist playlist;

        return crazypod_music_copy_playlist(state->group, &playlist)
            ? playlist.track_count : 0;
    }
    case MUSIC_ROUTE_ARTISTS:
        return crazypod_music_artist_count();
    case MUSIC_ROUTE_ARTIST_SONGS:
        return crazypod_music_artist_track_count(state->group);
    case MUSIC_ROUTE_ALBUM_SONGS:
        return crazypod_music_album_track_count(state->group);
    case PODCASTS_ROUTE_MENU:
        return podcast_count();
    default:
        return 0;
    }
}

const char *crazypod_music_feature_title(
    const struct route_state *state)
{
    static char dynamic_title[96];
    struct crazypod_playlist playlist;
    struct crazypod_album album;

    switch(state->route) {
    case MUSIC_ROUTE_MENU:
        return CP_TR("MUSIC");
    case MUSIC_ROUTE_ALL:
        return CP_TR("ALL MUSIC");
    case MUSIC_ROUTE_PLAYLISTS:
        return CP_TR("PLAYLISTS");
    case MUSIC_ROUTE_PLAYLIST_SONGS:
        if(crazypod_music_copy_playlist(state->group, &playlist)) {
            snprintf(dynamic_title, sizeof(dynamic_title), "%s",
                     playlist.name);
            return dynamic_title;
        }
        return CP_TR("PLAYLIST");
    case MUSIC_ROUTE_ARTISTS:
        return CP_TR("ARTISTS");
    case MUSIC_ROUTE_ARTIST_SONGS:
        return crazypod_music_copy_artist(
                state->group, dynamic_title, sizeof(dynamic_title))
            ? dynamic_title : CP_TR("ARTIST");
    case MUSIC_ROUTE_ALBUMS:
    case MUSIC_ROUTE_ALBUM_FLOW:
        return CP_TR("ALBUMS");
    case MUSIC_ROUTE_ALBUM_SONGS:
        if(crazypod_music_copy_album(state->group, &album)) {
            snprintf(dynamic_title, sizeof(dynamic_title), "%s",
                     album.title);
            return dynamic_title;
        }
        return CP_TR("ALBUM");
    case MUSIC_ROUTE_SONGS:
        return CP_TR("SONGS");
    case MUSIC_ROUTE_SEARCH:
        return CP_TR("SEARCH");
    case MUSIC_ROUTE_SEARCH_RESULTS:
        return CP_TR("RESULTS");
    case PODCASTS_ROUTE_MENU:
        return CP_TR("PODCASTS");
    default:
        return "";
    }
}

bool crazypod_music_feature_item_title(
    const struct route_state *state, int index,
    const char *search_query, const char **title)
{
    static char item_title[148];
    struct crazypod_track track;
    bool have_track = false;

    switch(state->route) {
    case MUSIC_ROUTE_MENU: {
        static const char *const titles[] = {
            CP_TR("Now Playing"), CP_TR("Album Flow"), CP_TR("All Music"), CP_TR("Playlists"),
            CP_TR("Artists"), CP_TR("Albums"), CP_TR("Songs"), CP_TR("Search")
        };

        *title = index >= 0 && index < 8 ? titles[index] : "";
        return true;
    }
    case MUSIC_ROUTE_SEARCH:
        *title = editor_title(index);
        return true;
    case MUSIC_ROUTE_PLAYLISTS: {
        struct crazypod_playlist playlist;

        if(crazypod_music_copy_playlist(index, &playlist))
            crazypod_ui_text_copy_truncated(
                    item_title, sizeof(item_title), playlist.name);
        else
            item_title[0] = '\0';
        *title = item_title;
        return true;
    }
    case MUSIC_ROUTE_ARTISTS:
        if(!crazypod_music_copy_artist(index, item_title,
                                       sizeof(item_title)))
            item_title[0] = '\0';
        *title = item_title;
        return true;
    case MUSIC_ROUTE_ALBUMS:
    case MUSIC_ROUTE_ALBUM_FLOW: {
        static char album_label[148];
        struct crazypod_album album;
        bool duplicate_title;

        if(!crazypod_music_copy_album(index, &album)) {
            *title = "";
            return true;
        }
        duplicate_title = album_title_duplicate(index);
        snprintf(album_label, sizeof(album_label),
                 duplicate_title ? CP_FMT("%s · %s") : "%s",
                 duplicate_title ? album.artist : album.title,
                 album.title);
        *title = album_label;
        return true;
    }
    case MUSIC_ROUTE_ALL:
    case MUSIC_ROUTE_SONGS:
        have_track = crazypod_music_copy_track(index, &track);
        break;
    case MUSIC_ROUTE_SEARCH_RESULTS:
        have_track = crazypod_music_copy_search_track(
            search_query, index, &track);
        break;
    case MUSIC_ROUTE_PLAYLIST_SONGS:
        have_track = crazypod_music_copy_playlist_track(
            state->group, index, &track);
        break;
    case MUSIC_ROUTE_ARTIST_SONGS:
        have_track = crazypod_music_copy_artist_track(
            state->group, index, &track);
        break;
    case MUSIC_ROUTE_ALBUM_SONGS:
        have_track = crazypod_music_copy_album_track(
            state->group, index, &track);
        break;
    case PODCASTS_ROUTE_MENU:
        have_track = crazypod_music_copy_track(
            podcast_track_index(index), &track);
        break;
    default:
        return false;
    }
    if(have_track)
        crazypod_ui_text_copy_truncated(
                    item_title, sizeof(item_title), track.title);
    else
        item_title[0] = '\0';
    *title = item_title;
    return true;
}

enum crazypod_menu_icon crazypod_music_feature_item_icon(
    const struct route_state *state, int index)
{
    static const enum crazypod_menu_icon root_icons[] = {
        CRAZYPOD_MENU_ICON_NOW_PLAYING,
        CRAZYPOD_MENU_ICON_ALBUM_FLOW,
        CRAZYPOD_MENU_ICON_MUSIC_LIBRARY,
        CRAZYPOD_MENU_ICON_PLAYLIST,
        CRAZYPOD_MENU_ICON_ARTIST,
        CRAZYPOD_MENU_ICON_ALBUM,
        CRAZYPOD_MENU_ICON_SONG,
        CRAZYPOD_MENU_ICON_SEARCH,
    };

    if(index < 0)
        return CRAZYPOD_MENU_ICON_NONE;
    switch(state->route) {
    case MUSIC_ROUTE_MENU:
        return index < (int)(sizeof(root_icons) / sizeof(root_icons[0]))
            ? root_icons[index] : CRAZYPOD_MENU_ICON_NONE;
    case MUSIC_ROUTE_ALBUM_FLOW:
    case MUSIC_ROUTE_ALBUMS:
        return CRAZYPOD_MENU_ICON_ALBUM;
    case MUSIC_ROUTE_PLAYLISTS:
        return CRAZYPOD_MENU_ICON_PLAYLIST;
    case MUSIC_ROUTE_ARTISTS:
        return CRAZYPOD_MENU_ICON_ARTIST;
    case MUSIC_ROUTE_ALL:
    case MUSIC_ROUTE_PLAYLIST_SONGS:
    case MUSIC_ROUTE_ARTIST_SONGS:
    case MUSIC_ROUTE_ALBUM_SONGS:
    case MUSIC_ROUTE_SONGS:
    case MUSIC_ROUTE_SEARCH_RESULTS:
        return CRAZYPOD_MENU_ICON_SONG;
    case PODCASTS_ROUTE_MENU:
        return CRAZYPOD_MENU_ICON_PODCAST;
    case MUSIC_ROUTE_SEARCH:
    default:
        return CRAZYPOD_MENU_ICON_NONE;
    }
}

static bool alpha_jump_route(enum crazypod_route route)
{
    switch(route) {
    case MUSIC_ROUTE_ALL:
    case MUSIC_ROUTE_SONGS:
    case MUSIC_ROUTE_ARTISTS:
    case MUSIC_ROUTE_ARTIST_SONGS:
    case MUSIC_ROUTE_ALBUMS:
    case MUSIC_ROUTE_SEARCH_RESULTS:
    case PODCASTS_ROUTE_MENU:
        return true;
    default:
        return false;
    }
}

bool crazypod_music_feature_alpha_jump_available(
    const struct route_state *state)
{
    return state != NULL &&
        alpha_jump_route(state->route) &&
        crazypod_music_feature_item_count(
            state, crazypod_music_search_query()) >= 24;
}

static const char *alpha_jump_title_at(
    int index, void *context)
{
    const struct route_state *state = context;
    const char *title = "";

    if(crazypod_music_feature_item_title(
           state, index, crazypod_music_search_query(),
           &title))
        return title != NULL ? title : "";
    return "";
}

bool crazypod_music_feature_alpha_jump_target(
    const struct route_state *state, int direction,
    int *target, char *key)
{
    int count;

    if(!crazypod_music_feature_alpha_jump_available(state))
        return false;
    count = crazypod_music_feature_item_count(
        state, crazypod_music_search_query());
    return crazypod_collation_section_target(
        count, state->selected, direction,
        alpha_jump_title_at, (void *)state,
        target, key);
}

bool crazypod_music_feature_activate(
    const struct route_state *state,
    const struct crazypod_music_activation_host *host)
{
    const struct crazypod_music_activation_result action =
        crazypod_music_activation_execute(state);

    if(action.kind == CRAZYPOD_MUSIC_ACTIVATION_UNHANDLED)
        return false;
    if(action.kind == CRAZYPOD_MUSIC_ACTIVATION_RENDER)
        host->render(false);
    else if(action.kind == CRAZYPOD_MUSIC_ACTIVATION_PUSH)
        host->push(action.route, action.group);
    else if(action.kind ==
            CRAZYPOD_MUSIC_ACTIVATION_OPEN_ALBUM_FLOW)
        host->push_selected(
            MUSIC_ROUTE_ALBUM_FLOW, -1,
            host->initial_album_index());
    else if(action.kind ==
            CRAZYPOD_MUSIC_ACTIVATION_REQUEST_NOW_PLAYING)
        host->request_now_playing();
    else if(action.kind ==
            CRAZYPOD_MUSIC_ACTIVATION_SHOW_NOW_ACTIONS)
        host->show_now_actions();
    return true;
}

bool crazypod_music_feature_copy_route_track(
    const struct route_state *state, int index,
    struct crazypod_track *track)
{
    switch(state->route) {
    case MUSIC_ROUTE_ALL:
    case MUSIC_ROUTE_SONGS:
        return crazypod_music_copy_track(index, track);
    case MUSIC_ROUTE_SEARCH_RESULTS:
        return crazypod_music_copy_search_track(
            crazypod_music_search_query(), index, track);
    case MUSIC_ROUTE_PLAYLIST_SONGS:
        return crazypod_music_copy_playlist_track(
            state->group, index, track);
    case MUSIC_ROUTE_ARTIST_SONGS:
        return crazypod_music_copy_artist_track(
            state->group, index, track);
    case MUSIC_ROUTE_ALBUM_SONGS:
        return crazypod_music_copy_album_track(
            state->group, index, track);
    case MUSIC_ROUTE_QUEUE: {
        char path[MAX_PATH];

        return crazypod_queue_copy_path(index, path, sizeof(path)) &&
            crazypod_music_copy_track(
                crazypod_music_find_track(path), track);
    }
    case PODCASTS_ROUTE_MENU:
        /* The cached index, not the activation scan: this
         * runs per visible row (item_is_current), and the
         * uncached lookup copied every track in the
         * catalog for each row. */
        return crazypod_music_copy_track(
            podcast_track_index(index), track);
    default:
        return false;
    }
}

bool crazypod_music_feature_item_is_current(
    const struct route_state *state, int index)
{
    char current_path[MAX_PATH];
    struct crazypod_track track;

    if(state == NULL || index < 0)
        return false;
    if(state->route == MUSIC_ROUTE_QUEUE)
        return index == crazypod_queue_index() &&
            crazypod_queue_count() > 0;
    if(!crazypod_queue_copy_path(
           crazypod_queue_index(), current_path,
           sizeof(current_path)))
        return false;
    return crazypod_music_feature_copy_route_track(
               state, index, &track) &&
        strcmp(track.path, current_path) == 0;
}

void crazypod_music_feature_reset_view(void)
{
    crazypod_album_flow_screen_reset();
}

int crazypod_music_feature_sync_album_flow(void)
{
    return crazypod_album_flow_screen_sync();
}

bool crazypod_music_feature_render_special(
    lv_obj_t *parent, const struct route_state *state,
    const lv_font_t *metadata_font, int item_count,
    const char *(*item_title)(
        const struct route_state *state, int index),
    uint32_t primary_color, uint32_t secondary_color,
    uint32_t panel_color, bool gradient_highlight,
    crazypod_music_panel_factory make_panel)
{
    if(state->route == MUSIC_ROUTE_ALBUM_FLOW) {
        crazypod_album_flow_screen_render(
            parent, state, metadata_font);
        return true;
    }
    if(state->route != MUSIC_ROUTE_SEARCH)
        return false;
    {
        const struct crazypod_search_screen_context context = {
            .parent = parent,
            .query = crazypod_music_search_query(),
            .item_count = item_count,
            .primary_color = primary_color,
            .secondary_color = secondary_color,
            .panel_color = panel_color,
            .gradient_highlight = gradient_highlight,
            .metadata_font = metadata_font,
            .item_title = item_title,
            .make_panel = make_panel,
        };

        crazypod_search_screen_render(state, &context);
    }
    return true;
}

static struct crazypod_feature_input_context music_input_context;

static void music_input_render(void)
{
    music_input_context.render(false);
}

static void music_show_search_results(void)
{
    if(crazypod_music_search_count(
           crazypod_music_search_query()) > 0)
        music_input_context.push(
            MUSIC_ROUTE_SEARCH_RESULTS, -1);
}

bool crazypod_music_feature_handle_input(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    const struct crazypod_feature_input_context *context)
{
    const struct crazypod_music_input_actions actions = {
        .move_selection = context->move,
        .activate = context->activate,
        .render = music_input_render,
        .leave = context->pop,
        .show_search_results = music_show_search_results,
    };

    if(state->route != MUSIC_ROUTE_SEARCH)
        return false;
    music_input_context = *context;
    return crazypod_music_search_input_handle(
        event, &actions);
}

void crazypod_music_feature_render_root_preview(
    lv_obj_t *parent, int selected)
{
    crazypod_music_root_preview_render(parent, selected);
}

void crazypod_music_feature_render_item_preview(
    lv_obj_t *parent, const struct route_state *state,
    const struct crazypod_track *track,
    const lv_font_t *metadata_font)
{
    crazypod_music_item_preview_render(
        parent, state, track, metadata_font);
}

#endif

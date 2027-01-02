#include <assert.h>
#include <stddef.h>
#include <string.h>

#include "crazypod_collation.h"
#include "features/organizer/crazypod_calendar_model.h"
#include "presentation/crazypod_ui_menu_layout.h"
#include "presentation/crazypod_scene_motion.h"
#include "presentation/crazypod_ui_text.h"
#include "features/crazypod_feature.h"
#include "navigation/crazypod_feature_dispatcher.h"
#include "navigation/crazypod_alpha_jump.h"
#include "navigation/crazypod_navigation_command.h"
#include "navigation/crazypod_route_registry.h"

const char *crazypod_l10n_text(const char *text)
{
    return text != NULL && text[0] == '\x1f' ? text + 1 : text;
}

static void test_calendar(void)
{
    char time[6];

    assert(crazypod_ui_calendar_days_in_month(2024, 1) == 29);
    assert(crazypod_ui_calendar_days_in_month(2100, 1) == 28);
    assert(crazypod_ui_calendar_weekday(2026, 6, 28) == 2);
    assert(crazypod_ui_calendar_shift_date(20241231, 1) == 20250101);
    assert(crazypod_ui_calendar_shift_date(20240301, -1) == 20240229);
    assert(crazypod_ui_calendar_parse_minutes("09:30") == 570);
    assert(crazypod_ui_calendar_parse_minutes("bad") == -1);
    /* Invalid RTC/import values must not index tables
     * out of bounds or parse as a real time. */
    assert(crazypod_ui_calendar_days_in_month(2026, -1) == 31);
    assert(crazypod_ui_calendar_days_in_month(2026, 99) == 31);
    assert(crazypod_ui_calendar_weekday(2026, 99, 99) >= 0);
    assert(crazypod_ui_calendar_weekday(2026, 99, 99) < 7);
    assert(crazypod_ui_calendar_weekday(2026, -5, -9) >= 0);
    assert(crazypod_ui_calendar_weekday(2026, -5, -9) < 7);
    assert(crazypod_ui_calendar_parse_minutes("24:00") == -1);
    assert(crazypod_ui_calendar_parse_minutes("12:60") == -1);
    assert(crazypod_ui_calendar_parse_minutes("1a:30") == -1);
    assert(crazypod_ui_calendar_parse_minutes(NULL) == -1);
    crazypod_ui_calendar_format_time(time, sizeof(time), 570);
    assert(strcmp(time, "09:30") == 0);
    crazypod_ui_calendar_format_time(time, sizeof(time), 99999);
    assert(strcmp(time, "23:59") == 0);
    crazypod_ui_calendar_format_time(time, sizeof(time), -5);
    assert(strcmp(time, "") == 0);
}

static void test_note_layout(void)
{
    char window[256];
    char truncated[16];
    const char *body =
        "1234567890123456789012345678901234567890"
        "second line";
    const char *cjk =
        "中文中文中文中文中文中文中文中文中文中文中";
    const char *many =
        "1\n2\n3\n4\n5\n6\n7\n8\n9\n10";

    assert(crazypod_ui_text_note_line_count("") == 1);
    /* 40 half-width units per visual line. */
    assert(crazypod_ui_text_note_line_count(body) == 2);
    crazypod_ui_text_note_window(body, 1, window, sizeof(window));
    assert(strcmp(window, "second line") == 0);
    /* 21 CJK glyphs at 2 units: the last wraps. */
    assert(crazypod_ui_text_note_line_count(cjk) == 2);
    crazypod_ui_text_note_window(cjk, 1, window, sizeof(window));
    assert(strcmp(window, "中") == 0);
    /* Seven visible lines: starting at line 4 (index 3)
     * must reach the final line. */
    assert(CRAZYPOD_NOTE_WINDOW_LINES == 7);
    crazypod_ui_text_note_window(many, 3, window, sizeof(window));
    assert(strcmp(window, "4\n5\n6\n7\n8\n9\n10") == 0);
    crazypod_ui_text_note_window(many, -2, window, sizeof(window));
    assert(strcmp(window, "1\n2\n3\n4\n5\n6\n7") == 0);
    /* UTF-8-safe truncation never splits a character. */
    crazypod_ui_text_copy_truncated(
        truncated, 9, "ab中文cd");
    assert(strcmp(truncated, "ab中文") == 0);
    crazypod_ui_text_copy_truncated(
        truncated, 5, "ab中文cd");
    assert(strcmp(truncated, "ab") == 0);
    crazypod_ui_text_copy_truncated(truncated, 1, "abc");
    assert(strcmp(truncated, "") == 0);
}

static void test_editor(void)
{
    char text[16] = "ab";
    char cursor_text[16];
    size_t cursor = 1;

    crazypod_ui_text_insert(text, sizeof(text), &cursor, "中");
    assert(strcmp(text, "a中b") == 0);
    assert(cursor == 4);
    crazypod_ui_text_backspace_at(text, &cursor);
    assert(strcmp(text, "ab") == 0);
    assert(cursor == 1);

    crazypod_ui_text_append(text, sizeof(text), "文");
    assert(strcmp(text, "ab文") == 0);
    crazypod_ui_text_backspace(text);
    assert(strcmp(text, "ab") == 0);

    cursor = strlen("a中");
    crazypod_ui_text_move_cursor("a中b", &cursor, -1);
    assert(cursor == 1);
    crazypod_ui_text_move_cursor("a中b", &cursor, 1);
    assert(cursor == strlen("a中"));

    assert(strcmp(crazypod_ui_text_with_cursor(
                      "abc", 1, cursor_text, sizeof(cursor_text)),
                  "a|bc") == 0);
}

static void test_menu_layout(void)
{
    int thumb_y;
    int thumb_height;

    assert(crazypod_ui_menu_window_start(4, 3, 7) == 0);
    assert(crazypod_ui_menu_window_start(20, 0, 7) == 0);
    assert(crazypod_ui_menu_window_start(20, 10, 7) == 7);
    assert(crazypod_ui_menu_window_start(20, 19, 7) == 13);
    crazypod_ui_menu_scroll_thumb(
        20, 19, 7, 66, 164, 12,
        &thumb_y, &thumb_height);
    assert(thumb_height == 57);
    assert(thumb_y == 173);
}

static const char *section_title_at(
    int index, void *context)
{
    const char *const *titles = context;

    return titles[index];
}

static void test_collation(void)
{
    static const char *const titles[] = {
        "1 Song", "Alice", "Another", "北京",
        "重庆", "上海"
    };
    int target;
    char key;

    assert(crazypod_collation_initial(" Alice") == 'A');
    assert(crazypod_collation_initial("9 Songs") == '#');
    assert(crazypod_collation_initial("Édith") == 'E');
    assert(crazypod_collation_initial("愛") == 'A');
    assert(crazypod_collation_initial("北京") == 'B');
    assert(crazypod_collation_initial("重庆") == 'Z');
    assert(crazypod_collation_compare("9 Songs", "Alice") < 0);
    assert(crazypod_collation_compare("北京", "重庆") < 0);

    assert(crazypod_collation_section_target(
        6, 1, 1, section_title_at,
        (void *)titles, &target, &key));
    assert(target == 3);
    assert(key == 'B');
    assert(crazypod_collation_section_target(
        6, 5, -1, section_title_at,
        (void *)titles, &target, &key));
    assert(target == 4);
    assert(key == 'Z');
    assert(!crazypod_collation_section_target(
        6, 0, -1, section_title_at,
        (void *)titles, &target, &key));
}

static void test_alpha_jump_burst(void)
{
    struct crazypod_alpha_jump_state state;

    crazypod_alpha_jump_reset(&state);
    assert(!crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        1, 3, 100, 32, 7));
    assert(crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        1, 4, 110, 32, 7));
    assert(!crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        1, 1, 120, 32, 7));
    assert(crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        1, 6, 125, 32, 7));
    assert(!crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        -1, 1, 121, 32, 7));
    assert(!crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_SONGS, -1,
        -1, 6, 200, 32, 7));
    assert(!crazypod_alpha_jump_consume(
        &state, MUSIC_ROUTE_ARTISTS, -1,
        -1, 1, 201, 32, 7));
}

static void test_route_registry(void)
{
    int route;

    assert(crazypod_route_registry_validate());
    for(route = 0; route < CRAZYPOD_ROUTE_COUNT; ++route)
        assert(crazypod_route_registry_get(route) != NULL);
    assert(crazypod_route_registry_is_shell(EXTRAS_ROUTE_MENU));
    assert(crazypod_route_registry_feature(MUSIC_ROUTE_MENU)->id ==
           CRAZYPOD_FEATURE_MUSIC);
    assert(crazypod_route_registry_feature(MUSIC_ROUTE_QUEUE)->id ==
           CRAZYPOD_FEATURE_NOW_PLAYING);
    assert(crazypod_route_registry_feature(
               DIY_ROUTE_WALLPAPER_CROP)->id ==
           CRAZYPOD_FEATURE_CUSTOMIZE);
    assert(crazypod_route_registry_feature(
               DIY_ROUTE_HEADPHONE_POPUP)->id ==
           CRAZYPOD_FEATURE_CUSTOMIZE);
    assert(crazypod_route_registry_feature(MINIAPP_ROUTE_VIEW)->id ==
           CRAZYPOD_FEATURE_MINIAPPS);
    assert(crazypod_route_registry_feature(GAMEBOY_ROUTE_LIBRARY)->id ==
           CRAZYPOD_FEATURE_MINIAPPS);
    assert(crazypod_route_registry_has_flag(
        CLOCK_ROUTE_VIEW, CRAZYPOD_ROUTE_FLAG_FULLSCREEN));
    assert(crazypod_route_registry_has_flag(
        CLOCK_ROUTE_VIEW, CRAZYPOD_ROUTE_FLAG_DARK_STATUS));
    assert(crazypod_route_registry_has_flag(
        DIY_ROUTE_WALLPAPER_CROP,
        CRAZYPOD_ROUTE_FLAG_SOLID_BLACK));
    assert(crazypod_route_registry_has_flag(
        BOOKS_ROUTE_READER, CRAZYPOD_ROUTE_FLAG_BOOK_READER));
    assert(!crazypod_route_registry_has_flag(
        MUSIC_ROUTE_MENU, CRAZYPOD_ROUTE_FLAG_FULLSCREEN));
}

static void test_navigation_commands(void)
{
    struct crazypod_navigation_command command =
        crazypod_navigation_push(NOTES_ROUTE_READER, 7, 3);

    assert(command.kind == CRAZYPOD_NAVIGATION_PUSH);
    assert(command.route == NOTES_ROUTE_READER);
    assert(command.group == 7);
    assert(command.selected == 3);
    assert(command.transition);

    command = crazypod_navigation_render(false);
    assert(command.kind == CRAZYPOD_NAVIGATION_RENDER);
    assert(!command.transition);
    assert(crazypod_navigation_pop().kind == CRAZYPOD_NAVIGATION_POP);
    assert(crazypod_navigation_none().kind == CRAZYPOD_NAVIGATION_NONE);
}

static void test_scene_motion(void)
{
    struct crazypod_scene_motion_layout start;
    struct crazypod_scene_motion_layout middle;
    struct crazypod_scene_motion_layout end;

    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_PUSH, 0, 240, &start);
    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_PUSH, 512, 240, &middle);
    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_PUSH, 1024, 240, &end);
    assert(start.from_x == 0);
    assert(start.from_y == 0);
    assert(start.to_y == 240);
    assert(end.to_y == 0);
    assert(end.from_y == 0);
    assert(middle.to_y < 120);
    assert(start.edge_shadow_opacity > end.edge_shadow_opacity);

    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_POP, 0, 240, &start);
    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_POP, 1024, 240, &end);
    assert(start.from_x == 0);
    assert(start.from_y == 0);
    assert(start.to_y == 0);
    assert(end.from_y == 240);
    assert(end.to_y == 0);

    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_REPLACE, 0, 240, &start);
    crazypod_scene_motion_layout(
        CRAZYPOD_SCENE_MOTION_REPLACE, 1024, 240, &end);
    assert(start.from_x == 0);
    assert(start.from_y == 0);
    assert(start.to_y == 240);
    assert(end.from_y == 0);
    assert(end.to_y == 0);
    assert(crazypod_scene_motion_duration_ms(
               CRAZYPOD_SCENE_MOTION_PUSH) == 340);
}

static bool test_music_input_handler(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    void *context)
{
    int *calls = context;

    assert(state->route == MUSIC_ROUTE_MENU);
    assert(event->raw == 42);
    ++*calls;
    return true;
}

static int activation_calls;
static int render_calls;

static bool test_music_activate_handler(
    const struct route_state *state)
{
    assert(state->route == MUSIC_ROUTE_MENU);
    ++activation_calls;
    return true;
}

static void test_music_render_handler(
    const struct route_state *state)
{
    assert(state->route == MUSIC_ROUTE_MENU);
    ++render_calls;
}

static void test_feature_input_dispatcher(void)
{
    struct route_state state = { MUSIC_ROUTE_MENU, 0, -1 };
    const struct crazypod_input_event event = {
        42, 42, 0, false, false
    };
    int calls = 0;
    const struct crazypod_feature_bindings bindings = {
        .pressed = {
            [CRAZYPOD_FEATURE_MUSIC] =
                test_music_input_handler,
        },
        .activate = {
            [CRAZYPOD_FEATURE_MUSIC] =
                test_music_activate_handler,
        },
        .render = {
            [CRAZYPOD_FEATURE_MUSIC] =
                test_music_render_handler,
        },
        .context = &calls,
    };

    assert(!crazypod_feature_input_dispatch(
        &state, &event, CRAZYPOD_FEATURE_INPUT_RAW, &bindings));
    assert(crazypod_feature_input_dispatch(
        &state, &event, CRAZYPOD_FEATURE_INPUT_PRESSED, &bindings));
    assert(calls == 1);
    assert(crazypod_feature_activate_dispatch(&state, &bindings));
    assert(activation_calls == 1);
    assert(crazypod_feature_render_dispatch(&state, &bindings));
    assert(render_calls == 1);
    state.route = EXTRAS_ROUTE_MENU;
    assert(!crazypod_feature_input_dispatch(
        &state, &event, CRAZYPOD_FEATURE_INPUT_PRESSED, &bindings));
    assert(!crazypod_feature_activate_dispatch(&state, &bindings));
    assert(!crazypod_feature_render_dispatch(&state, &bindings));
}

int main(void)
{
    test_calendar();
    test_note_layout();
    test_editor();
    test_menu_layout();
    test_collation();
    test_alpha_jump_burst();
    test_route_registry();
    test_navigation_commands();
    test_scene_motion();
    test_feature_input_dispatcher();
    return 0;
}

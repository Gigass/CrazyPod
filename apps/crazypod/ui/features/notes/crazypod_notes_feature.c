#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include "../../../crazypod_notes.h"
#include "crazypod_notes_actions.h"
#include "crazypod_notes_controller.h"
#include "crazypod_notes_feature.h"
#include "crazypod_notes_input.h"
#include "crazypod_notes_screen.h"

#define SEARCH_ACTION_COUNT 3
#define SEARCH_CHARACTER_COUNT 36

static const char *const search_characters[SEARCH_CHARACTER_COUNT] = {
    CP_TR("A"), CP_TR("B"), CP_TR("C"), CP_TR("D"), CP_TR("E"), CP_TR("F"), CP_TR("G"), CP_TR("H"), CP_TR("I"), CP_TR("J"),
    CP_TR("K"), CP_TR("L"), CP_TR("M"), CP_TR("N"), CP_TR("O"), CP_TR("P"), CP_TR("Q"), CP_TR("R"), CP_TR("S"), CP_TR("T"),
    CP_TR("U"), CP_TR("V"), CP_TR("W"), "X", CP_TR("Y"), CP_TR("Z"),
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

static const char *search_title(int index)
{
    if(index >= 0 && index < SEARCH_CHARACTER_COUNT)
        return search_characters[index];
    if(index == SEARCH_CHARACTER_COUNT)
        return CP_TR("Space");
    if(index == SEARCH_CHARACTER_COUNT + 1)
        return CP_TR("Backspace");
    if(index == SEARCH_CHARACTER_COUNT + 2)
        return CP_TR("View Results");
    return "";
}

static const struct crazypod_note *menu_note(int index)
{
    return index < crazypod_notes_count()
        ? crazypod_note_get(index) : NULL;
}

int crazypod_notes_feature_item_count(
    const struct route_state *state)
{
    switch(state->route) {
    case NOTES_ROUTE_MENU:
        /* Zero notes shows the empty state instead of
         * a lone Search row. */
        return crazypod_notes_count() > 0
            ? crazypod_notes_count() + 1 : 0;
    case NOTES_ROUTE_SEARCH:
        return SEARCH_CHARACTER_COUNT + SEARCH_ACTION_COUNT;
    case NOTES_ROUTE_SEARCH_RESULTS:
        return crazypod_notes_search_count(
            crazypod_notes_controller_query());
    case NOTES_ROUTE_READER: {
        int lines =
            crazypod_notes_controller_reader_lines();

        return lines > CRAZYPOD_NOTE_WINDOW_LINES
            ? lines - CRAZYPOD_NOTE_WINDOW_LINES + 1 : 1;
    }
    default:
        return 0;
    }
}

const char *crazypod_notes_feature_title(
    const struct route_state *state)
{
    switch(state->route) {
    case NOTES_ROUTE_MENU:
        return CP_TR("NOTES");
    case NOTES_ROUTE_SEARCH:
        return crazypod_notes_controller_query()[0] != '\0'
            ? crazypod_notes_controller_query()
            : CP_TR("SEARCH NOTES");
    case NOTES_ROUTE_SEARCH_RESULTS:
        return CP_TR("RESULTS");
    case NOTES_ROUTE_READER: {
        const struct crazypod_note *note =
            crazypod_note_find((uint32_t)state->group);

        return note != NULL ? note->title : CP_TR("NOTE");
    }
    default:
        return "";
    }
}

bool crazypod_notes_feature_item_detail(
    const struct route_state *state, int index,
    const char **detail)
{
    const struct crazypod_note *note = NULL;

    *detail = NULL;
    if(state->route == NOTES_ROUTE_MENU) {
        if(index == crazypod_notes_count())
            *detail = CP_TR("Search title and body");
        else
            note = menu_note(index);
    }
    else if(state->route == NOTES_ROUTE_SEARCH_RESULTS)
        note = crazypod_notes_search_get(
            crazypod_notes_controller_query(), index);
    if(note != NULL)
        *detail = note->markdown ? CP_TR("Markdown note")
                                 : CP_TR("Text note");
    return true;
}

bool crazypod_notes_feature_item_title(
    const struct route_state *state, int index,
    const char **title)
{
    switch(state->route) {
    case NOTES_ROUTE_MENU: {
        const struct crazypod_note *note;

        if(index == crazypod_notes_count())
            *title = CP_TR("Search");
        else {
            note = menu_note(index);
            *title = note != NULL ? note->title : "";
        }
        return true;
    }
    case NOTES_ROUTE_SEARCH:
        *title = search_title(index);
        return true;
    case NOTES_ROUTE_SEARCH_RESULTS: {
        const struct crazypod_note *note =
            crazypod_notes_search_get(
                crazypod_notes_controller_query(), index);

        *title = note != NULL ? note->title : "";
        return true;
    }
    case NOTES_ROUTE_READER:
        *title = CP_TR("Reader");
        return true;
    default:
        return false;
    }
}

enum crazypod_menu_icon crazypod_notes_feature_item_icon(
    const struct route_state *state, int index)
{
    if(index < 0)
        return CRAZYPOD_MENU_ICON_NONE;
    switch(state->route) {
    case NOTES_ROUTE_MENU:
        return index == crazypod_notes_count()
            ? CRAZYPOD_MENU_ICON_SEARCH
            : CRAZYPOD_MENU_ICON_NOTE;
    case NOTES_ROUTE_SEARCH_RESULTS:
        return CRAZYPOD_MENU_ICON_NOTE;
    case NOTES_ROUTE_READER:
        return CRAZYPOD_MENU_ICON_READING;
    default:
        return CRAZYPOD_MENU_ICON_NONE;
    }
}

bool crazypod_notes_feature_activate(
    const struct route_state *state,
    const struct crazypod_notes_activation_host *host)
{
    const struct crazypod_notes_action action =
        crazypod_notes_actions_activate(state);

    if(action.kind == CRAZYPOD_NOTES_ACTION_UNHANDLED)
        return false;
    switch(action.kind) {
    case CRAZYPOD_NOTES_ACTION_RENDER:
        host->render(false);
        break;
    case CRAZYPOD_NOTES_ACTION_PUSH:
        host->push(action.route, action.group);
        break;
    case CRAZYPOD_NOTES_ACTION_OPEN_READER:
        host->open_reader(action.note_id);
        break;
    case CRAZYPOD_NOTES_ACTION_NONE:
    case CRAZYPOD_NOTES_ACTION_UNHANDLED:
    default:
        break;
    }
    return true;
}

bool crazypod_notes_feature_render(
    const struct route_state *state, lv_obj_t *parent)
{
    if(state->route != NOTES_ROUTE_READER)
        return false;
    crazypod_notes_screen_render_reader(
        parent, (uint32_t)state->group, state->selected,
        crazypod_notes_controller_reader_lines(),
        crazypod_notes_dark());
    return true;
}

static struct crazypod_feature_input_context notes_input_context;

static void notes_input_render(void)
{
    notes_input_context.render(false);
}

static void show_search_results(void)
{
    notes_input_context.push(
        NOTES_ROUTE_SEARCH_RESULTS, -1);
}

bool crazypod_notes_feature_handle_input(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    const struct crazypod_feature_input_context *context)
{
    const struct crazypod_notes_input_actions actions = {
        .move_selection = context->move,
        .activate = context->activate,
        .render = notes_input_render,
        .leave = context->pop,
        .show_search_results = show_search_results,
    };

    notes_input_context = *context;
    return crazypod_notes_input_handle(
        state->route, event, &actions);
}

void crazypod_notes_feature_enter(void)
{
    crazypod_notes_scan();
}

void crazypod_notes_feature_load_reader(uint32_t id)
{
    crazypod_notes_controller_load_reader(id);
}

bool crazypod_notes_feature_dark(void)
{
    return crazypod_notes_dark();
}

bool crazypod_notes_feature_route_dark(
    enum crazypod_route route)
{
    return route >= NOTES_ROUTE_MENU &&
        route <= NOTES_ROUTE_READER &&
        crazypod_notes_dark();
}

void crazypod_notes_feature_toggle_dark(void)
{
    (void)crazypod_notes_toggle_dark();
}

#endif

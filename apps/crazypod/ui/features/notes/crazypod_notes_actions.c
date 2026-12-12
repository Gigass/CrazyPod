#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include "../../../crazypod_notes.h"
#include "crazypod_notes_controller.h"
#include "crazypod_notes_actions.h"

#define SEARCH_CHAR_COUNT 36

static const char *const search_characters[SEARCH_CHAR_COUNT] = {
    CP_TR("A"), CP_TR("B"), CP_TR("C"), CP_TR("D"), CP_TR("E"), CP_TR("F"), CP_TR("G"), CP_TR("H"), CP_TR("I"), CP_TR("J"),
    CP_TR("K"), CP_TR("L"), CP_TR("M"), CP_TR("N"), CP_TR("O"), CP_TR("P"), CP_TR("Q"), CP_TR("R"), CP_TR("S"), CP_TR("T"),
    CP_TR("U"), CP_TR("V"), CP_TR("W"), "X", CP_TR("Y"), CP_TR("Z"),
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

static struct crazypod_notes_action action(
    enum crazypod_notes_action_kind kind)
{
    const struct crazypod_notes_action result = {
        .kind = kind,
    };
    return result;
}

static struct crazypod_notes_action push(
    enum crazypod_route route, int group)
{
    struct crazypod_notes_action result =
        action(CRAZYPOD_NOTES_ACTION_PUSH);

    result.route = route;
    result.group = group;
    return result;
}

static struct crazypod_notes_action open_reader(
    const struct crazypod_note *note)
{
    struct crazypod_notes_action result =
        action(CRAZYPOD_NOTES_ACTION_NONE);

    if(note != NULL) {
        result.kind = CRAZYPOD_NOTES_ACTION_OPEN_READER;
        result.note_id = note->id;
    }
    return result;
}

struct crazypod_notes_action crazypod_notes_actions_activate(
    const struct route_state *state)
{
    switch(state->route) {
    case NOTES_ROUTE_MENU:
        /* Notes first, Search last. With no notes the
         * list is empty and shows the empty state. */
        if(state->selected == crazypod_notes_count()) {
            crazypod_notes_controller_clear_query();
            return push(NOTES_ROUTE_SEARCH, -1);
        }
        return open_reader(
            crazypod_note_get(state->selected));
    case NOTES_ROUTE_SEARCH:
        if(state->selected < SEARCH_CHAR_COUNT)
            crazypod_notes_controller_append_query(
                search_characters[state->selected]);
        else if(state->selected == SEARCH_CHAR_COUNT)
            crazypod_notes_controller_append_query(" ");
        else if(state->selected == SEARCH_CHAR_COUNT + 1)
            crazypod_notes_controller_backspace_query();
        else if(crazypod_notes_controller_query()[0] != '\0')
            return push(NOTES_ROUTE_SEARCH_RESULTS, -1);
        return action(CRAZYPOD_NOTES_ACTION_RENDER);
    case NOTES_ROUTE_SEARCH_RESULTS:
        return open_reader(crazypod_notes_search_get(
            crazypod_notes_controller_query(), state->selected));
    case NOTES_ROUTE_READER:
        /* Read-only: Center does nothing here. */
        return action(CRAZYPOD_NOTES_ACTION_NONE);
    default:
        return action(CRAZYPOD_NOTES_ACTION_UNHANDLED);
    }
}

#endif

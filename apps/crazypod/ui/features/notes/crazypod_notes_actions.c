#include "config.h"

#ifdef IPOD_6G

#include "../../../crazypod_notes.h"
#include "crazypod_notes_controller.h"
#include "crazypod_notes_actions.h"

#define SEARCH_CHAR_COUNT 36

/* Plain ASCII, never CP_TR: the tagged form carries a
 * leading localization marker byte, and appending it
 * put that marker into the query itself, so a typed
 * letter could never match a title or body (only X
 * and the digits, which were untagged, searched).
 * The row labels in the feature file keep CP_TR for
 * display; every locale maps these letters to
 * themselves. */
static const char *const search_characters[SEARCH_CHAR_COUNT] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J",
    "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
    "U", "V", "W", "X", "Y", "Z",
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
    case NOTES_ROUTE_MENU: {
        int count = crazypod_notes_count();

        /* Notes first, Search last. With no notes the
         * list is empty and shows the empty state, so
         * there is no Search row to activate either:
         * selected == count == 0 must not open search
         * over an empty catalog. */
        if(count > 0 && state->selected == count) {
            crazypod_notes_controller_clear_query();
            return push(NOTES_ROUTE_SEARCH, -1);
        }
        return open_reader(
            crazypod_note_get(state->selected));
    }
    case NOTES_ROUTE_SEARCH: {
        bool changed;

        /* A no-op edit (full query, empty backspace,
         * View Results with nothing typed) must not
         * rebuild the whole screen for no change. */
        if(state->selected >= 0 &&
           state->selected < SEARCH_CHAR_COUNT)
            changed = crazypod_notes_controller_append_query(
                search_characters[state->selected]);
        else if(state->selected == SEARCH_CHAR_COUNT)
            changed = crazypod_notes_controller_append_query(" ");
        else if(state->selected == SEARCH_CHAR_COUNT + 1)
            changed =
                crazypod_notes_controller_backspace_query();
        else if(state->selected == SEARCH_CHAR_COUNT + 2 &&
                crazypod_notes_controller_query()[0] != '\0')
            return push(NOTES_ROUTE_SEARCH_RESULTS, -1);
        else
            return action(CRAZYPOD_NOTES_ACTION_NONE);
        return action(changed
            ? CRAZYPOD_NOTES_ACTION_RENDER
            : CRAZYPOD_NOTES_ACTION_NONE);
    }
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

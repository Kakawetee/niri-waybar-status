/* src/state.c */
#define _POSIX_C_SOURCE 200809L
#include "state.h"

#include <stdlib.h>
#include <string.h>

// It copies a String but it doesn't let it be NULL (it causes an error) 
// If s != NULL, return strdup(s), else, return NULL (s != NULL: strdup(s) else: NULL)
static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

// Free the window strings in memory
static void window_free(struct window *w) {
    free(w->title);
    free(w->app_id);
}

// It checks all windows in state *s to find the window with the id given as a parameter
struct window *state_find(const struct state *s, uint64_t id) {
    for (size_t i = 0; i < s->len; i++)

        if( s->windows[i].id == id ) return &s->windows[i];

    return NULL;
}

// It sets all the s struct to 0, with no windows, len = 0 and cap = 0, without focused window
void state_init (struct state *s) { memset(s, 0, sizeof *s); }

// Free in memory all the windows from state *s, also setting its length to 0 at the end
void state_clear_windows(struct state *s) {
    for (size_t i = 0; i < s->len; i++)
        window_free(&s->windows[i]);
    s->len = 0;
}

// Clear all the windows in the state *s, then free the queue and init to memset all to 0
void state_free(struct state *s) {
    state_clear_windows(s);
    free(s->windows);
    state_init(s);
}

// It saves a new window or updates an existing
int state_upsert_window(struct state *s, uint64_t id, const char *title, const char *app_id) {
    // Look for the window we want in state *s
    struct window *w = state_find(s, id);

    // If it doesn't exist
    if(!w) {
        // if it hits the cap the realloc() *windows in memory
        if (s->len == s->cap) {
            size_t ncap = s->cap ? s->cap * 2 : 16;
            struct window *n = realloc(s->windows, ncap * sizeof *n);
            if(!n) return -1;
            s->windows = n;
            s->cap = ncap;
        }
        
        w = &s->windows[s->len++];
        memset(w, 0, sizeof *w);
        w->id = id;
        w->title = NULL;
        w->app_id = NULL;
    }

    // Sets given title and app_id whether it exists or it doesn't
    char *t = dup_or_null(title);
    char *a = dup_or_null(app_id);
    free(w->title);
    free(w->app_id);
    w->title = t;
    w->app_id = a;
    return 0;
}

// Removes window from state then removes focus
void state_remove_window(struct state *s, uint64_t id) {
    struct window *w = state_find(s, id);

    if (!w) return;

    window_free(w);

    // First reduces length then gets the window array
    *w = s->windows[--s->len];
    if (s->has_focus && s->focused_id == id) s->has_focus = false;
}

const struct window *state_focused(const struct state *s) {
    // If s->has_focus, return focused window, else return NULL
    return s->has_focus ? state_find(s, s->focused_id) : NULL;
}

bool state_focused_column(const struct state *s, size_t *col, size_t *total) {
    const struct window *f = state_focused(s);
    if(!f || !f->has_pos || !f->has_workspace) return false;

    size_t max = 0;
    // Finds max window to guess queues length
    for (size_t i = 0; i < s->len; i++) {
        const struct window *w = &s->windows[i];
        if (w->has_workspace && w->workspace_id == f->workspace_id
            && w->has_pos && w->col > max)
            max = w->col;
    }
    // It gets the focused window and the last windows position
    *col = f->col;
    *total = max;
    return true;
}

/************** Workspaces  **************/ 

void state_clear_workspaces(struct state *s)
{
    for (size_t i = 0; i< s->ws_len; i++) free(s->workspaces[i].output);
    s->ws_len = 0;
}


struct workspace *state_find_workspace(const struct state *s, uint64_t id)
{
    for (size_t i = 0; i < s->ws_len; i++) 
        if(s->workspaces[i].id == id) return &s->workspaces[i];
    return NULL;
}

// It saves a new workspace or updates an existing one
int state_upsert_workspace(struct state *s, uint64_t id, const char *output, bool is_active,
        bool has_active_window, uint64_t active_window_id)
{
    struct workspace *w = state_find_workspace(s, id);

    if(!w) {
        if (s->ws_len == s->ws_cap) {
            size_t ncap = s->ws_cap ? s->ws_cap * 2 : 8;
            struct workspace *n = realloc(s->workspaces, ncap * sizeof *n);
            if (!n) return -1;
            s->workspaces = n;
            s->ws_cap = ncap;
        }

        w = &s->workspaces[s->ws_len++];
        memset(w, 0, sizeof *w);
        w->id = id;
    }

    char *o = dup_or_null(output);
    free(w->output);
    w->output = o;
    w->is_active = is_active;
    w->has_active_window = has_active_window;
    w->active_window_id = active_window_id;
    return 0;
}

// Marks a workspace as the visible one of its output (and the rest of that output as hidden)
void state_activate_workspace(struct state *s, uint64_t id) 
{
    struct workspace *a = state_find_workspace(s, id);
    if (!a) return;

    for (size_t i = 0; i < s->ws_len; i++) {
        struct workspace *w = &s->workspaces[i];
        bool same_output = (w->output && a->output) ? strcmp(w->output, a->output) == 0 : (w->output && a->output);

        if (same_output) w->is_active = false;
    }
    a->is_active = true;
}

// Column of the active window of the visible workspace of one output, and how many columns it has
bool state_output_column(const struct state *s, const char *output, size_t *col, size_t *total) {
    const struct workspace *ws = NULL;
    for (size_t i = 0; i < s->ws_len; i++) {
        const struct workspace *w = &s->workspaces[i];
        if (w->is_active && w->output && strcmp(w->output, output) == 0) { ws = w; break; }
    }
    if (!ws || !ws->has_active_window) return false;

    const struct window *f = state_find(s, ws->active_window_id);
    if (!f || !f->has_pos || !f->has_workspace || f->workspace_id != ws->id) return false;

    size_t max = 0;
    for (size_t i = 0; i < s->len; i++) {
        const struct window *w = &s->windows[i];
        if (w->has_workspace && w->workspace_id == ws->id && w->has_pos && w->col > max)
            max = w->col;
    }
    *col = f->col;
    *total = max;
    return true;
}

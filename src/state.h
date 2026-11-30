/* src/state.h */

#ifndef STATE_H
#define STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct window {
    uint64_t id;
    char *title;    /* NULL izan daiteke */
    char *app_id;   /* NULL izan daiteke */
};

struct state {
    struct window *windows;
    size_t len, cap;
    bool has_focus;
    uint64_t focused_id;
};

void state_init(struct state *s);
void state_free(struct state *s);
void state_clear_windows(struct state *s);
int  state_upsert_window(struct state *s, uint64_t id,
                        const char *title, const char *app_id);
void state_remove_window(struct state *s, uint64_t id);
const struct window *state_focused(const struct state *s);

#endif

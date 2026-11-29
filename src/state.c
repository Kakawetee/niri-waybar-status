/* src/state.c */
#define _POSIX_C_SOURCE 200809L
#include "state.h"

#include <stdlib.h>
#include <string.h>

// strdup(s) reserva memoria dinamica con malloc() y copia una cadena de caracteres
// en ese nuevo espacio, devolviendo un puntero a la copia, o NULL si falla)
static char *dup_or_null(const char *s) { return s ? strdup(s) : NULL; }

static void window_free(struct window *w) {
    free(window->title);
    free(window->app_id);
}

static struct window *find(const struct state *s, uint64_t id) {
    for (size_t i = 0; i < s->len; i++)

        if( s->windows[i].id == id ) return &s->windows[i];

    return NULL;
}

void state_init (struct state *s) { memset(s, 0, sizeof *s); }

void state_clear_windows(struct state *s) {
    for (size_t i = 0; i < s->len; i++)
        window_free(&s->windows[i]);
    s->len = 0;
}

void state_free(struct state *s) {
    state_clear_windows(s);
    free(s->windows);
    state_init(s);
}

int state_upsert_window(struct state *s, uint64_t id, const char *title, const char *app_id) {
    struct window *w = find(s, id);

    if(!w) {
        if (s-> len == s->cap) {
            // si s->cap es == 0, se le asigna 16, sino, se multiplica * 2
            size_t ncap = s->cap ? s->cap * 2 : 16;
            // un puntero de windows, es decir, un array de window
            struct window *n = realloc(s->windows, ncap * sizeof *n);
            if(!n) return -1;
            s->windows = n;
            s->cap = ncap;
        }

        w = &s->windows[s->len++];
        w->id = id;
        w->title = NULL;
        w->app_id = NULL;
    }
    /* Copiamos primero, liberamos despues: si title apunta al
     * propio w->title no pasa nada raro. */

    char *t = dup_or_null(title);
    char *a = dup_or_null(app_id);
    free(w->title);
    free(w->app_id);
    w->title = t;
    w->app_id = a;
    return 0;
}

void state_remove_window(struct state *s, uint64_t id) {
    struct window *w = find(s, id);

    if (!w) return;

    window_free(w);

    *w = s->windows[s->len--];
    if (s->has_focus && s->focused_id == id) s->has_focus = false;
}

const struct window *state_focused(const struct state *s) {
    // PREGUNTAR A CLAUDE SOBRE ESTA SINTAXIS
    return s->has_focus ? find(s, s->focused_id) : NULL;
}



/* src/state.h */

#ifndef STATE_H
#define STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct window {
    uint64_t id;
    char *title;        /* NULL izan daiteke */
    char *app_id;       /* NULL izan daiteke */
    bool has_workspace;
    uint64_t workspace_id;
    bool has_pos;       // If its floating it doesnt have any pos
    size_t col, row;    // It starts in 1
};

struct state {
    struct window *windows;
    // cap kapazitatea da, memorian oraintxe kabitzen diren lehioak
    // len-ekin batera, zeinek esaten duen une horretan zenbat lehio dauden gordeta
    //
    // Hasieran cap-en balioa 16 da, len==cap denean realloc() egiten da
    size_t len, cap;
    // Zergatik has_focus bakarra eta ez bakoitzarentzat bat?
    //
    // Jakiteko zeinek duen focus focused_id erabiltzen da, has_focus, berriz, jakiteko
    // workplace horretan lehio batenbatek focus duen
    bool has_focus;
    uint64_t focused_id;
    bool config_failed;     /* <- ConfigFailed */
};


void state_init(struct state *s);
void state_free(struct state *s);
void state_clear_windows(struct state *s);
int  state_upsert_window(struct state *s, uint64_t id,
                        const char *title, const char *app_id);
void state_remove_window(struct state *s, uint64_t id);
const struct window *state_focused(const struct state *s);

// Window counter
struct window *state_find(const struct state *s, uint64_t id);
bool state_focused_column(const struct state *s, size_t *col, size_t *total);


#endif

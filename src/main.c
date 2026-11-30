// GNUko extensioak aktibatzen ditu
#define _GNU_SOURCE
#include <cjson/cJSON.h>
#include <stdio.h>         // fprintf, perror, fdopen, getline, fputs, fflush
#include <stdlib.h>        // getenv, free
#include <string.h>        // strncpy, strlen
#include <sys/socket.h>    // socket, connect
#include <sys/un.h>        // struct sockaddr_un (sockets Unix)
#include <unistd.h>        // write

#include "state.h"

/* ---------- conexión ---------- */

static int connect_niri(void) {

    // NIRI_SOCKET ingurune aldagaia exportatu, Unix socket-aren helbidea eskuratuz
    const char *path = getenv("NIRI_SOCKET");
    if (!path) { fprintf(stderr, "NIRI_SOCKET on definido\n"); return -1;}
    
    // AF_UNIX: Unix domeinuko socket-a
    // SOCK_STREAM: Byte fluxua, konexiora zuzendua (TCP bezala)
    // 0: defektuzko protokoloa
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    // perror(): [ "socket" + ": " + errno + \n ]
    if (fd < 0) { perror("socket"); return -1; }

    // sa_family_t sun family    : Helbide mota, beti AF_UNIX
    // char        sun_path[108] : Socket-aren fitxategiari helbidea
    struct sockaddr_un addr = { .sun_family = AF_UNIX }; 
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    
    // &addr eskuratzeko casting-a egin behar da, horrekin batera, socket-a eta byte kopurua pasatzen zaio
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        // perror(): [ "connect" + ": " + errno + \n ]
        perror("connect"); 
        close(fd);
        return -1;
    }
   

    // \" C lengoaian " karakterea adierazteko erabiltzen da 
    const char *req = "\"EventStream\"\n";
    // Socketean "EventStream" idatzi, Nirik- ulertzen duen eskaeretako bat da
    // Honi, {"Ok":"Handled"} 
    if (write(fd, req, strlen(req)) < 0 ) { perror("write"); close(fd); return -1; }
    
    return fd;

}

/* ---------- JSON -> estado ---------- */

static void apply_window(struct state *s, const cJSON *w) {
    // Eskuratu uneko lehioaren balio guztiak
    const cJSON *id      = cJSON_GetObjectItemCaseSensitive(w, "id");
    const cJSON *title   = cJSON_GetObjectItemCaseSensitive(w, "title");
    const cJSON *app_id  = cJSON_GetObjectItemCaseSensitive(w, "app_id");
    const cJSON *focused = cJSON_GetObjectItemCaseSensitive(w, "is_focused");

    if (!cJSON_IsNumber(id)) return;
    uint64_t wid = (uint64_t)id->valuedouble;

    state_upsert_window(s, wid,
            cJSON_IsString(title)  ? title->valuestring : NULL,
            cJSON_IsString(app_id) ? app_id->valuestring : NULL);

    if (cJSON_IsTrue(focused)) {
        s->has_focus = true;
        s->focused_id = wid;
    }
}


/* Devuelve true si el estado cambió de forma que nos interesa. */
static bool handle_event(struct state *s, const cJSON *root) {
    cJSON *ev = root->child; /* objeto con un único campo */
    if (!ev || !ev->string) return false;
    const char *name = ev->string;

    if(strcmp(name, "WindowsChanged") == 0) {
        state_clear_windows(s);
        s->has_focus = false;
        const cJSON *w;
        cJSON_ArrayForEach(w, cJSON_GetObjectItemCaseSensitive(ev, "windows"))
            apply_window(s,w);
        return true;
    }
    if(strcmp(name, "WindowOpenedOrChanged") == 0) {
        const cJSON *w = cJSON_GetObjectItemCaseSensitive(ev, "window");
        if (w) apply_window(s, w);
        return true;
    }
    if(strcmp(name, "WindowClosed") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(ev, "id");
        if(cJSON_IsNumber(id))
            state_remove_window(s, (uint64_t)id->valuedouble);
        return true;
    }
    if(strcmp(name, "WindowFocusChanged") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(ev, "id");
        if (cJSON_IsNumber(id)) {
            s->has_focus = true;
            s->focused_id = (uint64_t)id->valuedouble;
        } else {
            s->has_focus = false;   /* id: null -> sin ventana enfocada */
        }
        return true;
    }
    return false;   /* el resto de eventos se ignoran por ahora */
}


/* ---------- estado -> waybar ---------- */


static void print_status(const struct state *s) {
    const struct window *w = state_focused(s);
    const char *text = (w && w->title) ? w->title : "";

    /* Dejamos que cJSON construya el JSON: escapa comillas y
     * caracteres raros del titulo por nosotros. */

    cJSON *out = cJSON_CreateObject();
    if(!out) return;
    cJSON_AddStringToObject(out, "text", text);
    char *str = cJSON_PrintUnformatted(out);
    if (str) {
        puts(str);
        fflush(stdout);
        free(str);
    }
    cJSON_Delete(out);
}


/* ---------- main ---------- */


int main(void) {
    int fd = connect_niri();
    if (fd < 0) return 1;

    FILE *f = fdopen(fd, "r");
    if (!f) { perror("fdopen"); return 1; }

    struct state st;
    state_init(&st);

    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, f) != -1) {
        cJSON *root = cJSON_Parse(line);
        if(!root) continue;
        if (handle_event(&st, root)) print_status(&st);
        cJSON_Delete(root);
    }

    free(line);
    state_free(&st);
    fclose(f);
    return(0);
}

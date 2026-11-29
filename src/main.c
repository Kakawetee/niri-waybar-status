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



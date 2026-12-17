// Activate GNU extensions
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <signal.h>
#include <time.h>
#include <cjson/cJSON.h>
#include <stdio.h>         // fprintf, perror, fdopen, getline, fputs, fflush
#include <stdlib.h>        // getenv, free
#include <string.h>        // strncpy, strlen
#include <sys/socket.h>    // socket, connect
#include <sys/un.h>        // struct sockaddr_un (sockets Unix)
#include <unistd.h>        // write

#include "state.h"
#include "dots.h"

#define RETRY_MAX 8

// Volatile forces compilator to re-read the variable
// without asuming it won't change
static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_fd = -1;  // Socket or -1

static const char *g_output = NULL;

/* ---------- signal handling ---------- */

static void on_signal(int sig) {
    (void)sig;
    int saved_errno = errno;
    g_stop = 1;

    if (g_fd >= 0) shutdown(g_fd, SHUT_RD);
    errno = saved_errno;
}

static void install_signals(void) {
    struct sigaction sa = { .sa_handler = on_signal };
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}


/* ---------- connection ---------- */

static int connect_niri(void) {

    // Export environment variable NIRI_SOCKET, to get the address from the Unix socket
    const char *path = getenv("NIRI_SOCKET");
    if (!path) { fprintf(stderr, "NIRI_SOCKET on definido\n"); return -1;}
    
    // AF_UNIX: Unix domain socket 
    // SOCK_STREAM: Byte sequence, oriented to communication (TCP)
    // 0: default protocol
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    // perror(): [ "socket" + ": " + errno + \n ]
    if (fd < 0) { perror("socket"); return -1; }

    // sa_family_t sun family    : Address type, always AF_UNIX
    // char        sun_path[108] : Path to Sockets file
    struct sockaddr_un addr = { .sun_family = AF_UNIX }; 
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    
    // To get &addr a cast is required -> connect(socket, address, byte count)
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        // perror(): [ "connect" + ": " + errno + \n ]
        perror("connect"); 
        close(fd);
        return -1;
    }
   

    // In C language, \" is used to write " without closing quotes
    const char *req = "\"EventStream\"\n";
    // Send "EventStream" to the socket, that's one of the requests that Niri understands
    // If you send it instead of writing on it it will return error code without killing the process
    if (send(fd, req, strlen(req), MSG_NOSIGNAL) < 0 ) { perror("send"); close(fd); return -1; }
    
    return fd;

}

/* ---------- JSON -> state ---------- */

// cJSON Node:
// type: which type of value it has (int, String, object..)
// string: the name of the key that it's parent has (for example, "title")
// valuestring: the content, if it's a string
// valuedouble: the content, if it's a number
// child: the first child, if it's an object or an array
// next: the next brother, the children of an object form an array

static void apply_layout(struct window *win, const cJSON *layout) {
    const cJSON *pos = cJSON_GetObjectItemCaseSensitive(layout, "pos_in_scrolling_layout");
    const cJSON *col = cJSON_GetArrayItem(pos, 0);
    const cJSON *row = cJSON_GetArrayItem(pos, 1);

    if (cJSON_IsArray(pos) && cJSON_IsNumber(col) && cJSON_IsNumber(row)) {
        win->has_pos = true;
        win->col = (size_t)col->valuedouble;
        win->row = (size_t)row->valuedouble;
    } else {
        win->has_pos = false;   /* null: floating window or without position */
    }
}

// const cJSON *w to READ-ONLY
static void apply_window(struct state *s, const cJSON *w) {
    // It goes through the children nodes and returns child pointer
    // which key coincides, 4 calls, 4 nodes
    const cJSON *id      = cJSON_GetObjectItemCaseSensitive(w, "id");
    const cJSON *title   = cJSON_GetObjectItemCaseSensitive(w, "title");
    const cJSON *app_id  = cJSON_GetObjectItemCaseSensitive(w, "app_id");
    const cJSON *focused = cJSON_GetObjectItemCaseSensitive(w, "is_focused");
    
    // Before reading it, check if type is number (Can aswell use _IsString, _IsTrue..)
    if (!cJSON_IsNumber(id)) return;
    // Cast to uint64_t for Niri
    uint64_t wid = (uint64_t)id->valuedouble;

    state_upsert_window(s, wid,
            cJSON_IsString(title)  ? title->valuestring : NULL,
            cJSON_IsString(app_id) ? app_id->valuestring : NULL);
    
    struct window *win = state_find(s, wid);
    if (win) {
        // applies layout to window in case it has a workspace
        const cJSON *ws = cJSON_GetObjectItemCaseSensitive(w, "workspace_id");
        win->has_workspace = cJSON_IsNumber(ws);
        win->workspace_id = win->has_workspace ? (uint64_t)ws->valuedouble : 0;
        apply_layout(win, cJSON_GetObjectItemCaseSensitive(w, "layout"));
    }

    if (cJSON_IsTrue(focused)) {
        s->has_focus = true;
        s->focused_id = wid;
    }
}

// Workspace: which output it is on, whether it is the visible one and which window is active in it
static void apply_workspace(struct state *s, const cJSON *w) {
    const cJSON *id     = cJSON_GetObjectItemCaseSensitive(w, "id");
    const cJSON *output = cJSON_GetObjectItemCaseSensitive(w, "output");
    const cJSON *active = cJSON_GetObjectItemCaseSensitive(w, "is_active");
    const cJSON *awid   = cJSON_GetObjectItemCaseSensitive(w, "active_window_id");

    if (!cJSON_IsNumber(id)) return;
    state_upsert_workspace(s, (uint64_t)id->valuedouble,
            cJSON_IsString(output) ? output->valuestring : NULL,
            cJSON_IsTrue(active),
            cJSON_IsNumber(awid),
            cJSON_IsNumber(awid) ? (uint64_t)awid->valuedouble : 0);
}

// It receives a tree from a line already parsed to guess the event and then handle it
static bool handle_event(struct state *s, const cJSON *root) {
    cJSON *ev = root->child;

    if (!ev || !ev->string) return false;
    const char *name = ev->string; // Gets events name

    if(strcmp(name, "WindowsChanged") == 0) {
        // Clears all windows because the state changed
        state_clear_windows(s);
        s->has_focus = false;

        const cJSON *w;
        // cJSON_ArrayForEach is a macro that makes w point to the first then the second and so on
        // it's like a for structure that checks the list with ->child and ->next
        cJSON_ArrayForEach(w, cJSON_GetObjectItemCaseSensitive(ev, "windows"))
            apply_window(s,w);
        return true;
    }
    if(strcmp(name, "WindowOpenedOrChanged") == 0) {
        const cJSON *w = cJSON_GetObjectItemCaseSensitive(ev, "window");
        // Update window state
        if (w) apply_window(s, w);
        return true;
    }
    if(strcmp(name, "WindowClosed") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(ev, "id");
        // Remove window with the id from the Case with "id" label
        if(cJSON_IsNumber(id))
            state_remove_window(s, (uint64_t)id->valuedouble);
        return true;
    }
    if(strcmp(name, "WindowFocusChanged") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(ev, "id");
        // Updates focus with no need to use apply_window
        if (cJSON_IsNumber(id)) {
            s->has_focus = true;
            s->focused_id = (uint64_t)id->valuedouble;
        } else {
            s->has_focus = false;   // No window focused
        }
        return true;
    }
    
    if(strcmp(name, "WorkspacesChanged") == 0) {
        // Full list of workspaces: it replaces the previous one
        state_clear_workspaces(s);
        const cJSON *w;
        cJSON_ArrayForEach(w, cJSON_GetObjectItemCaseSensitive(ev, "workspaces"))
            apply_workspace(s, w);
        return true;
    }
    if(strcmp(name, "WorkspaceActivated") == 0) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(ev, "id");
        if (cJSON_IsNumber(id))
            state_activate_workspace(s, (uint64_t)id->valuedouble);
        return true;
    }
    if(strcmp(name, "WorkspaceActiveWindowChanged") == 0) {
        const cJSON *wid  = cJSON_GetObjectItemCaseSensitive(ev, "workspace_id");
        const cJSON *awid = cJSON_GetObjectItemCaseSensitive(ev, "active_window_id");
        if (cJSON_IsNumber(wid)) {
            struct workspace *ws = state_find_workspace(s, (uint64_t)wid->valuedouble);
            if (ws) {
                ws->has_active_window = cJSON_IsNumber(awid);   // null: no window in it
                ws->active_window_id  = cJSON_IsNumber(awid) ? (uint64_t)awid->valuedouble : 0;
            }
        }
        return true;
    }

    if(strcmp(name, "ConfigLoaded") == 0) {
        const cJSON *failed = cJSON_GetObjectItemCaseSensitive(ev, "failed");
        s->config_failed = cJSON_IsTrue(failed);
        return true;
    }
    if(strcmp(name, "WindowLayoutsChanged") == 0) {
        const cJSON *changes = cJSON_GetObjectItemCaseSensitive(ev, "changes");
        const cJSON *pair;
        // Makes a cJSON for each object in the array
        cJSON_ArrayForEach(pair, changes) {
            const cJSON *id     = cJSON_GetArrayItem(pair, 0);
            const cJSON *layout = cJSON_GetArrayItem(pair, 1);
            if (!cJSON_IsNumber(id)) continue;
            // Finds window then applies layout
            struct window *win = state_find(s, (uint64_t)id->valuedouble);
            if (win) apply_layout(win, layout);
        }
        return true;
    }
    return false; 
}


/* ---------- state -> waybar ---------- */


static void print_status(const struct state *s) {
    char pos[32] = "";
    char dots[DOTS_BUF_SIZE] = "";
    const char *shown = pos;
    size_t col, total;

    // With --output: the active window of that monitor. Without it: the window with the focus
    bool found = g_output ? state_output_column(s, g_output, &col, &total)
                          : state_focused_column(s, &col, &total);

    if (found) {
        snprintf(pos, sizeof(pos), "%zu/%zu", col, total);
        
        if (build_dots(dots, sizeof(dots), (int)col, (int)total) == 0)
            shown = dots;
    }

    /* The config error has priority above the position */
    const char *text = s->config_failed ? "config error" : shown;
    const char *cls  = s->config_failed ? "error" : (text[0] ? "" : "empty");

    cJSON *out = cJSON_CreateObject();
    if(!out) return;
    cJSON_AddStringToObject(out, "text", text);
    cJSON_AddStringToObject(out, "class", cls);


    char *str = cJSON_PrintUnformatted(out);
    cJSON_Delete(out);
    if(!str) return;

    static char *last = NULL;
    if (!last || strcmp(last,str) != 0) {
        // Prints str and \n thats what ends the String for waybar
        puts(str);
        fflush(stdout);
        free(last);
        last = str;
    } else {
        free(str);
    }
}


/* ---------- run_stream / sleep ---------- */

/* It reads events until the socket closes or a signal comes */
static void run_stream(int fd, struct state *st) {
    FILE *f = fdopen(fd, "r");
    if (!f) { perror("fdopen"); close(fd); return; }

    g_fd = fd;
    char *line = NULL;
    size_t cap = 0;
    while (!g_stop && getline(&line, &cap, f) != -1) {
        cJSON *root = cJSON_Parse(line);
        if (!root) continue;
        if (handle_event(st, root)) print_status(st);
        cJSON_Delete(root);
    }
    g_fd = -1;
    free(line);
    fclose(f);
}

/* Sleeps for ms, in small portions, to stop execution if a signal arrives. */
static void sleep_ms(unsigned ms) { 
    while (ms > 0 && !g_stop) {
        unsigned step = ms < 100 ? ms : 100;
        struct timespec ts = { .tv_sec = 0, .tv_nsec = (long)step * 1000000L };
        nanosleep(&ts, NULL);
        ms -= step;
    }
}


/* ---------- main ---------- */

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [--output NAME]\n"
        "  -o, --output NAME   show the position on that monitor (e.g. DP-5, see `niri msg outputs`)\n"
        "                      without it, it follows the window that has the focus\n"
        "  -h, --help          show this help\n", prog);
}

int main(int argc, char **argv) {

    static const struct option opts[] = {
        { "output", required_argument, NULL, 'o' },
        { "help",   no_argument,       NULL, 'h' },
        { 0, 0, 0, 0 }
    };
    int c;
    while ((c = getopt_long(argc, argv, "o:h", opts, NULL)) != -1) {
        switch (c) {
        case 'o': g_output = optarg; break;
        case 'h': usage(argv[0]); return 0;
        default:  usage(argv[0]); return 2;
        }
    }
    if (optind < argc) { usage(argv[0]); return 2; }

    install_signals();

    struct state st;
    state_init(&st);

    int failures = 0;
    int rc = 0;

    while(!g_stop) {
        int fd = connect_niri();
        if (fd >= 0) {
            failures = 0;
            run_stream(fd, &st);

            // Lost connection (or signal): the state is no longer valid
            // Empty state and refresh output
            state_free(&st);
            if(!g_stop) print_status(&st);
        } else if(++failures >= RETRY_MAX) {
            fprintf(stderr, "niri-events: no connection after %d tries, exiting..\n", failures);
            rc = 1;
            break;
        }

        // Wait before trying: 0.5 after each, it dups each failure until 8s
        unsigned delay = 500u * (1u << (failures < 4 ? failures : 4));
        sleep_ms(delay);
    }

    state_free(&st);
    return rc;
}

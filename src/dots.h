#ifndef DOTS_H
#define DOTS_H

#include <stdio.h>
#include <stddef.h>

#define DOT_COLOR_ACTIVE "#cba6f7"
#define DOT_COLOR_INACTIVE "#4a4663"

#define DOTS_BUF_SIZE 2048


static inline int build_dots(char *buf, size_t size, int pos, int total)
{
    size_t len = 0;

    if (!buf || size == 0) return -1;

    buf[0] = '\0';
    if (total < 1 || pos < 1 || pos > total) return 1;

    for (int i = 1; i <= total; i++) {
        int n;
        if (i == pos)
            n = snprintf(buf + len, size - len, "<span color='" DOT_COLOR_ACTIVE "' font_size='large'>●</span>");
        else
            n = snprintf(buf + len, size - len, "<span color='" DOT_COLOR_INACTIVE "'>●</span>");

        if (n < 0  || (size_t)n >= size - len) {
            buf[0] = '\0';
            return -1;
        }
        len  += (size_t)n;

        if (i < total) {
            n = snprintf(buf + len, size - len, " ");
            if (n < 0 || (size_t)n >= size - len) {
                buf[0] = '\0';
                return -1;
            }
            len += (size_t)n;
        }
    }
    return 0;
}

#endif

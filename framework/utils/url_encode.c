/**
 * @file    url_encode.c
 * @brief   通用 URL 百分号编码实现（RFC 3986）
 */

#include "url_encode.h"

int url_encode(const char *src, char *dst, int dst_size)
{
    if (!src || !dst || dst_size < 1) return -1;

    int pos = 0;
    for (const char *p = src; *p; p++) {
        const char *escape = (void*)0;
        switch (*p) {
        case '+':  escape = "%2B"; break;
        case ' ':  escape = "%20"; break;
        case '/':  escape = "%2F"; break;
        case '?':  escape = "%3F"; break;
        case '%':  escape = "%25"; break;
        case '#':  escape = "%23"; break;
        case '&':  escape = "%26"; break;
        case '=':  escape = "%3D"; break;
        default:   break;
        }

        if (escape) {
            if (pos + 3 >= dst_size) return -1;
            dst[pos++] = escape[0];
            dst[pos++] = escape[1];
            dst[pos++] = escape[2];
        } else {
            if (pos + 1 >= dst_size) return -1;
            dst[pos++] = *p;
        }
    }
    dst[pos] = '\0';
    return pos;
}

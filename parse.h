/*
 * parse.h - the text parsers kiyoctl and kiyo-sharp share: device ids, --roi and profile lines.
 * Plain C library calls only (no Windows headers), so the fuzzer in fuzz/ builds them on Linux.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#ifndef KIYO_PARSE_H
#define KIYO_PARSE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

/* vid_XXXX&pid_YYYY out of a device path or symbolic link. 0 when it is not a USB device. */
static inline int kiyo_parse_ids(const wchar_t *path, int *vid, int *pid) {
    wchar_t low[1024];
    size_t i = 0;
    for (; path[i] && i < 1023; i++) low[i] = (wchar_t)towlower((wint_t)path[i]);
    low[i] = 0;
    const wchar_t *v = wcsstr(low, L"vid_"), *p = wcsstr(low, L"pid_");
    if (!v || !p) return 0;
    unsigned uv = 0, up = 0;
    if (swscanf(v + 4, L"%4x", &uv) != 1 || swscanf(p + 4, L"%4x", &up) != 1) return 0;
    *vid = (int)uv;
    *pid = (int)up;
    return 1;
}

/* "left,top,right,bottom" as fractions 0 to 1, left < right and top < bottom. 0 when it is not. */
static inline int kiyo_parse_roi(const char *s, double r[4]) {
    double t[4];
    if (sscanf(s, "%lf,%lf,%lf,%lf", &t[0], &t[1], &t[2], &t[3]) != 4) return 0;
    if (!(t[0] >= 0 && t[1] >= 0 && t[2] <= 1 && t[3] <= 1 && t[0] < t[2] && t[1] < t[3])) return 0;
    memcpy(r, t, sizeof t);
    return 1;
}

/* One profile line "key=value": cuts it at '=', points *key at the key and reads the value.
   0 for a comment or a line with no '='. */
static inline int kiyo_profile_line(char *line, char **key, long *value) {
    char *eq = strchr(line, '=');
    if (line[0] == '#' || !eq) return 0;
    *eq = 0;
    *key = line;
    *value = strtol(eq + 1, NULL, 10);
    return 1;
}

#endif

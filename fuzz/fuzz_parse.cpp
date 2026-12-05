/*
 * libFuzzer target for parse.h: device ids, --roi and profile lines, the text kiyoctl and
 * kiyo-sharp read from Windows, the command line and profile files.
 * Build (ClusterFuzzLite does this): clang++ -fsanitize=fuzzer,address -I.. fuzz_parse.cpp
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../parse.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size > 4096) return 0;

    /* profile line and --roi: a NUL-terminated copy, as fgets and argv give it */
    char *line = (char *)malloc(size + 1);
    if (!line) return 0;
    memcpy(line, data, size);
    line[size] = 0;
    double r[4] = {0, 0, 1, 1};
    if (kiyo_parse_roi(line, r) && !(r[0] >= 0 && r[0] < r[2] && r[2] <= 1 && r[1] >= 0 && r[1] < r[3] && r[3] <= 1))
        abort(); /* an accepted --roi must be inside the picture */
    char *key;
    long v;
    if (kiyo_profile_line(line, &key, &v) && strchr(key, '=')) abort(); /* the key stops at the first '=' */
    free(line);

    /* device path: bytes widened to wchar_t, longer than the 1023-char buffer on purpose */
    wchar_t *path = (wchar_t *)malloc((size + 1) * sizeof(wchar_t));
    if (!path) return 0;
    for (size_t i = 0; i < size; i++) path[i] = (wchar_t)data[i];
    path[size] = 0;
    int vid = -1, pid = -1;
    if (kiyo_parse_ids(path, &vid, &pid) && (vid < 0 || vid > 0xffff || pid < 0 || pid > 0xffff)) abort();
    free(path);
    return 0;
}

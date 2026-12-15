#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trace.h"

static int trace_compare_points(const void *a, const void *b) {
    const int *p = (const int *)a;
    const int *q = (const int *)b;

    if (p[0] != q[0]) {
        return (p[0] < q[0]) ? -1 : 1;
    }
    if (p[1] != q[1]) {
        return (p[1] < q[1]) ? -1 : 1;
    }
    return 0;
}

/* Appends "tag:x,y;x,y" (or "tag:-"), sorted. Returns the new length, or -1 if it does not fit. */
static int trace_append_points(char *out, size_t size, int length, char tag,
        const int points[TRACE_MAX_POINTS][2], int count) {
    int sorted[TRACE_MAX_POINTS][2];
    int written;

    if (count < 0 || count > TRACE_MAX_POINTS) {
        return -1;
    }
    memcpy(sorted, points, sizeof(sorted[0]) * (size_t)count);
    qsort(sorted, (size_t)count, sizeof(sorted[0]), trace_compare_points);

    written = snprintf(out + length, size - (size_t)length, " %c:%s", tag, count == 0 ? "-" : "");
    if (written < 0 || (size_t)(length + written) >= size) {
        return -1;
    }
    length += written;
    for (int i = 0; i < count; i++) {
        written = snprintf(out + length, size - (size_t)length, "%s%d,%d",
            i == 0 ? "" : ";", sorted[i][0], sorted[i][1]);
        if (written < 0 || (size_t)(length + written) >= size) {
            return -1;
        }
        length += written;
    }
    return length;
}

int trace_format(const trace_state_t *state, char *out, size_t size) {
    int length;

    if (state == NULL || out == NULL || size == 0) {
        return -1;
    }
    length = snprintf(out, size, "%d %d %d %02x %d %ld %d", state->level, state->x, state->y, state->flags,
        state->sprite, state->score, state->lives);
    if (length < 0 || (size_t)length >= size) {
        return -1;
    }
    length = trace_append_points(out, size, length, 'm', state->monsters, state->monster_count);
    if (length < 0) {
        return -1;
    }
    return trace_append_points(out, size, length, 's', state->shots, state->shot_count);
}

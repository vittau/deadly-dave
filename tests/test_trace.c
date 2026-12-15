#include <stdio.h>
#include <string.h>

#include "trace.h"

static int failures = 0;

static void expect_line(const char *what, const trace_state_t *state, const char *want) {
    char line[TRACE_LINE_MAX];
    int length = trace_format(state, line, sizeof(line));

    if (length < 0 || strcmp(line, want) != 0 || length != (int)strlen(want)) {
        printf("  FAIL: %s: expected \"%s\", got \"%s\" (%d) \n", what, want, length < 0 ? "" : line, length);
        failures++;
    }
}

/* Nothing in play: the flags in two hex digits, and a dash for each empty list. */
static void check_empty(void) {
    trace_state_t state;

    memset(&state, 0, sizeof(state));
    state.level = 3;
    state.x = 32;
    state.y = 96;
    state.flags = 0x24;
    state.lives = 3;
    state.sprite = 56;
    expect_line("empty", &state, "3 32 96 24 56 0 3 m:- s:-");
    state.flags = 0;
    state.score = 99999;
    expect_line("dead", &state, "3 32 96 00 56 99999 3 m:- s:-");
}

/* The two games number their monsters and shots differently: both lists come out sorted, by x then y. */
static void check_sorted(void) {
    trace_state_t state;

    memset(&state, 0, sizeof(state));
    state.level = 9;
    state.x = -3;
    state.y = 250;
    state.flags = 0x30;
    state.monster_count = 3;
    state.monsters[0][0] = 951; state.monsters[0][1] = 69;
    state.monsters[1][0] = 711; state.monsters[1][1] = 70;
    state.monsters[2][0] = 711; state.monsters[2][1] = 69;
    state.shot_count = 2;
    state.shots[0][0] = 502; state.shots[0][1] = 85;
    state.shots[1][0] = -14; state.shots[1][1] = 85;
    expect_line("sorted", &state, "9 -3 250 30 0 0 0 m:711,69;711,70;951,69 s:-14,85;502,85");
    /* Sorting works on a copy. */
    if (state.monsters[0][0] != 951 || state.shots[1][0] != -14) {
        printf("  FAIL: trace_format() changed the state \n");
        failures++;
    }
}

/* A buffer too short, or a list longer than the state holds, is refused instead of cut short. */
static void check_limits(void) {
    trace_state_t state;
    char small[12];

    memset(&state, 0, sizeof(state));
    if (trace_format(&state, small, sizeof(small)) != -1) {
        printf("  FAIL: a short buffer was accepted \n");
        failures++;
    }
    state.monster_count = TRACE_MAX_POINTS + 1;
    if (trace_format(&state, small, 0) != -1 || trace_format(NULL, small, sizeof(small)) != -1) {
        printf("  FAIL: a bad call was accepted \n");
        failures++;
    }
    {
        char line[TRACE_LINE_MAX];

        if (trace_format(&state, line, sizeof(line)) != -1) {
            printf("  FAIL: %d monsters were accepted \n", TRACE_MAX_POINTS + 1);
            failures++;
        }
    }
}

/* Every line of the original's traces, its demos' and the random ones', is one trace_format() writes. */
static void check_files(void) {
    static const int demos[] = { 1, 2, 3, 4, 5, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };

    for (size_t d = 0; d < sizeof(demos) / sizeof(demos[0]); d++) {
        int n = demos[d];
        char path[64];
        char line[TRACE_LINE_MAX + 2];
        FILE *f;
        int lines = 0;

        snprintf(path, sizeof(path), "demos/demo%d.trace", n);
        f = fopen(path, "r");
        if (f == NULL) {
            printf("  FAIL: cannot open %s \n", path);
            failures++;
            continue;
        }
        while (fgets(line, sizeof(line), f) != NULL) {
            trace_state_t state;
            char monsters[TRACE_LINE_MAX];
            char shots[TRACE_LINE_MAX];
            char again[TRACE_LINE_MAX];

            if (line[0] == '#') {
                continue;
            }
            line[strcspn(line, "\r\n")] = '\0';
            memset(&state, 0, sizeof(state));
            if (sscanf(line, "%d %d %d %x %d %ld %d m:%255s s:%255s", &state.level, &state.x, &state.y,
                    &state.flags, &state.sprite, &state.score, &state.lives, monsters, shots) != 9) {
                printf("  FAIL: %s: unreadable line \"%s\" \n", path, line);
                failures++;
                break;
            }
            for (char *p = strcmp(monsters, "-") ? monsters : NULL; p != NULL && state.monster_count < TRACE_MAX_POINTS; ) {
                sscanf(p, "%d,%d", &state.monsters[state.monster_count][0], &state.monsters[state.monster_count][1]);
                state.monster_count++;
                p = strchr(p, ';');
                p = p ? p + 1 : NULL;
            }
            for (char *p = strcmp(shots, "-") ? shots : NULL; p != NULL && state.shot_count < TRACE_MAX_POINTS; ) {
                sscanf(p, "%d,%d", &state.shots[state.shot_count][0], &state.shots[state.shot_count][1]);
                state.shot_count++;
                p = strchr(p, ';');
                p = p ? p + 1 : NULL;
            }
            if (trace_format(&state, again, sizeof(again)) < 0 || strcmp(again, line) != 0) {
                printf("  FAIL: %s: \"%s\" comes back as \"%s\" \n", path, line, again);
                failures++;
                break;
            }
            lines++;
        }
        fclose(f);
        if (lines == 0) {
            printf("  FAIL: %s has no steps \n", path);
            failures++;
        }
    }
}

int main(void) {
    printf("traces \n");

    check_empty();
    check_sorted();
    check_limits();
    check_files();

    if (failures == 0) {
        printf("  all checks passed \n");
        return 0;
    }

    printf("  %d check(s) failed \n", failures);
    return 1;
}

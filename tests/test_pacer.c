#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "config.h"
#include "pacer.h"

static int failures = 0;

static void expect_i64(const char *what, long long got, long long want) {
    if (got != want) {
        printf("  FAIL: %s: expected %lld, got %lld \n", what, want, got);
        failures++;
    }
}

static frame_pacer_t pacer_at(uint64_t now) {
    frame_pacer_t pacer;

    memset(&pacer, 0, sizeof(pacer));
    pacer.frame_begin = now;
    pacer.next_frame = now;
    return pacer;
}

/* The FPS LIMIT rows, and REFRESH aimed a 64th under one refresh. */
static void check_budget(void) {
    const uint64_t refresh = 16666667;

    expect_i64("30 fps", (long long)pacer_budget_ns(0, refresh), 33333333);
    expect_i64("60 fps", (long long)pacer_budget_ns(1, refresh), 16666666);
    expect_i64("120 fps", (long long)pacer_budget_ns(2, refresh), 8333333);
    expect_i64("refresh, a shade under it",
        (long long)pacer_budget_ns(FPS_LIMIT_REFRESH_INDEX, refresh), (long long)(refresh - refresh / 64));
    expect_i64("unlimited has no budget", (long long)pacer_budget_ns(FPS_LIMIT_UNLIMITED_INDEX, refresh), 0);
}

/*
 * The game speed does not follow the frame rate: whatever the frames are, a
 * second of them runs the 71 whole 14 ms steps a second holds, and what is
 * left over waits in the accumulator for the next frame.
 */
static void check_steps_follow_time(void) {
    const uint64_t periods[] = { 4166667, 8333333, 11111111, 16666667, 33333333, 40000000 };

    for (size_t i = 0; i < sizeof(periods) / sizeof(periods[0]); i++) {
        frame_pacer_t pacer = pacer_at(1000);
        uint64_t now = 1000;
        long long steps = 0;
        char what[64];

        while (now + periods[i] <= 1000 + (uint64_t)SDL_NS_PER_SECOND) {
            now += periods[i];
            steps += pacer_account(&pacer, now, periods[i]);
        }
        snprintf(what, sizeof(what), "steps in a second at a %llu ns frame",
            (unsigned long long)periods[i]);
        expect_i64(what, steps + pacer.accumulator / LOGIC_STEP_NS,
            (long long)((now - 1000) / (uint64_t)LOGIC_STEP_NS));
        snprintf(what, sizeof(what), "leftover under a step at a %llu ns frame",
            (unsigned long long)periods[i]);
        expect_i64(what, pacer.accumulator < LOGIC_STEP_NS, 1);
    }
}

static void check_short_and_long_frames(void) {
    frame_pacer_t pacer = pacer_at(0);

    expect_i64("a frame shorter than a step runs none", pacer_account(&pacer, 5000000, 16666666), 0);
    expect_i64("and keeps the time", pacer.accumulator, 5000000);
    expect_i64("which the next frame spends", pacer_account(&pacer, 14000000, 16666666), 1);
    expect_i64("leaving the rest", pacer.accumulator, 0);

    /* A dragged window or a suspend: the catch-up is bounded and the rest dropped. */
    expect_i64("a long stall runs at most the cap",
        pacer_account(&pacer, 14000000 + (uint64_t)SDL_NS_PER_SECOND, 16666666), LOGIC_MAX_STEPS);
    expect_i64("and forgets the time it could not keep up with", pacer.accumulator, 0);
}

/* The deadline moves a budget at a time, and lines up with now after an overrun. */
static void check_deadline(void) {
    frame_pacer_t pacer = pacer_at(0);

    pacer_account(&pacer, 0, 16000000);
    expect_i64("on time, one budget on", (long long)pacer.next_frame, 16000000);
    pacer_account(&pacer, 16000000, 16000000);
    expect_i64("on time again, another", (long long)pacer.next_frame, 32000000);
    pacer_account(&pacer, 90000000, 16000000);
    expect_i64("late, a budget from now", (long long)pacer.next_frame, 106000000);
}

int main(void) {
    printf("frame pacer \n");

    check_budget();
    check_steps_follow_time();
    check_short_and_long_frames();
    check_deadline();

    if (failures == 0) {
        printf("  all checks passed \n");
        return 0;
    }

    printf("  %d check(s) failed \n", failures);
    return 1;
}

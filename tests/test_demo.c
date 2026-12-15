#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "demo.h"

static int failures = 0;

static void expect_int(const char *what, int got, int want) {
    if (got != want) {
        printf("  FAIL: %s: expected %d, got %d \n", what, want, got);
        failures++;
    }
}

/* Level 3, right for a frame, a gap of 2 + 1 idle frames, up and left with fire, the end. */
static void check_decode(void) {
    const uint8_t data[] = { 0x02, 0x02, 0x20, 0x02, 0x87, 0x30 };
    demo_t demo;
    demo_input_t input;

    expect_int("opens", demo_open(&demo, data, sizeof(data)), 0);
    expect_int("level is 1 based", demo.level, 3);

    expect_int("frame 1 is there", demo_next(&demo, 1, &input), 1);
    expect_int("frame 1 right", input.right, 1);
    expect_int("frame 1 not left", input.left, 0);

    for (int i = 0; i < 3; i++) {
        expect_int("a gap frame is there", demo_next(&demo, 1, &input), 1);
        expect_int("a gap frame presses nothing",
            input.left + input.right + input.up + input.down + input.fire + input.jetpack, 0);
    }

    expect_int("frame 5 is there", demo_next(&demo, 1, &input), 1);
    expect_int("frame 5 up", input.up, 1);
    expect_int("frame 5 left", input.left, 1);
    expect_int("a press does not fire yet", input.fire, 0);

    expect_int("the end byte ends it", demo_next(&demo, 1, &input), 0);
    expect_int("and stays ended", demo_next(&demo, 1, &input), 0);
    demo_close(&demo);

    expect_int("a level past the last is refused",
        demo_open(&demo, (const uint8_t *)"\x0a\x30", 2), -1);
}

/*
 * The original's button: held, it counts down from 30 and acts when it gets
 * to 0 (then every 30 frames); let go early, it acts on the release; it never
 * acts for a Dave who is not alive, and acts once he is.
 */
static void check_button(void) {
    int timer = DEMO_BUTTON_REST;
    int acted = 0;

    expect_int("at rest, not pressed, nothing", demo_button(&timer, 0, 1), 0);
    expect_int("a press does nothing", demo_button(&timer, 1, 1), 0);
    expect_int("the release acts", demo_button(&timer, 0, 1), 1);
    expect_int("and the counter is back at rest", timer, DEMO_BUTTON_REST);

    for (int i = 0; i < 30; i++) {
        acted += demo_button(&timer, 1, 1);
    }
    expect_int("held 30 frames, it acts once", acted, 1);

    timer = DEMO_BUTTON_REST;
    demo_button(&timer, 1, 0);
    expect_int("released while Dave is gone, nothing", demo_button(&timer, 0, 0), 0);
    expect_int("it acts once he is back", demo_button(&timer, 0, 1), 1);
}

/* What the recorder writes plays back as the same held input, frame for frame. */
static void check_round_trip(void) {
    demo_recorder_t recorder;
    demo_t demo;
    demo_input_t held[600];
    demo_input_t input;
    int frames = (int)(sizeof(held) / sizeof(held[0]));

    memset(held, 0, sizeof(held));
    for (int i = 0; i < frames; i++) {
        /* Long idle runs (over 256 frames) and every direction and button. */
        if (i >= 10 && i < 400) {
            continue;
        }
        held[i].left = (i % 7) == 1;
        held[i].right = (i % 5) == 2;
        held[i].up = (i % 3) == 0;
        held[i].down = !held[i].up && (i % 4) == 1;
        held[i].fire = (i % 11) < 4;
        held[i].jetpack = (i % 13) == 0;
        /* The format has one key a side: left wins over right, as recorded. */
        if (held[i].left) {
            held[i].right = 0;
        }
        /* And the original reads down with a side as the side alone. */
        if (held[i].left || held[i].right) {
            held[i].down = 0;
        }
    }

    expect_int("record starts", demo_record_start(&recorder, 9), 0);
    for (int i = 0; i < frames; i++) {
        demo_record_frame(&recorder, &held[i]);
    }
    expect_int("record finishes", demo_record_finish(&recorder), 0);

    expect_int("the recording opens", demo_open(&demo, recorder.data, recorder.size), 0);
    expect_int("on its level", demo.level, 9);
    {
        int fire_timer = DEMO_BUTTON_REST;
        int jetpack_timer = DEMO_BUTTON_REST;

        for (int i = 0; i < frames; i++) {
            char what[160];

            expect_int("a recorded frame is there", demo_next(&demo, 1, &input), 1);
            snprintf(what, sizeof(what), "frame %d left", i);
            expect_int(what, input.left, held[i].left);
            snprintf(what, sizeof(what), "frame %d right", i);
            expect_int(what, input.right, held[i].right);
            snprintf(what, sizeof(what), "frame %d up", i);
            expect_int(what, input.up, held[i].up);
            snprintf(what, sizeof(what), "frame %d down", i);
            expect_int(what, input.down, held[i].down);
            snprintf(what, sizeof(what), "frame %d fire", i);
            expect_int(what, input.fire, demo_button(&fire_timer, held[i].fire, 1));
            snprintf(what, sizeof(what), "frame %d jetpack", i);
            expect_int(what, input.jetpack, demo_button(&jetpack_timer, held[i].jetpack, 1));
        }
    }
    expect_int("and it ends there", demo_next(&demo, 1, &input), 0);
    demo_close(&demo);
    demo_record_free(&recorder);
}

/* The demos extract-demos.py wrote: each opens and reads to its end byte. */
static void check_files(void) {
    for (int number = 1; number <= DEMO_COUNT; number++) {
        char path[64];
        char what[160];
        size_t size = 0;
        uint8_t *data;
        demo_t demo;
        demo_input_t input;
        int frames = 0;

        snprintf(path, sizeof(path), "../res/demos/demo%d.dav", number);
        data = (uint8_t *)SDL_LoadFile(path, &size);
        snprintf(what, sizeof(what), "%s is there", path);
        expect_int(what, data != NULL, 1);
        if (data == NULL) {
            continue;
        }
        snprintf(what, sizeof(what), "%s opens", path);
        expect_int(what, demo_open(&demo, data, size), 0);
        while (demo_next(&demo, 1, &input) && frames < 100000) {
            frames++;
        }
        snprintf(what, sizeof(what), "%s ends on its last byte", path);
        expect_int(what, (int)demo.pos, (int)size - 1);
        demo_close(&demo);
        SDL_free(data);
    }
}

int main(void) {
    printf("demos \n");

    check_decode();
    check_button();
    check_round_trip();
    check_files();

    if (failures == 0) {
        printf("  all checks passed \n");
        return 0;
    }

    printf("  %d check(s) failed \n", failures);
    return 1;
}

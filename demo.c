/*
 * Plays back the original's attract mode demos. The decoding is the
 * original's own (UNPACKED_DAVE.EXE, 0x4827): a byte per frame, the direction
 * in the low four bits and the two buttons in bits 7 and 6, a GAP byte and a
 * count for a run of frames with nothing pressed, and an END byte.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "demo.h"
#include "game.h"

#define DEMO_GAP 0x20
#define DEMO_END 0x30

#define DEMO_FIRE_BIT    0x80
#define DEMO_JETPACK_BIT 0x40

/* Directions, as the original's input reader (0x61af) numbers them. */
#define DEMO_UP         0
#define DEMO_UP_RIGHT   1
#define DEMO_RIGHT      2
#define DEMO_DOWN_RIGHT 3
#define DEMO_DOWN       4
#define DEMO_DOWN_LEFT  5
#define DEMO_LEFT       6
#define DEMO_UP_LEFT    7
#define DEMO_NONE       8


int demo_open(demo_t *demo, const uint8_t *data, size_t size) {
    if (demo == NULL || data == NULL || size < 2 || data[0] >= TOTAL_LEVELS) {
        return -1;
    }

    memset(demo, 0, sizeof(*demo));
    demo->data = (uint8_t *)malloc(size);
    if (demo->data == NULL) {
        return -1;
    }
    memcpy(demo->data, data, size);
    demo->size = size;
    demo->pos = 1;
    demo->level = data[0] + 1;
    demo->fire_timer = DEMO_BUTTON_REST;
    demo->jetpack_timer = DEMO_BUTTON_REST;
    return 0;
}

int demo_load(demo_t *demo, int number) {
    char path[64];

    snprintf(path, sizeof(path), "res/demos/demo%d.dav", number);
    return demo_load_file(demo, path);
}

int demo_load_file(demo_t *demo, const char *path) {
    size_t size = 0;
    uint8_t *data;
    int rc;

    data = (uint8_t *)SDL_LoadFile(path, &size);
    if (data == NULL) {
        printf("Could not read the demo '%s'. Error: (%s) \n", path, SDL_GetError());
        return -1;
    }
    rc = demo_open(demo, data, size);
    SDL_free(data);
    if (rc != 0) {
        printf("'%s' is not a demo. \n", path);
    }
    return rc;
}

void demo_close(demo_t *demo) {
    if (demo == NULL) {
        return;
    }
    free(demo->data);
    memset(demo, 0, sizeof(*demo));
}

/*
 * One of the original's two button counters (0x4948): held, it counts down
 * from its rest; let go before it gets there, it drops to 0; and at 0 the
 * button acts, once, and the count starts over, but only for a living Dave,
 * so a press made while he burns acts when he is back.
 */
int demo_button(int *timer, int held, int dave_alive) {
    if (*timer > 0 && held) {
        (*timer)--;
    }
    if (*timer != DEMO_BUTTON_REST && !held) {
        *timer = 0;
    }
    if (*timer == 0 && dave_alive) {
        *timer = DEMO_BUTTON_REST;
        return 1;
    }
    return 0;
}

int demo_next(demo_t *demo, int dave_alive, demo_input_t *input) {
    int direction = DEMO_NONE;
    int fire = 0;
    int jetpack = 0;

    memset(input, 0, sizeof(*input));
    if (demo == NULL || demo->finished) {
        return 0;
    }

    if (demo->idle > 0) {
        demo->idle--;
    } else if (demo->pos >= demo->size || demo->data[demo->pos] == DEMO_END) {
        demo->finished = 1;
        return 0;
    } else if (demo->data[demo->pos] == DEMO_GAP) {
        /* This frame and the count after it are frames with nothing pressed. */
        demo->idle = (demo->pos + 1 < demo->size) ? demo->data[demo->pos + 1] : 0;
        demo->pos += 2;
    } else {
        uint8_t frame = demo->data[demo->pos++];

        direction = frame & 0x0F;
        fire = (frame & DEMO_FIRE_BIT) != 0;
        jetpack = (frame & DEMO_JETPACK_BIT) != 0;
    }

    switch (direction) {
    case DEMO_UP:         input->up = 1; break;
    case DEMO_UP_RIGHT:   input->up = 1; input->right = 1; break;
    /* The original reads a diagonal down as the side alone (0x4b8c). */
    case DEMO_RIGHT:
    case DEMO_DOWN_RIGHT: input->right = 1; break;
    case DEMO_DOWN:       input->down = 1; break;
    case DEMO_LEFT:
    case DEMO_DOWN_LEFT:  input->left = 1; break;
    case DEMO_UP_LEFT:    input->up = 1; input->left = 1; break;
    default:              break;
    }

    input->fire = demo_button(&demo->fire_timer, fire, dave_alive);
    input->jetpack = demo_button(&demo->jetpack_timer, jetpack, dave_alive);
    return 1;
}

/* The longest gap one GAP byte can hold: its count is n for n + 1 frames. */
#define DEMO_GAP_MAX 256

static int demo_record_byte(demo_recorder_t *recorder, uint8_t byte) {
    if (recorder->size == recorder->capacity) {
        size_t capacity = recorder->capacity * 2;
        uint8_t *data = (uint8_t *)realloc(recorder->data, capacity);

        if (data == NULL) {
            return -1;
        }
        recorder->data = data;
        recorder->capacity = capacity;
    }
    recorder->data[recorder->size++] = byte;
    return 0;
}

/* Writes the frames with nothing pressed held back so far, as the original does. */
static int demo_record_flush_idle(demo_recorder_t *recorder) {
    while (recorder->idle > 0) {
        int run = recorder->idle > DEMO_GAP_MAX ? DEMO_GAP_MAX : recorder->idle;

        if (demo_record_byte(recorder, DEMO_GAP) != 0 ||
                demo_record_byte(recorder, (uint8_t)(run - 1)) != 0) {
            return -1;
        }
        recorder->idle -= run;
    }
    return 0;
}

int demo_record_start(demo_recorder_t *recorder, int level) {
    if (recorder == NULL || level < 1 || level > TOTAL_LEVELS) {
        return -1;
    }
    memset(recorder, 0, sizeof(*recorder));
    recorder->capacity = 1024;
    recorder->data = (uint8_t *)malloc(recorder->capacity);
    if (recorder->data == NULL) {
        return -1;
    }
    recorder->data[recorder->size++] = (uint8_t)(level - 1);
    return 0;
}

int demo_record_frame(demo_recorder_t *recorder, const demo_input_t *held) {
    int direction;
    uint8_t byte;

    if (recorder == NULL || recorder->data == NULL || held == NULL) {
        return -1;
    }

    /* The original's eight directions; up wins over down, as on its keypad. */
    if (held->up) {
        direction = held->left ? DEMO_UP_LEFT : held->right ? DEMO_UP_RIGHT : DEMO_UP;
    } else if (held->down) {
        direction = held->left ? DEMO_DOWN_LEFT : held->right ? DEMO_DOWN_RIGHT : DEMO_DOWN;
    } else {
        direction = held->left ? DEMO_LEFT : held->right ? DEMO_RIGHT : DEMO_NONE;
    }

    if (direction == DEMO_NONE && !held->fire && !held->jetpack) {
        recorder->idle++;
        return 0;
    }
    byte = (uint8_t)direction;
    if (held->fire) {
        byte |= DEMO_FIRE_BIT;
    }
    if (held->jetpack) {
        byte |= DEMO_JETPACK_BIT;
    }
    if (demo_record_flush_idle(recorder) != 0) {
        return -1;
    }
    return demo_record_byte(recorder, byte);
}

int demo_record_finish(demo_recorder_t *recorder) {
    if (recorder == NULL || recorder->data == NULL) {
        return -1;
    }
    if (demo_record_flush_idle(recorder) != 0) {
        return -1;
    }
    return demo_record_byte(recorder, DEMO_END);
}

void demo_record_free(demo_recorder_t *recorder) {
    if (recorder == NULL) {
        return;
    }
    free(recorder->data);
    memset(recorder, 0, sizeof(*recorder));
}

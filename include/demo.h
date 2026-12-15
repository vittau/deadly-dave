#ifndef DEMO_H
#define DEMO_H

#include <stddef.h>
#include <stdint.h>

/*
 * The original's attract mode demos, res/demos/demoN.dav (see
 * scripts/extract-demos.py for the format): the level, then one byte of input
 * per frame of the original's main loop, which is one 14 ms step here.
 */
#define DEMO_COUNT 5

/* What a demo frame presses. */
typedef struct demo_input_struct {
    int left;
    int right;
    int up;         /* jumps and climbs, as the original's up key does */
    int down;
    /*
     * One shots, raised on the step the original would act on its button:
     * when it is let go, or every 30 frames while it is held (0x4948 in
     * UNPACKED_DAVE.EXE), and only while Dave is alive.
     */
    int fire;
    int jetpack;
} demo_input_t;

typedef struct demo_struct {
    uint8_t *data;      /* the file, the level byte first                     */
    size_t size;
    size_t pos;         /* the next byte to read                              */
    int idle;           /* frames left of a gap of nothing pressed            */
    int level;          /* 1 based                                            */
    int finished;       /* the end byte, or the data, has run out             */
    int fire_timer;     /* the original's button counters, DS:0xac and 0xad   */
    int jetpack_timer;
} demo_t;

/*
 * Pure: starts *demo on a copy of data. Returns 0, or -1 when data is not a
 * demo (too short, or a level the game does not have).
 */
int demo_open(demo_t *demo, const uint8_t *data, size_t size);
/* Reads res/demos/demo<number>.dav, number from 1. Returns 0 or -1. */
int demo_load(demo_t *demo, int number);
/* The same from any file, such as the random demos in tests/demos. */
int demo_load_file(demo_t *demo, const char *path);
void demo_close(demo_t *demo);

/*
 * Pure: the input of the next frame. dave_alive is whether Dave can act, as
 * the buttons only fire for a living Dave. Returns 0 once the demo is over,
 * with nothing pressed in *input.
 */
int demo_next(demo_t *demo, int dave_alive, demo_input_t *input);

/*
 * Pure: one of the original's two button counters, shared by the playback and
 * the recorder. *timer starts at DEMO_BUTTON_REST; returns 1 on the frame the
 * button acts: when it is let go, or every 30 frames while it is held, and
 * only while dave_alive.
 */
#define DEMO_BUTTON_REST 30
int demo_button(int *timer, int held, int dave_alive);

/*
 * A demo being recorded, in the original's own format, so it plays back
 * through demo_next() like the ones it shipped. A development build records
 * with -record (see main.c): the input the player holds goes in a frame at a
 * time, and the buttons act through demo_button() while recording too, so the
 * recording does on playback exactly what it did live.
 */
typedef struct demo_recorder_struct {
    uint8_t *data;
    size_t size;
    size_t capacity;
    int idle;           /* frames with nothing pressed not written out yet */
} demo_recorder_t;

/* Starts a recording of a demo on level (1 based). Returns 0 or -1. */
int demo_record_start(demo_recorder_t *recorder, int level);
/* Pure: adds a frame of held input (left, right, up, down, fire, jetpack). */
int demo_record_frame(demo_recorder_t *recorder, const demo_input_t *held);
/* Ends the recording with the END byte; *data and *size then hold the demo. */
int demo_record_finish(demo_recorder_t *recorder);
void demo_record_free(demo_recorder_t *recorder);

#endif

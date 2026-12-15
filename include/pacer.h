#ifndef PACER_H
#define PACER_H

#include <stdint.h>

/*
 * The frame pacer: how many 14 ms logic steps each frame runs, and how long it
 * waits for the display first. See pacer.c for why it is built the way it is.
 */
#define LOGIC_STEP_NS   ((int64_t)14 * 1000000)   /* the 14 ms tick, the game speed */
#define LOGIC_MAX_STEPS 5                         /* catch-up bound, 70 ms of logic */

typedef struct frame_pacer_struct {
    uint64_t frame_begin;   /* when the current frame started                  */
    uint64_t next_frame;    /* earliest moment the next frame may be drawn     */
    uint64_t frame_period;  /* the frame budget: one refresh, less the margin  */
    int64_t  accumulator;   /* nanoseconds owed to the logic clock             */
} frame_pacer_t;

/*
 * Pure: the frame budget for the FPS LIMIT row's fps_limit (config.h's
 * FPS_LIMIT_*), refresh_period_ns being one refresh of the screen the window
 * is on. 0 is no budget at all (UNLIMITED).
 */
uint64_t pacer_budget_ns(int fps_limit, uint64_t refresh_period_ns);

/*
 * Pure: the accounting half of pacer_begin_frame(), for a frame that starts at
 * now with that budget. Moves the next frame's deadline and the logic clock
 * and returns how many steps are due.
 */
int pacer_account(frame_pacer_t *pacer, uint64_t now, uint64_t budget);

void pacer_init(frame_pacer_t *pacer, int fps_limit);
/* Sleeps until the next frame is due and returns the steps it has to run. */
int pacer_begin_frame(frame_pacer_t *pacer, int fps_limit);

#endif

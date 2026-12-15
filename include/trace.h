#ifndef TRACE_H
#define TRACE_H

#include <stddef.h>

/*
 * One step of a game written as a line of text, so that a demo played on
 * this port can be checked step by step against the same demo played by the
 * original (tests/demos/demo<n>.trace, written by scripts/trace-original/).
 * The line is the level, Dave's x, y and state flags (dave->flags, the
 * original's DS:0x6156), his sprite (dave->sprite, DS:0x573e, a VGA tile
 * number), the score, the lives left besides the one being played, and the
 * monsters still in play and the shots in flight, each as x,y, all in level
 * pixels and sorted, since the two games do not number their monsters and
 * shots alike:
 *
 *     3 466 87 30 67 2450 3 m:527,83;767,83 s:502,85
 */
#define TRACE_MAX_POINTS 16
#define TRACE_LINE_MAX 256

typedef struct trace_state_struct {
    int level;
    int x;
    int y;
    int flags;
    int sprite;
    long score;
    int lives;
    int monster_count;
    int monsters[TRACE_MAX_POINTS][2];
    int shot_count;
    int shots[TRACE_MAX_POINTS][2];
} trace_state_t;

/* Writes the line for state into out, without a newline. Returns its length, or -1 if it does not fit. */
int trace_format(const trace_state_t *state, char *out, size_t size);

#endif

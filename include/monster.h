#ifndef MONSTER_H
#define MONSTER_H

#include "tile.h"
#include "plasma.h"

#define MONSTER_STATE_ACTIVE               1
#define MONSTER_STATE_BURNING              2
#define MONSTER_STATE_DEAD                 3

/*
 * A monster on the original's screen, which is 320 pixels wide, fires while it
 * is less than 340 pixels from the left edge, so a little past the right one.
 */
#define MONSTER_FIRE_MARGIN 20
/*
 * The calmness of a monster the original's table does not list; 10 is what
 * most of its monsters have.
 */
#define MONSTER_DEFAULT_CALMNESS 10

/* A monster moves one entry of its path every this many steps. */
#define MONSTER_MOVE_STEPS 5

/* What a monster's step needs to know about the rest of the game. */
typedef struct monster_world_struct {
    int dave_x;       /* Dave's x in the level, which way a plasma goes          */
    int dave_alive;   /* 0 while he burns or is gone: nobody fires at him then  */
    int view_x;       /* level x of the left edge of the original's screen      */
    int view_width;   /* its width, 320                                          */
    tile_t *map;      /* the level, so a shot is not fired into a brick          */
} monster_world_t;

typedef struct monster_struct {
    int state;
    /*
     * The patrol route as x,y pairs, copied from the monster's path table. The
     * longest route is Spidy's 102 ints, so 128 holds every one of them.
     */
    int route[128];
    int route_sz;
    int route_idx;
    int move_timer;
    int anim_count;
    /*
     * The original's frame counter (DS:0x577a): a move draws the frame it
     * holds, then it may move on, so the drawing lags it by a move. It starts
     * at random from 0 to 2 while the first drawing is frame 0 (0x4e73).
     */
    int frame;
    int ticks_in_state;
    /*
     * The size the original gives the level's monsters (DS:0x146 and 0x156):
     * what it collides with and where its plasma starts.
     */
    int width;
    int height;

    /*
     * The original's "calmness", from its monster table: how many of the
     * monster's moves (one every five steps) it spends on the screen with no
     * plasma in flight before it fires again. fire_countdown is what is left of
     * it; see monster_state_active_routine().
     */
    int calmness;
    int fire_countdown;

    int on_fire;
    tile_t *tile;
    plasma_t *plasma;

    void (*tick)(struct monster_struct *monster, const monster_world_t *world);
    int (*is_alive)(struct monster_struct *monster);
} monster_t;

void monster_destroy(monster_t *monster);
monster_t* monster_create(int x, int y, int w, int h);
/* Sets the monster's calmness (see monster_t) and starts its count over. */
void monster_set_calmness(monster_t *monster, int calmness);
/*
 * Puts the monster where the original's table starts it: its position, the
 * offset into its path, its calmness and its size.
 */
void monster_set_original(monster_t *monster, int x, int y, int path, int calmness, int width, int height);
monster_t* monster_create_sun(int x, int y);
monster_t* monster_create_spider(int x, int y);
monster_t* monster_create_swirl(int x, int y);
monster_t* monster_create_bones(int x, int y);
monster_t* monster_create_ufo(int x, int y);
monster_t* monster_create_guard(int x, int y);
monster_t* monster_create_green_disk(int x, int y);
monster_t* monster_create_silver_disk(int x, int y);

#endif

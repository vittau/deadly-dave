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

/* What a monster's step needs to know about the rest of the game. */
typedef struct monster_world_struct {
    int dave_x;       /* Dave's x in the level, which way a plasma goes          */
    int dave_alive;   /* 0 while he burns or is gone: nobody fires at him then  */
    int view_x;       /* level x of the left edge of the screen                 */
    int view_width;   /* how many pixels of the level are on the screen         */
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
    int cooldown;
    int ticks_in_state;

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
monster_t* monster_create_sun(int x, int y);
monster_t* monster_create_spider(int x, int y);
monster_t* monster_create_swirl(int x, int y);
monster_t* monster_create_bones(int x, int y);
monster_t* monster_create_ufo(int x, int y);
monster_t* monster_create_guard(int x, int y);
monster_t* monster_create_green_disk(int x, int y);
monster_t* monster_create_silver_disk(int x, int y);

#endif

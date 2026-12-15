#ifndef DAVE_H
#define DAVE_H

#include "tile.h"
#include "soundfx.h"

#define DAVE_CLIMBING_STATE_READY 0

/* The original's state flags (DS:0x6156): one movement state, alive, dying. */
#define DAVE_FL_JETPACK 0x01
#define DAVE_FL_CLIMB   0x02
#define DAVE_FL_GROUND  0x04
#define DAVE_FL_FALL    0x08
#define DAVE_FL_JUMP    0x10
#define DAVE_FL_ALIVE   0x20
#define DAVE_FL_DYING   0x40

/* The latched direction: 0 up, 1 up-right, 2 right, 4 down, 6 left, 7 up-left, 8 none. */
#define DAVE_DIR_NONE 8

/* A full jetpack is 60 bars, one burnt every 15 steps in the air (0x1580). */
#define DAVE_JETPACK_BAR_STEPS 15
#define DAVE_JETPACK_FULL (60 * DAVE_JETPACK_BAR_STEPS)

#define DAVE_STATE_STANDING    0
#define DAVE_STATE_WALKING     1
#define DAVE_STATE_JUMPING     2
#define DAVE_STATE_CLIMBING    3
#define DAVE_STATE_FREEFALLING 4
#define DAVE_STATE_JETPACKING  5
#define DAVE_STATE_BURNING     6
#define DAVE_STATE_DEAD        7

/*
 * Facing is a bit strange because original code has a few nuances. One of them being a front
 * posture (dave looking at the player), but when jumping dave has a direction.
 *
 * FRONT - Dave looks to player, has no inclination, this changes on first <- or -> keystroke
 * FRONTR - Dave looks to player, has inclination to the right
 * FRONTL - Dave looks to player, has inclination to the left
 * LEFT - Dave looks left
 * RIGHT - Dave looks right
 */
#define DAVE_DIRECTION_FRONT   0
#define DAVE_DIRECTION_FRONTR  1
#define DAVE_DIRECTION_FRONTL  2
#define DAVE_DIRECTION_LEFT    3
#define DAVE_DIRECTION_RIGHT   4

typedef struct dave_struct {
    tile_t *tile;

    soundfx_t *sfx;
    int state;
    int face_direction;
    int has_trophy;
    int has_gun;
    int jetpack_bars;
    int on_fire;
    /* Where his explosion is drawn: it sinks while he stays where he died. */
    int explosion_y;
    int on_tree;
    int ticks_in_state;
    int mute;
    /* Set by the game each step in GOD MODE: water and floor fire block him like bricks. */
    int solid_hazards;

    /* The original's movement state, see dave.c. */
    int flags;
    int dir;
    int dir_no_jump;
    int last_dir;
    int act_count;
    int jump_index;
    int face;
    int jet_face;
    int anim_count;
    int anim_frame;
    /*
     * The sprite he is drawn with, the original's own variable (DS:0x573e),
     * set where it sets it and kept otherwise: so a fall keeps the jump's or
     * the walk's pose, as the original's does.
     */
    int sprite;
    int fuel_countdown;
    int walked;
    int has_turned;
    /* The original's screen, in columns: what the monsters and shots go by. */
    int scroll;

    /* What the drawing reads, kept in step with the flags. */
    int step_count;
    int climb_state;
    int default_x;
    int default_y;

    void (*tick)(struct dave_struct *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT],
        int left, int right, int up, int climb_up, int down, int jetpack);
    int (*is_dead)(struct dave_struct *dave);
} dave_t;

/*
 * Puts Dave at (x, y) as a level or a life starts, standing or falling, with
 * the original's screen at column scroll.
 */
void dave_spawn(dave_t *dave, int x, int y, int falling, int scroll);
/* Steps from Dave blowing up to the next life (0x16e1). */
#define DAVE_DEATH_STEPS 300
/*
 * Blows Dave up, leaving his state flags as the original does: 0 after fire or
 * water, flags & 0xc0 when a monster touched him, DAVE_FL_DYING alone when a
 * plasma hit him.
 */
void dave_burn(dave_t *dave, int flags);
/* A picked up jetpack: full, its bar countdown restarted. */
void dave_add_jetpack(dave_t *dave);
void dave_destroy(dave_t *dave);
dave_t* dave_create(soundfx_t *sfx, int x, int y);

#endif

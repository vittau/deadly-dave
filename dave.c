#include <stdio.h>
#include <stdlib.h>

#include "dave.h"

/*
 * Dave's movement is the original's own routine (at 0x1b16 in
 * UNPACKED_DAVE.EXE), carried over branch for branch so that a recorded demo
 * plays the same on this port: every probe point, every pixel step and the
 * order of the checks are the original's. See "Dave's movement" in AGENTS.md.
 *
 * The original keeps the direction the player last pressed in a latch
 * (DS:0x57e2) and Dave only acts on some steps: on the ground every third,
 * jumping or on a tree every second, falling or flying every step. An act
 * consumes the latch (sets it back to DAVE_DIR_NONE) when it uses it.
 */

/* What the latched direction becomes for each of the eight inputs (0x4b8c):
 * a diagonal down is the side alone. */
static const int dave_dir_from_input[8] = { 0, 1, 2, 2, 4, 6, 6, 7 };

/* The jump's vertical steps (DS:0xba), one per act; DAVE_JUMP_END ends it. */
#define DAVE_JUMP_END 0x80
static const int dave_jump_dy[] = {
    0, -3, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2,
    -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0,
    1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3,
    DAVE_JUMP_END
};
#define DAVE_JUMP_STEPS ((int)(sizeof(dave_jump_dy) / sizeof(dave_jump_dy[0])))

/* The original's tile types (its table at DS:0x2cc). */
#define DAVE_TYPE_EMPTY  0
#define DAVE_TYPE_SOLID  1
#define DAVE_TYPE_DEADLY 2

/*
 * The cell under Dave's (x + dx, y + dy), as the original's 0x2a70 finds it:
 * tile_at(), except that nothing above the playfield or below its last row
 * counts.
 */
static tile_t *dave_cell(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT], int dx, int dy) {
    if (dave->tile->y + dy < TILE_SIZE) {
        return NULL;
    }
    return tile_at(map, dave->tile->x + dx, dave->tile->y + dy, dave->scroll);
}

/*
 * The original's type of that cell. In GOD MODE (solid_hazards) water, and
 * fire and vines on the bottom row, are bricks, so a Dave who cannot burn does
 * not sink through the floor and loop back in at the top; fire and vines
 * higher up are passable.
 */
static int dave_type(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT], int dx, int dy) {
    tile_t *tile = dave_cell(dave, map, dx, dy);

    if (tile == NULL || tile->sprites[0] == 0) {
        return DAVE_TYPE_EMPTY;
    }
    if (tile->mod == BRICK) {
        return DAVE_TYPE_SOLID;
    }
    if (tile->mod != FIRE) {
        return DAVE_TYPE_EMPTY;
    }
    if (!dave->solid_hazards) {
        return DAVE_TYPE_DEADLY;
    }
    /* A burning tile keeps its first phase in sprites[0]; tile_tick() moves sprite_idx. */
    if (tile->sprites[0] == SPRITE_IDX_WATER1 || tile->y == (TILEMAP_HEIGHT - 1) * TILE_SIZE) {
        return DAVE_TYPE_SOLID;
    }
    return DAVE_TYPE_EMPTY;
}

/* Whether that cell is a tree Dave can climb (the original's table at DS:0x262). */
static int dave_climbable(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT], int dx, int dy) {
    tile_t *tile = dave_cell(dave, map, dx, dy);

    return tile != NULL && tile->sprites[0] != 0 && tile->mod == CLIMB;
}

static void dave_play(dave_t *dave, int tune) {
    if (dave->mute == 0) {
        dave->sfx->play(dave->sfx, tune);
    }
}

static void dave_stop_sound(dave_t *dave) {
    if (dave->mute == 0) {
        dave->sfx->stop(dave->sfx);
    }
}

/* Uses the latched direction up: the original's "LASTDIR = DIR; DIR = 8". */
static void dave_consume(dave_t *dave) {
    dave->last_dir = dave->dir;
    dave->dir = DAVE_DIR_NONE;
}

/*
 * The original's screen follows Dave a column block at a time (0x44b0), right
 * after every step he takes sideways: past x 280 on its 320 pixel screen it
 * moves 15 columns right, up to column 80, and under x 32 15 columns back,
 * down to column 0. The port draws its own camera, but the monsters and the
 * shots go by this one, so they behave the same on any window.
 */
#define DAVE_SCROLL_STEP 15
#define DAVE_SCROLL_MAX 80
static void dave_check_scroll(dave_t *dave) {
    int screen_x = dave->tile->x - dave->scroll * TILE_SIZE;

    if (screen_x > 280 && dave->scroll < DAVE_SCROLL_MAX) {
        dave->scroll += DAVE_SCROLL_STEP;
        if (dave->scroll > DAVE_SCROLL_MAX) {
            dave->scroll = DAVE_SCROLL_MAX;
        }
    } else if (screen_x < 32 && dave->scroll > 0) {
        dave->scroll -= DAVE_SCROLL_STEP;
        if (dave->scroll < 0) {
            dave->scroll = 0;
        }
    }
}

/* Something deadly was touched: the original marks Dave dying and goes on with the act. */
static void dave_die(dave_t *dave) {
    dave_stop_sound(dave);
    dave_play(dave, TUNE_OUCH);
    dave->flags = (dave->flags & 0xe0) | DAVE_FL_DYING;
}

/* The walking and climbing animation advances every second step (0x2a1f). */
static void dave_animate(dave_t *dave, int period) {
    if (--dave->anim_count == 0) {
        dave->anim_count = period;
        dave->anim_frame = (dave->anim_frame + 1) & 3;
    }
}

static void dave_jump_start(dave_t *dave) {
    dave->jump_index = 0;
    dave_play(dave, TUNE_JUMPING);
}

/* On the ground (0x1b96, 0x1cf8, 0x1e61 and 0x1eaf). */
static void dave_act_ground(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int dir = dave->dir;

    /* A pad's up only climbs: without a tree to climb its diagonals are the sides alone. */
    if (dave->dir_no_jump && (dir == 1 || dir == 7)) {
        dir = (dir == 1) ? 2 : 6;
    }

    switch (dir) {
    case 0:
        if (dave_climbable(dave, map, 6, -2)) {
            dave->flags = (dave->flags & ~DAVE_FL_GROUND) | DAVE_FL_CLIMB;
            dave_consume(dave);
            return;
        }
        if (dave->dir_no_jump) {
            dave_consume(dave);
            return;
        }
        /* fall through: up with nothing to climb is a jump */
    case 1:
    case 7:
        dave_jump_start(dave);
        dave->flags = (dave->flags & ~DAVE_FL_GROUND) | DAVE_FL_JUMP;
        if (dave->dir != 0) {
            dave->face = (dave->dir == 7) ? 0 : 1;
        }
        dave_consume(dave);
        return;

    case 6:
        if (dave->last_dir == 2 && dave_type(dave, map, -2, 0) == DAVE_TYPE_EMPTY) {
            dave->tile->x -= 2;
            dave->last_dir = dave->dir;
        }
        dave->face = 0;
        if (dave_type(dave, map, -2, 0) == DAVE_TYPE_SOLID) {
            dave_consume(dave);
            return;
        }
        if (dave_type(dave, map, 0, 0) == DAVE_TYPE_DEADLY) {
            dave_consume(dave);
            dave_die(dave);
            return;
        }
        if (dave_type(dave, map, 2, 16) == DAVE_TYPE_EMPTY &&
                dave_type(dave, map, 8, 16) == DAVE_TYPE_EMPTY) {
            dave_play(dave, TUNE_FALLING);
            dave->flags = (dave->flags & ~DAVE_FL_GROUND) | DAVE_FL_FALL;
            dave->tile->y = (dave->tile->y + 1) & 0xff;
            dave->tile->x -= 1;
        }
        if (dave_type(dave, map, 2, 16) == DAVE_TYPE_DEADLY) {
            dave_consume(dave);
            dave_die(dave);
            return;
        }
        dave_animate(dave, 2);
        dave->tile->x -= 2;
        dave_check_scroll(dave);
        dave->walked = 1;
        if (!(dave->flags & DAVE_FL_FALL)) {
            dave_play(dave, TUNE_WALKING);
        }
        /* The original does not keep the left as the last direction here. */
        dave->dir = DAVE_DIR_NONE;
        return;

    case 2:
        if (dave->last_dir == 6 && dave_type(dave, map, 13, 0) == DAVE_TYPE_EMPTY) {
            dave->tile->x += 2;
            dave->last_dir = dave->dir;
        }
        dave->face = 1;
        if (dave_type(dave, map, 15, 0) == DAVE_TYPE_SOLID) {
            dave_consume(dave);
            return;
        }
        if (dave_type(dave, map, 13, 0) == DAVE_TYPE_DEADLY) {
            dave_consume(dave);
            dave_die(dave);
            return;
        }
        if (dave_type(dave, map, 5, 16) == DAVE_TYPE_EMPTY &&
                dave_type(dave, map, 11, 16) == DAVE_TYPE_EMPTY) {
            dave_play(dave, TUNE_FALLING);
            dave->flags = (dave->flags & ~DAVE_FL_GROUND) | DAVE_FL_FALL;
            dave->tile->y = (dave->tile->y + 1) & 0xff;
            dave->tile->x += 1;
        }
        if (dave_type(dave, map, 9, 16) == DAVE_TYPE_DEADLY) {
            dave_consume(dave);
            dave_die(dave);
            return;
        }
        dave_animate(dave, 2);
        dave->tile->x += 2;
        dave_check_scroll(dave);
        dave->walked = 1;
        if (!(dave->flags & DAVE_FL_FALL)) {
            dave_play(dave, TUNE_WALKING);
        }
        dave_consume(dave);
        return;

    default:
        /* Down, and nothing: the latch is left as it is. */
        return;
    }
}

/* Falling (0x1f9d to 0x2199). */
static void dave_act_fall(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int below;

    switch (dave->dir) {
    case 0:
    case 4:
        dave_consume(dave);
        break;
    case 1:
    case 2:
    case 3:
        /* A side that moves him is not consumed: he keeps drifting while it stays latched. */
        if (dave_type(dave, map, 13, 6) != DAVE_TYPE_SOLID &&
                dave_type(dave, map, 15, 15) != DAVE_TYPE_SOLID) {
            dave->tile->x += 1;
            dave_check_scroll(dave);
        } else {
            dave_consume(dave);
        }
        dave->face = 1;
        break;
    case 5:
    case 6:
    case 7:
        if (dave_type(dave, map, -2, 6) != DAVE_TYPE_SOLID &&
                dave_type(dave, map, -4, 15) != DAVE_TYPE_SOLID) {
            dave->tile->x -= 1;
            dave_check_scroll(dave);
        } else {
            dave_consume(dave);
        }
        dave->face = 0;
        break;
    default:
        break;
    }

    below = dave_type(dave, map, 5, 17) | dave_type(dave, map, 8, 17);
    if (below == DAVE_TYPE_EMPTY) {
        dave->tile->y = (dave->tile->y + 1) & 0xff;
    } else if (below == DAVE_TYPE_SOLID) {
        dave->flags = (dave->flags & ~DAVE_FL_FALL) | DAVE_FL_GROUND;
        dave->tile->y = (dave->tile->y + 1) & 0xf0;
        dave_stop_sound(dave);
    } else if (below == DAVE_TYPE_DEADLY) {
        dave->dir = DAVE_DIR_NONE;
        dave_die(dave);
    }
}

/* Jumping (0x21ca to 0x24c8). */
static void dave_act_jump(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int dy;
    int hit;

    if (dave->dir == 6 || dave->dir == 7) {
        dave_consume(dave);
        dave->face = 0;
        if (dave_climbable(dave, map, -2, -2)) {
            dave->flags = (dave->flags & ~DAVE_FL_JUMP) | DAVE_FL_CLIMB;
        } else if ((dave_type(dave, map, -4, 2) | dave_type(dave, map, 0, 15)) != DAVE_TYPE_SOLID) {
            if ((dave_type(dave, map, -2, 2) | dave_type(dave, map, 2, 13)) == DAVE_TYPE_DEADLY) {
                dave_die(dave);
            }
            dave->tile->x -= 2;
            dave_check_scroll(dave);
        }
    } else if (dave->dir == 1 || dave->dir == 2) {
        dave_consume(dave);
        dave->face = 1;
        if (dave_climbable(dave, map, 13, -2)) {
            dave->flags = (dave->flags & ~DAVE_FL_JUMP) | DAVE_FL_CLIMB;
        } else if ((dave_type(dave, map, 15, 2) | dave_type(dave, map, 13, 15)) != DAVE_TYPE_SOLID) {
            if ((dave_type(dave, map, 13, 2) | dave_type(dave, map, 13, 13)) == DAVE_TYPE_DEADLY) {
                dave_die(dave);
            }
            dave->tile->x += 2;
            dave_check_scroll(dave);
        }
    }

    dy = (dave->jump_index < DAVE_JUMP_STEPS) ? dave_jump_dy[dave->jump_index] : DAVE_JUMP_END;
    if (dy == DAVE_JUMP_END) {
        dy = 0;
        dave->flags = (dave->flags & ~DAVE_FL_JUMP) | DAVE_FL_FALL;
    }
    if (dy > 0) {
        hit = dave_type(dave, map, 4, dy + 15) | dave_type(dave, map, 11, dy + 15);
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
        }
        if (hit == DAVE_TYPE_SOLID) {
            dave_stop_sound(dave);
            dave->flags = (dave->flags & ~DAVE_FL_JUMP) | DAVE_FL_GROUND;
            dave->tile->y = (dave->tile->y + dy) & 0xf0;
            dy = 0;
            dave_consume(dave);
        }
    }
    if (dy < 0) {
        hit = dave_type(dave, map, 4, dy + 1) | dave_type(dave, map, 9, dy + 1);
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
        }
        if (hit == DAVE_TYPE_SOLID) {
            dave->flags = (dave->flags & ~DAVE_FL_JUMP) | DAVE_FL_FALL;
            dy = 0;
            dave->tile->y = (dave->tile->y - 1) & 0xff;
        }
    }
    dave->tile->y = (dave->tile->y + dy) & 0xff;
    dave->jump_index++;
}

/* On a tree (0x24f4 to 0x26db). */
static void dave_act_climb(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int dir = dave->dir;

    /* A pad's up never jumps off: its diagonals are the sides alone. */
    if (dave->dir_no_jump && (dir == 1 || dir == 7)) {
        dir = (dir == 1) ? 2 : 6;
    }

    switch (dir) {
    case 1:
    case 7:
        dave_jump_start(dave);
        dave->flags = (dave->flags & ~DAVE_FL_CLIMB) | DAVE_FL_JUMP;
        dave_consume(dave);
        dave->tile->x += (dir == 1) ? 2 : -2;
        dave->tile->y -= 2;
        dave_check_scroll(dave);
        dave->face = (dir == 1) ? 1 : 0;
        return;
    case 0:
        if (dave_climbable(dave, map, 6, -2)) {
            dave_consume(dave);
            dave->tile->y -= 2;
            dave_play(dave, TUNE_CLIMBING);
            dave_animate(dave, 2);
        } else if (dave->dir_no_jump) {
            dave_consume(dave);
        } else {
            dave_jump_start(dave);
            dave->flags = (dave->flags & ~DAVE_FL_CLIMB) | DAVE_FL_JUMP;
            dave_consume(dave);
            dave->tile->y -= 2;
        }
        return;
    case 4:
        if (dave_climbable(dave, map, 6, 16)) {
            dave_consume(dave);
            dave->tile->y += 2;
            dave_play(dave, TUNE_CLIMBING);
            dave_animate(dave, 2);
        } else {
            dave->flags = (dave->flags & ~DAVE_FL_CLIMB) | DAVE_FL_FALL;
        }
        return;
    case 6:
        if (dave_climbable(dave, map, 0, 8)) {
            dave_consume(dave);
            dave->tile->x -= 2;
            dave_check_scroll(dave);
            dave_play(dave, TUNE_CLIMBING);
            dave_animate(dave, 2);
        } else {
            dave->flags = (dave->flags & ~DAVE_FL_CLIMB) | DAVE_FL_FALL;
        }
        dave->face = 0;
        return;
    case 2:
        if (dave_climbable(dave, map, 13, 8)) {
            dave_consume(dave);
            dave->tile->x += 2;
            dave_check_scroll(dave);
            dave_play(dave, TUNE_CLIMBING);
            dave_animate(dave, 2);
        } else {
            dave->flags = (dave->flags & ~DAVE_FL_CLIMB) | DAVE_FL_FALL;
        }
        dave->face = 1;
        return;
    default:
        return;
    }
}

/* Flying the jetpack (0x270c to 0x297a). */
static void dave_act_jetpack(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int hit;

    if (dave->mute == 0 && dave->sfx->tune_idx == 0) {
        dave->sfx->play(dave->sfx, TUNE_FLYING);
    }

    switch (dave->dir) {
    case 0:
    case 1:
    case 7:
        dave_consume(dave);
        hit = dave_type(dave, map, 2, 0) | dave_type(dave, map, 11, 0);
        if (hit & DAVE_TYPE_SOLID) {
            break;
        }
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
        } else if (dave->tile->y > 0) {
            dave->tile->y--;
        }
        break;
    case 4:
        dave_consume(dave);
        hit = dave_type(dave, map, 2, 16) | dave_type(dave, map, 11, 16);
        if (hit & DAVE_TYPE_SOLID) {
            break;
        }
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
        } else if (dave->tile->y < 0xaa) {
            dave->tile->y++;
        } else {
            dave->flags = (dave->flags & ~DAVE_FL_JETPACK) | DAVE_FL_FALL;
        }
        break;
    case 6:
        dave_consume(dave);
        dave->face = 0;
        hit = dave_type(dave, map, -2, 4) | dave_type(dave, map, -2, 12);
        if (hit == DAVE_TYPE_SOLID) {
            break;
        }
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
            break;
        }
        dave->tile->x--;
        dave_check_scroll(dave);
        dave->jet_face = 0;
        break;
    case 2:
        dave_consume(dave);
        dave->face = 1;
        hit = dave_type(dave, map, 13, 4) | dave_type(dave, map, 13, 12);
        if (hit == DAVE_TYPE_SOLID) {
            break;
        }
        if (hit == DAVE_TYPE_DEADLY) {
            dave_die(dave);
            break;
        }
        dave->tile->x++;
        dave_check_scroll(dave);
        dave->jet_face = 1;
        break;
    default:
        break;
    }
    dave_animate(dave, 4);
}

/*
 * One pass of the original's Dave routine: the act counter decides whether
 * this step acts at all, then the state the flags hold acts.
 */
static void dave_act(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT]) {
    int flags;

    if (!(dave->flags & DAVE_FL_ALIVE)) {
        return;
    }
    dave->act_count--;
    flags = dave->flags;
    if (dave->act_count > 0 && (flags & DAVE_FL_GROUND)) {
        return;
    }
    if (dave->act_count > 3 && (flags & DAVE_FL_FALL)) {
        return;
    }
    if (dave->act_count > 1 && (flags & (DAVE_FL_JUMP | DAVE_FL_CLIMB))) {
        return;
    }
    dave->act_count = 3;

    if (flags & DAVE_FL_GROUND) {
        dave_act_ground(dave, map);
    } else if (flags & DAVE_FL_FALL) {
        dave_act_fall(dave, map);
    } else if (flags & DAVE_FL_JUMP) {
        dave_act_jump(dave, map);
    } else if (flags & DAVE_FL_CLIMB) {
        dave_act_climb(dave, map);
    } else if (flags & DAVE_FL_JETPACK) {
        dave_act_jetpack(dave, map);
    }
}

/* The jetpack button (the end of 0x4827), read before Dave acts. */
static void dave_toggle_jetpack(dave_t *dave) {
    if (!(dave->flags & DAVE_FL_JETPACK)) {
        if (dave->jetpack_bars <= 0) {
            return;
        }
        dave_play(dave, TUNE_TOJETPACK);
        dave->flags = (dave->flags & 0xe0) | DAVE_FL_JETPACK;
        dave->jet_face = !(dave->dir == 5 || dave->dir == 6 || dave->dir == 7);
    } else {
        dave->flags = (dave->flags & ~DAVE_FL_JETPACK) | DAVE_FL_FALL;
        dave_play(dave, TUNE_FALLING);
        dave_consume(dave);
    }
}

/* The fuel (0x1580): a bar every DAVE_JETPACK_BAR_STEPS steps in the air. */
static void dave_burn_fuel(dave_t *dave) {
    if (!(dave->flags & DAVE_FL_JETPACK)) {
        return;
    }
    if (--dave->fuel_countdown != 0) {
        return;
    }
    dave->fuel_countdown = DAVE_JETPACK_BAR_STEPS;
    dave->jetpack_bars -= DAVE_JETPACK_BAR_STEPS;
    if (dave->jetpack_bars > 0) {
        return;
    }
    dave->jetpack_bars = 0;
    dave->flags = (dave->flags & 0xe0) | DAVE_FL_FALL;
    dave_play(dave, TUNE_FALLING);
    dave_consume(dave);
}

/* What the port draws, from the original's flags. */
static void dave_sync_state(dave_t *dave) {
    int flags = dave->flags;
    int previous = dave->state;

    if (flags & DAVE_FL_GROUND) {
        dave->state = dave->walked ? DAVE_STATE_WALKING : DAVE_STATE_STANDING;
    } else if (flags & DAVE_FL_FALL) {
        dave->state = DAVE_STATE_FREEFALLING;
    } else if (flags & DAVE_FL_JUMP) {
        dave->state = DAVE_STATE_JUMPING;
    } else if (flags & DAVE_FL_CLIMB) {
        dave->state = DAVE_STATE_CLIMBING;
        dave->climb_state = DAVE_CLIMBING_STATE_READY;
    } else if (flags & DAVE_FL_JETPACK) {
        dave->state = DAVE_STATE_JETPACKING;
    }
    if (dave->state != previous) {
        dave->ticks_in_state = 0;
    } else {
        dave->ticks_in_state++;
    }
    dave->step_count = dave->anim_frame * 2;

    /* Until his first move he faces the player, as the original's spawn sprite does. */
    if (dave->state == DAVE_STATE_JETPACKING) {
        dave->face_direction = dave->jet_face ? DAVE_DIRECTION_RIGHT : DAVE_DIRECTION_LEFT;
    } else if (dave->has_turned) {
        dave->face_direction = dave->face ? DAVE_DIRECTION_RIGHT : DAVE_DIRECTION_LEFT;
    } else {
        dave->face_direction = dave->face ? DAVE_DIRECTION_FRONTR : DAVE_DIRECTION_FRONTL;
    }
}

void dave_burn(dave_t *dave, int flags) {
    dave->on_fire = 1;
    dave->flags = flags;
    dave->state = DAVE_STATE_BURNING;
    dave->ticks_in_state = 0;
}

/*
 * The original's death (0x13a5): the life is over DAVE_DEATH_STEPS steps
 * after he blew up, counting the step he did.
 */
static void dave_state_burning_routine(dave_t *dave) {
    dave->ticks_in_state++;
    if (dave->ticks_in_state >= DAVE_DEATH_STEPS - 1) {
        dave->state = DAVE_STATE_DEAD;
    }
}

static void dave_tick(dave_t *dave, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT],
        int key_left, int key_right, int key_up, int key_climb_up, int key_down, int key_jetpack) {
    int up = key_up || key_climb_up;
    int input;

    if (dave->state == DAVE_STATE_DEAD) {
        dave->ticks_in_state++;
        return;
    }
    if (dave->state == DAVE_STATE_BURNING) {
        dave_state_burning_routine(dave);
        return;
    }
    /*
     * Fire or water marks him dying in his own act; he blows up on the next
     * step, as the original's routine does (0x29a0).
     */
    if (dave->on_fire || (dave->flags & DAVE_FL_DYING)) {
        /* The original's routine clears the flags as he blows up (0x29a8). */
        dave_burn(dave, 0);
        return;
    }

    /* The original's eight directions, up winning over down (0x61af). */
    if (up) {
        input = key_left ? 7 : key_right ? 1 : 0;
    } else if (key_down) {
        input = key_left ? 5 : key_right ? 3 : 4;
    } else {
        input = key_left ? 6 : key_right ? 2 : DAVE_DIR_NONE;
    }
    if (input != DAVE_DIR_NONE) {
        dave->dir = dave_dir_from_input[input];
        /* A pad's up (climb_up) climbs and flies, it never jumps. */
        dave->dir_no_jump = up && !key_up;
    }
    if (key_jetpack && (dave->flags & DAVE_FL_ALIVE)) {
        dave_toggle_jetpack(dave);
    }

    dave->walked = 0;
    dave_act(dave, map);
    dave_burn_fuel(dave);
    /* He stops facing the player once he has walked or left the ground. */
    if (dave->walked || !(dave->flags & DAVE_FL_GROUND)) {
        dave->has_turned = 1;
    }

    dave_sync_state(dave);
    dave->on_tree = 0;
}

static int dave_is_dead(dave_t *dave) {
    if (dave->state == DAVE_STATE_DEAD) {
        return 1;
    }
    return 0;
}

void dave_spawn(dave_t *dave, int x, int y, int falling, int scroll) {
    dave->tile->x = x;
    dave->tile->y = y;
    dave->scroll = scroll;
    dave->flags = DAVE_FL_ALIVE | (falling ? DAVE_FL_FALL : DAVE_FL_GROUND);
    dave->dir = DAVE_DIR_NONE;
    dave->dir_no_jump = 0;
    dave->act_count = 3;
    dave->anim_count = 2;
    dave->anim_frame = 0;
    dave->face = 1;
    dave->has_turned = 0;
    dave->walked = 0;
    dave->on_fire = 0;
    dave->ticks_in_state = 0;
    dave->state = falling ? DAVE_STATE_FREEFALLING : DAVE_STATE_STANDING;
    dave->face_direction = DAVE_DIRECTION_FRONTR;
}

void dave_add_jetpack(dave_t *dave) {
    dave->jetpack_bars = DAVE_JETPACK_FULL;
    dave->fuel_countdown = DAVE_JETPACK_BAR_STEPS;
}

/*
 * In this function we need to return the sprite (tile index) which need to be drawn for dave,
 * this would depend on state (jumping, walking, falling etc..) and the animation cycle in each state.
 * And for some states we consider the direction in which dave is standing/walking.
 */
static int dave_get_sprite(tile_t *tile) {
    int sprite = 0;
    int walk_mod;

    dave_t *dave = (dave_t *)tile->context;
    walk_mod = dave->step_count % 8;

    if (dave->state == DAVE_STATE_FREEFALLING) {
        if (dave->face_direction == DAVE_DIRECTION_LEFT) {
            sprite = SPRITE_IDX_DAVE_LEFT_HANDSFREE;
        } else if (dave->face_direction == DAVE_DIRECTION_RIGHT) {
            sprite = SPRITE_IDX_DAVE_RIGHT_HANDSFREE;
        } else {
            sprite = SPRITE_IDX_DAVE_FRONT;
        }
    } else if (dave->state == DAVE_STATE_JUMPING) {
        if (dave->face_direction == DAVE_DIRECTION_LEFT ||
            dave->face_direction == DAVE_DIRECTION_FRONTL) {
            sprite = SPRITE_IDX_DAVE_JUMP_LEFT;
        } else {
            sprite = SPRITE_IDX_DAVE_JUMP_RIGHT;
        }
    } else if (dave->state == DAVE_STATE_WALKING || dave->state == DAVE_STATE_STANDING) {
        if (dave->face_direction == DAVE_DIRECTION_RIGHT) {
            if (walk_mod == 0 || walk_mod == 1 || walk_mod == 4 || walk_mod == 5) {
                sprite = SPRITE_IDX_DAVE_RIGHT_STAND;
            } else if (walk_mod == 2 || walk_mod == 3) {
                sprite = SPRITE_IDX_DAVE_RIGHT_HANDSFREE;
            } else {
                sprite = SPRITE_IDX_DAVE_RIGHT_SERIOUS;
            }
        } else if (dave->face_direction == DAVE_DIRECTION_LEFT) {
            if (walk_mod == 0 || walk_mod == 1 || walk_mod == 4 || walk_mod == 5) {
                sprite = SPRITE_IDX_DAVE_LEFT_STAND;
            } else if (walk_mod == 2 || walk_mod == 3) {
                sprite = SPRITE_IDX_DAVE_LEFT_HANDSFREE;
            } else {
                sprite = SPRITE_IDX_DAVE_LEFT_SERIOUS;
            }
        } else {
            sprite = SPRITE_IDX_DAVE_FRONT;
        }
    } else if (dave->state == DAVE_STATE_BURNING) {
        /* The original's explosion (0x16f6): a frame every 13 steps, for 110 steps. */
        static const int explosion[4] = {
            SPRITE_IDX_EXPLOSION1, SPRITE_IDX_EXPLOSION2, SPRITE_IDX_EXPLOSION3, SPRITE_IDX_EXPLOSION4
        };

        sprite = (dave->ticks_in_state >= 110) ? 0 : explosion[(dave->ticks_in_state / 13) % 4];
    } else if (dave->state == DAVE_STATE_JETPACKING) {
        int phase = dave->anim_frame % 3;

        if (dave->face_direction == DAVE_DIRECTION_LEFT) {
            sprite = (phase == 0) ? SPRITE_IDX_DAVE_JETPACK_LEFT1 :
                (phase == 1) ? SPRITE_IDX_DAVE_JETPACK_LEFT2 : SPRITE_IDX_DAVE_JETPACK_LEFT3;
        } else {
            sprite = (phase == 0) ? SPRITE_IDX_DAVE_JETPACK_RIGHT1 :
                (phase == 1) ? SPRITE_IDX_DAVE_JETPACK_RIGHT2 : SPRITE_IDX_DAVE_JETPACK_RIGHT3;
        }
    } else if (dave->state == DAVE_STATE_CLIMBING) {
        if (walk_mod == 0 || walk_mod == 1) {
            sprite = SPRITE_IDX_DAVE_CLIMB_HANDS_UP;
        } else if (walk_mod == 4 || walk_mod == 5) {
            sprite = SPRITE_IDX_DAVE_CLIMB_HAND_LEFT;
        } else {
            sprite = SPRITE_IDX_DAVE_CLIMB_HAND_RIGHT;
        }
    } else {
        sprite = SPRITE_IDX_DAVE_FRONT;
    }

    return sprite;
}

void dave_destroy(dave_t *dave) {
    if (!dave) return;

    if (dave->tile) {
        free(dave->tile);
    }
    free(dave);
}

dave_t* dave_create(soundfx_t *sfx, int x, int y) {
    dave_t *dave = calloc(1, sizeof(dave_t));
    dave->sfx = sfx;
    dave->default_x = x;
    dave->default_y = y;
    dave->tick = &dave_tick;
    dave->is_dead = &dave_is_dead;

    dave->tile = calloc(1, sizeof(tile_t));
    dave->tile->width = 20;
    dave->tile->height = 16;
    /*
     * The sprite is 20px wide but Dave's body is only x+4..x+12 of it. The
     * box matches what the movement probes, so what burns or scores is what he
     * visibly touches instead of a rectangle that juts 4 pixels past his right
     * side.
     */
    dave->tile->collision_dx = 1;
    dave->tile->collision_dy = 2;
    dave->tile->collision_dw = -8;
    /*
     * dh is -2 so the box stops at y+16, Dave's feet. With the height left at
     * 16 it dipped 2 pixels into the tile he is standing on.
     */
    dave->tile->collision_dh = -2;

    dave->tile->mod = DAVE;
    dave->tile->tick = NULL;
    dave->tile->is_inside = NULL;
    dave->tile->context = dave;
    dave->tile->get_sprite = &dave_get_sprite;

    dave_spawn(dave, x, y, 0, 0);
    return dave;
}

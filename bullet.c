#include <stdio.h>
#include <stdlib.h>

#include "tile.h"
#include "bullet.h"


/*
 * The original's shot routine (0x2e1b), one step: a shot about to fly into a
 * brick, 2 pixels ahead of its left edge or 16 past it to the right, is gone
 * instead of moving; otherwise it moves 2 pixels, and is gone once it is
 * outside min_x..max_x (only Dave's bullet has such a range: the original's
 * screen). scroll is the original's screen, which it finds the brick by.
 * One off the map altogether is gone as well.
 */
static void bullet_tick(bullet_t *bullet, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT],
        int min_x, int max_x, int scroll) {
    int probe_x;

    if (bullet->state == BULLET_STATE_DEAD) {
        return;
    }
    probe_x = (bullet->speed_x < 0) ? bullet->tile->x - 2 : bullet->tile->x + 16;
    if (tile_at(map, probe_x, bullet->tile->y + 1, scroll) == NULL ||
            tile_is_solid_at(map, probe_x, bullet->tile->y + 1, scroll)) {
        bullet->state = BULLET_STATE_DEAD;
        return;
    }
    bullet->tile->x += bullet->speed_x;
    if (bullet->tile->x < min_x || bullet->tile->x > max_x) {
        bullet->state = BULLET_STATE_DEAD;
    }
}

static int bullet_is_dead(bullet_t *bullet) {
    return (bullet->state == BULLET_STATE_DEAD) ? 1 : 0;
}

static int bullet_get_sprite(tile_t *tile) {
    bullet_t *bullet = (bullet_t *)tile->context;

    if (bullet->speed_x < 0) {
        return SPRITE_IDX_BULLET_LEFT;
    } else {
        return SPRITE_IDX_BULLET_RIGHT;
    }
}

void bullet_destroy(bullet_t *bullet) {
    if (!bullet) return;

    if (bullet->tile) {
        free(bullet->tile);
    }
    free(bullet);
}

static bullet_t* bullet_create_internal(int x, int y, int speed) {
    bullet_t *bullet = calloc(1, sizeof(bullet_t));
    bullet->speed_x = speed;
    bullet->state = 0;
    bullet->spawn_x = x;
    bullet->tick = &bullet_tick;
    bullet->is_dead = &bullet_is_dead;

    bullet->tile = calloc(1, sizeof(tile_t));
    bullet->tile->x = x;
    bullet->tile->y = y;
    bullet->tile->width = 2;
    bullet->tile->height = 2;
    bullet->tile->collision_dx = 0;
    bullet->tile->collision_dy = 0;
    bullet->tile->collision_dw = 0;
    bullet->tile->collision_dh = 0;
    bullet->tile->tick = NULL;
    bullet->tile->is_inside = NULL;
    bullet->tile->context = bullet;
    bullet->tile->get_sprite = &bullet_get_sprite;

    return bullet;
}

/* Create a bullet that flys left */
bullet_t* bullet_create_left(int x, int y) {
    return bullet_create_internal(x, y, -2);
}

/* Create a bullet that flys right */
bullet_t* bullet_create_right(int x, int y) {
    return bullet_create_internal(x, y, 2);
}

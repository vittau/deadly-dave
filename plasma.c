#include <stdio.h>
#include <stdlib.h>

#include "tile.h"
#include "plasma.h"


/*
 * The original's shot routine (0x2e1b), one step: a shot about to fly into a
 * brick, 2 pixels ahead of its left edge or 16 past it to the right, is gone
 * instead of moving; otherwise it moves 2 pixels, and is gone once it is
 * outside min_x..max_x (only Dave's bullet has such a range: the original's
 * screen). scroll is the original's screen, which it finds the brick by.
 * One off the map altogether is gone as well.
 */
static void plasma_tick(plasma_t *plasma, tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT],
        int min_x, int max_x, int scroll) {
    int probe_x;

    if (plasma->state == PLASMA_STATE_DEAD) {
        return;
    }
    probe_x = (plasma->speed_x < 0) ? plasma->tile->x - 2 : plasma->tile->x + 16;
    if (tile_at(map, probe_x, plasma->tile->y + 1, scroll) == NULL ||
            tile_is_solid_at(map, probe_x, plasma->tile->y + 1, scroll)) {
        plasma->state = PLASMA_STATE_DEAD;
        return;
    }
    plasma->tile->x += plasma->speed_x;
    if (plasma->tile->x < min_x || plasma->tile->x > max_x) {
        plasma->state = PLASMA_STATE_DEAD;
    }
}

static int plasma_is_dead(plasma_t *plasma) {
    return (plasma->state == PLASMA_STATE_DEAD) ? 1 : 0;
}

static int plasma_get_sprite(plasma_t *plasma) {
    if (plasma->state == PLASMA_STATE_DEAD) {
        return 0;
    }
    return plasma->tile->get_sprite(plasma->tile);
}

void plasma_destroy(plasma_t *plasma) {
    if (!plasma) return;

    if (plasma->tile) {
        free(plasma->tile);
    }
    free(plasma);
}

plasma_t* plasma_create_left(int x, int y) {
    plasma_t *plasma = calloc(1, sizeof(plasma_t));

    plasma->speed_x = -2;
    plasma->spawn_x = x;
    plasma->get_sprite = &plasma_get_sprite;
    plasma->tick = &plasma_tick;
    plasma->is_dead = &plasma_is_dead;

    plasma->tile = calloc(1, sizeof(tile_t));
    tile_create_plasma_left(plasma->tile, x, y, 20, 3);

    return plasma;
}

plasma_t* plasma_create_right(int x, int y) {
    plasma_t *plasma = calloc(1, sizeof(plasma_t));

    plasma->speed_x = 2;
    plasma->spawn_x = x;
    plasma->get_sprite = &plasma_get_sprite;
    plasma->tick = &plasma_tick;
    plasma->is_dead = &plasma_is_dead;

    plasma->tile = calloc(1, sizeof(tile_t));
    tile_create_plasma_right(plasma->tile, x, y, 20, 3);

    return plasma;
}

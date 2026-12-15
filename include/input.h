#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

#include "config.h"
#include "game.h"

/* Opens the first controller there is, if none is open yet. */
void input_open_gamepad(void);
void input_close(void);

/*
 * One step's input, rebuilt from the keyboard (with config's key bindings) and
 * the controller, and the one shots out of the event queue. Call it once per
 * logic step, never once per frame: see get_keys() in game.c.
 */
void input_poll(keys_state_t *state, const config_t *config);

/* A buzz on the controller, if there is one and config's RUMBLE is on. */
void input_rumble(const config_t *config, uint16_t low, uint16_t high, uint32_t ms);

/* Whether a game key (a move, jump, fire or the space bar) is held. */
int input_any_game_key(const keys_state_t *key_state);

#endif

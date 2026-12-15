/*
 * The keyboard and the controller: every step's keys_state_t, the keys
 * config.ini binds, the one controller the game follows and its rumble.
 * Nothing here draws or touches the window; the shortcuts that do (full
 * screen, scaling) come back as one shot flags game.c acts on.
 */

#include <stdint.h>

#include <SDL3/SDL.h>

#include "config.h"
#include "game.h"
#include "input.h"

static SDL_Gamepad *g_gamepad;

/* The desktop's usual full screen shortcut: Command on macOS, Alt elsewhere. */
#if defined(__APPLE__)
#define TOGGLE_FULLSCREEN_MOD SDL_KMOD_GUI
#else
#define TOGGLE_FULLSCREEN_MOD SDL_KMOD_ALT
#endif

/*
 * Controllers go through SDL's gamepad API, so an Xbox pad on Windows (XInput),
 * a DualSense on Linux or a Switch Pro controller all report the same buttons:
 * A is SOUTH, B is EAST, X is WEST and Start is START.
 *
 * The left stick and the D-pad move Dave, A jumps, B toggles the jetpack, X
 * shoots and Start is the Escape key. The stick axes rest at zero and the
 * D-pad reports one button at a time, so a dead zone is only needed for the
 * stick.
 *
 * The up direction is special. On the keyboard up jumps, which is faithful to
 * the original and works, but on a pad jumping whenever the stick or the D-pad
 * went up would be unplayable, so up only climbs and flies there and A is the
 * only jump. A, like the keyboard jump key, also climbs up a vine.
 */
#define GAMEPAD_DEAD_ZONE 8000

void input_open_gamepad(void) {
    SDL_JoystickID *ids;
    int count = 0;

    if (g_gamepad != NULL) {
        return;
    }

    ids = SDL_GetGamepads(&count);
    if (ids == NULL) {
        return;
    }

    if (count > 0) {
        g_gamepad = SDL_OpenGamepad(ids[0]);
    }
    SDL_free(ids);
}

/*
 * The RUMBLE row: a buzz on the pad, if there is one and the row is on. low is
 * the heavy motor, high the light one, as SDL_RumbleGamepad() takes them; a pad
 * without motors just says no, which is not worth a message.
 */
void input_rumble(const config_t *config, uint16_t low, uint16_t high, uint32_t ms) {
    if (g_gamepad == NULL || config == NULL || !config->rumble) {
        return;
    }
    SDL_RumbleGamepad(g_gamepad, low, high, ms);
}

static void gamepad_update(keys_state_t *state) {
    Sint16 x, y;

    if (g_gamepad == NULL) {
        return;
    }

    x = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    y = SDL_GetGamepadAxis(g_gamepad, SDL_GAMEPAD_AXIS_LEFTY);

    state->left     |= (x < -GAMEPAD_DEAD_ZONE) || SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    state->right    |= (x >  GAMEPAD_DEAD_ZONE) || SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    state->down     |= (y >  GAMEPAD_DEAD_ZONE) || SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    /* Up climbs and flies, only A is allowed to jump, see gamepad_update's note. */
    state->climb_up |= (y < -GAMEPAD_DEAD_ZONE) || SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP);
    state->jump     |= SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_SOUTH);
    state->fire     |= SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_WEST) ||
                       SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    state->jetpack_held |= SDL_GetGamepadButton(g_gamepad, SDL_GAMEPAD_BUTTON_EAST);
}

/* Handles the events that are a one shot in the game: the jetpack toggles, so
 * holding the button must not flip it every frame, and Escape opens a popup. */
static void gamepad_event(SDL_Event *event, keys_state_t *state) {
    if (event->type == SDL_EVENT_GAMEPAD_ADDED) {
        input_open_gamepad();

    } else if (event->type == SDL_EVENT_GAMEPAD_REMOVED) {
        if (g_gamepad != NULL && SDL_GetGamepadID(g_gamepad) == event->gdevice.which) {
            SDL_CloseGamepad(g_gamepad);
            g_gamepad = NULL;
        }
        input_open_gamepad();

    } else if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        state->pressed = 1;
        if (event->gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) {
            /* The pause menu's A/confirm, and the high score picker's "take this letter". */
            state->key_y = 1;
            state->enter = 1;
            state->pick_accept = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_EAST) {
            state->jetpack = 1;
            /* The pause menu's B/close, and the high score name's erase. */
            state->key_n = 1;
            state->erase = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) {
            /* The D-pad is also read as held by gamepad_update(); these are the picker's steps. */
            state->pick_up = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) {
            state->pick_down = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT) {
            state->erase = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) {
            state->pick_accept = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_START) {
            /*
             * Start is Escape once the game is running, but it is also the
             * button everyone presses to leave the title screen, so raise both
             * and let the intro pick; see start_intro().
             */
            state->escape = 1;
            state->enter = 1;
        } else if (event->gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) {
            /* Nothing else uses the fourth face button; it starts the game too. */
            state->enter = 1;
        }
    }
}

/* Whether one of the keys config.ini binds to `action` is down. */
static int key_action_held(const config_t *config, const bool *keystate, int action) {
    for (int i = 0; i < KEYS_PER_ACTION; i++) {
        int scancode = config->keys[action][i];

        if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT && keystate[scancode]) {
            return 1;
        }
    }
    return 0;
}

/* Whether `scancode` is one of the keys bound to `action`. */
static int key_action_is(const config_t *config, SDL_Scancode scancode, int action) {
    for (int i = 0; i < KEYS_PER_ACTION; i++) {
        if (config->keys[action][i] != SDL_SCANCODE_UNKNOWN &&
                config->keys[action][i] == (int)scancode) {
            return 1;
        }
    }
    return 0;
}

void input_poll(keys_state_t *state, const config_t *config) {
    SDL_Event event;

    /*
     * The keys config.ini binds, WASD and the arrows unless it says otherwise:
     * up jumps, down climbs down, the space bar shoots and Ctrl does too.
     */
    const bool *keystate = SDL_GetKeyboardState(NULL);
    state->right      = key_action_held(config, keystate, KEY_ACTION_RIGHT);
    state->left       = key_action_held(config, keystate, KEY_ACTION_LEFT);
    state->jump       = key_action_held(config, keystate, KEY_ACTION_UP);
    state->down       = key_action_held(config, keystate, KEY_ACTION_DOWN);
    state->escape     = (keystate[SDL_SCANCODE_ESCAPE] != 0) ? 1 : 0;
    state->fire       = key_action_held(config, keystate, KEY_ACTION_FIRE);
    state->jetpack_held = key_action_held(config, keystate, KEY_ACTION_JETPACK);
    state->space      = (keystate[SDL_SCANCODE_SPACE] != 0) ? 1 : 0;
    state->key_y      = (keystate[SDL_SCANCODE_Y] != 0) ? 1 : 0;
    state->key_n      = (keystate[SDL_SCANCODE_N] != 0) ? 1 : 0;
    /*
     * Up without jumping, see keys_state_t: the pause menu points its cursor
     * with it too, so the up keys move it there without also being read as jump.
     */
    state->climb_up   = key_action_held(config, keystate, KEY_ACTION_UP);
    state->menu_up    = (keystate[SDL_SCANCODE_UP] != 0) ? 1 : 0;
    state->menu_down  = (keystate[SDL_SCANCODE_DOWN] != 0) ? 1 : 0;

    state->jetpack = 0;
    /* Enter is otherwise only ever raised by the KEY_DOWN case below or a gamepad event. */
    state->enter = 0;
    /* F10 is one shot too, and read by game_state_step() on the step that sees it. */
    state->congrats = 0;
    /* The end of run screens' one shots, see keys_state_t. */
    state->pressed = 0;
    state->typed = 0;
    state->erase = 0;
    state->pick_up = 0;
    state->pick_down = 0;
    state->pick_accept = 0;
    state->focus_lost = 0;
    state->toggle_fullscreen = 0;
    state->toggle_scale = 0;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_KEY_DOWN) {
            int is_repeat = event.key.repeat;
            SDL_Keycode key = event.key.key;

            /*
             * A name is typed by what the key says, not where it sits, so
             * the keycode and not the scancode; held keys repeat, as they do
             * in any text field. The shortcuts below are not a press.
             */
            if (key >= SDLK_A && key <= SDLK_Z) {
                state->typed = 'A' + (int)(key - SDLK_A);
            } else if ((key >= SDLK_0 && key <= SDLK_9) || key == SDLK_SPACE ||
                    key == SDLK_PERIOD || key == SDLK_MINUS || key == SDLK_APOSTROPHE) {
                state->typed = (int)key;
            } else if (key == SDLK_BACKSPACE || key == SDLK_LEFT) {
                state->erase = 1;
            } else if (key == SDLK_UP) {
                state->pick_up = 1;
            } else if (key == SDLK_DOWN) {
                state->pick_down = 1;
            } else if (key == SDLK_RIGHT) {
                state->pick_accept = 1;
            }
            if (is_repeat == 0 && event.key.scancode != SDL_SCANCODE_F5 &&
                    event.key.scancode != SDL_SCANCODE_F10 &&
                    !(event.key.scancode == SDL_SCANCODE_RETURN &&
                      (event.key.mod & TOGGLE_FULLSCREEN_MOD) != 0)) {
                state->pressed = 1;
            }
            /* Edge triggered: the jetpack is a toggle, holding the key is not meant to flip it. */
            if (key_action_is(config, event.key.scancode, KEY_ACTION_JETPACK) && is_repeat == 0) {
                state->jetpack = 1;
            }
            if (event.key.scancode == SDL_SCANCODE_RETURN && is_repeat == 0) {
                if ((event.key.mod & TOGGLE_FULLSCREEN_MOD) != 0) {
                    state->toggle_fullscreen = 1;
                } else {
                    state->enter = 1;
                }
            }
            if (event.key.scancode == SDL_SCANCODE_F5 && is_repeat == 0) {
                state->toggle_scale = 1;
            }
#if defined(DD_DEV_SHORTCUTS)
            /*
             * Development shortcut: look at the ending without playing to it.
             * Only in a development build (see the Makefile), since the run it
             * ends goes through the high score table like a finished game.
             */
            if (event.key.scancode == SDL_SCANCODE_F10 && is_repeat == 0) {
                state->congrats = 1;
            }
#endif
        } else if (event.type == SDL_EVENT_QUIT) {
            state->quit = 1;
        } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
                event.type == SDL_EVENT_WINDOW_MINIMIZED) {
            state->focus_lost = 1;
        } else {
            gamepad_event(&event, state);
        }
    }

    gamepad_update(state);
}

void input_close(void) {
    if (g_gamepad != NULL) {
        SDL_CloseGamepad(g_gamepad);
        g_gamepad = NULL;
    }
}

/*
 * Basically this function should return 1 if any keyboard key is pressed, however for now it is only
 * counting known keys
 */
int input_any_game_key(const keys_state_t *key_state) {
    if (key_state->right || key_state->left || key_state->space || key_state->down || key_state->jump ||
            key_state->fire) {
        return 1;
    }
    return 0;
}

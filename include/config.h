#ifndef _CONFIG_H_
#define _CONFIG_H_

/*
 * The settings the pause menu offers are kept between runs, in a small
 * key=value file inside SDL's per-user writable directory, so both builds can
 * find it the same way: on macOS ~/Library/Application Support/<org>/<app>/,
 * on Windows %APPDATA%\<org>\<app>\ and on Linux ~/.local/share/<org>/<app>/.
 *
 * Nothing is ever written next to the executable. On macOS that is inside the
 * .app bundle, which is read-only on an installed copy and whose code
 * signature writing to it would break.
 *
 * Only the settings that make sense to carry over are here; the level, the
 * score and the warp cursor are per run and stay that way.
 *
 * The FPS limit is the one row whose choices are not in the module that owns
 * it (the labels are in game.c, the pacing is in the pacer), so its range is
 * declared here, next to the field it bounds.
 */
#define FPS_LIMIT_REFRESH_INDEX   3
#define FPS_LIMIT_UNLIMITED_INDEX 4
#define FPS_LIMIT_COUNT           5

/*
 * VIDEO MODE: which artwork is drawn, the VGA tiles in res/tiles, the EGA ones
 * in res/ega-tiles or the CGA ones in res/cga-tiles. The loading and the
 * labels are in game.c.
 */
#define VIDEO_MODE_VGA   0
#define VIDEO_MODE_EGA   1
#define VIDEO_MODE_CGA   2
#define VIDEO_MODE_COUNT 3

/*
 * SCROLLING: ORIGINAL moves the view a screen's worth of tiles at a time, the
 * game standing still while it slides, as the original does; SMOOTH keeps the
 * view following Dave pixel by pixel. The camera is in game.c.
 */
#define SCROLLING_ORIGINAL 0
#define SCROLLING_SMOOTH   1
#define SCROLLING_COUNT    2

/*
 * VOLUME: the gain of the sound effects, OFF and then a quarter at a time up to
 * the full level the game always played at. soundfx.c applies it.
 */
#define VOLUME_OFF   0
#define VOLUME_FULL  4
#define VOLUME_COUNT 5

/*
 * The keyboard keys of the game's actions, which config.ini can change (there is
 * no menu for them). Each action takes up to KEYS_PER_ACTION keys, stored as
 * SDL_Scancode values (0 for an unused slot) and written to the file by SDL's
 * key names, e.g. "key_fire=Space,Left Ctrl". UP both jumps and climbs, as the
 * original's up key does. Escape, Enter and the function keys stay where they
 * are; a pad is not remapped.
 */
#define KEY_ACTION_LEFT    0
#define KEY_ACTION_RIGHT   1
#define KEY_ACTION_UP      2
#define KEY_ACTION_DOWN    3
#define KEY_ACTION_FIRE    4
#define KEY_ACTION_JETPACK 5
#define KEY_ACTION_COUNT   6
#define KEYS_PER_ACTION    2

typedef struct config_struct {
    int vsync;          /* 1 on, 0 off, as the pause menu's V-SYNC row           */
    int fps_limit;      /* 0..FPS_LIMIT_COUNT-1, the pause menu's FPS LIMIT row  */
    int filter;         /* FILTER_OFF .. FILTER_BOTH (see filter.h)              */
    int fullscreen;     /* 1 full screen, 0 windowed, the pause menu's MODE      */
    int scaling;        /* DISPLAY_SCALE_PIXEL_PERFECT .. _3X (see display.h)    */
    int video_mode;     /* VIDEO_MODE_VGA, _EGA or _CGA                          */
    int scrolling;      /* SCROLLING_ORIGINAL or _SMOOTH                         */
    int volume;         /* VOLUME_OFF .. VOLUME_FULL                             */
    int rumble;         /* 1 the pad vibrates on a death and a trophy, 0 never   */
    int keys[KEY_ACTION_COUNT][KEYS_PER_ACTION]; /* SDL_Scancode, 0 for none     */
} config_t;

/* The config.ini key of each KEY_ACTION_*, e.g. "key_left". */
extern const char *const config_key_action_names[KEY_ACTION_COUNT];

/*
 * Pure: reads a "key=value" text blob into *config, the values being numbers
 * except on the key_ lines, which hold SDL key names (SDL_GetScancodeFromName
 * needs no SDL_Init, so this stays testable). Anything it does not
 * understand - an unknown key, a malformed line, a number out of range - is
 * left alone on purpose, so a field keeps whatever the caller started it with
 * (the defaults) and a hand-edited file still loads what it can. Exposed so it
 * can be unit tested without a filesystem or a window.
 */
void config_parse(config_t *config, const char *text);

/*
 * Pure: writes *config in the format config_parse() reads back. Returns the
 * number of characters written (the NUL not counted), or -1 when it does not
 * fit in out_size. Exposed for the same reason as config_parse().
 */
int config_format(char *out, int out_size, const config_t *config);

/*
 * Absolute path of a file in the per-user directory the settings live in,
 * which the high scores share. NULL when SDL cannot work out where that is;
 * the caller has to SDL_free() it, unlike SDL_GetBasePath().
 */
char *config_pref_path(const char *file_name);

/* Reads the settings file over *config. Missing or unreadable: it is left as is. */
void config_load(config_t *config);
/* Writes *config to the settings file, creating the directory if needed. */
void config_save(const config_t *config);

#endif

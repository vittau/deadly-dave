#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

/* chdir() is POSIX; MSVC has it in direct.h, underscored. */
#if defined(_WIN32)
#include <direct.h>
#define dd_chdir _chdir
#else
#include <unistd.h>
#define dd_chdir chdir
#endif

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
/* SDL3 no longer pulls this in through SDL.h; it is where SDL_SetMainReady lives. */
#include <SDL3/SDL_main.h>

#include "game.h"
#include "config.h"
#include "demo.h"
#include "display.h"
#include "filter.h"
#include "highscore.h"
#include "soundfx.h"


SDL_Window *g_window;
SDL_Renderer *g_renderer;
uint32_t *g_pixels;
int g_pixels_pitch = DISPLAY_BASE_WIDTH;
assets_t *g_assets;
/*
 * Every artwork set is loaded up front, so the VIDEO MODE row only has to
 * point g_assets at another one: nothing is read from disk mid-game.
 */
static assets_t *g_asset_sets[VIDEO_MODE_COUNT];
soundfx_t *g_soundfx;
SDL_Gamepad *g_gamepad;

/*
 * Pause menu settings. They are read from the settings file on startup and
 * written back every time one of them changes (see config.c). What is here is
 * what a first run, or a deleted config.ini, gets: vsync on and the frame
 * paced to the display's own refresh rate, like the game always ran.
 */
static config_t g_config = {
    1,                        /* V-SYNC: on */
    FPS_LIMIT_REFRESH_INDEX,  /* FPS LIMIT: one refresh of the screen the window is on */
    FILTER_OFF,               /* FILTERS: plain picture */
    1,                        /* MODE: full screen */
    DISPLAY_SCALE_PIXEL_PERFECT, /* SCALING: crisp, whole number pixels */
    VIDEO_MODE_VGA,           /* VIDEO MODE: the VGA artwork */
    SCROLLING_ORIGINAL,       /* SCROLLING: a screen at a time, as the original */
    VOLUME_FULL,              /* VOLUME: the level the game always played at */
    1,                        /* RUMBLE: on, it does nothing without a pad */
    {                         /* the keys, see config.h; WASD with the arrows */
        { SDL_SCANCODE_A, SDL_SCANCODE_LEFT },     /* KEY_ACTION_LEFT    */
        { SDL_SCANCODE_D, SDL_SCANCODE_RIGHT },    /* KEY_ACTION_RIGHT   */
        { SDL_SCANCODE_W, SDL_SCANCODE_UP },       /* KEY_ACTION_UP      */
        { SDL_SCANCODE_S, SDL_SCANCODE_DOWN },     /* KEY_ACTION_DOWN    */
        { SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL },/* KEY_ACTION_FIRE    */
        { SDL_SCANCODE_J, 0 }                      /* KEY_ACTION_JETPACK */
    }
};
static const char *g_fps_limit_labels[FPS_LIMIT_COUNT] = {
    "30", "60", "120", "REFRESH", "UNLIMITED"
};
/* Pause menu SCALING row: matches display.h's DISPLAY_SCALE_* order. */
static const char *g_scale_labels[DISPLAY_SCALE_COUNT] = {
    "PIXEL PERFECT", "FIT", "1X", "2X", "3X"
};

/* Pause menu VIDEO MODE row: matches config.h's VIDEO_MODE_* order. */
static const char *g_video_mode_labels[VIDEO_MODE_COUNT] = {
    "VGA", "EGA", "CGA"
};
/* Pause menu SCROLLING row: matches config.h's SCROLLING_* order. */
static const char *g_scrolling_labels[SCROLLING_COUNT] = {
    "ORIGINAL", "SMOOTH"
};
/* Pause menu VOLUME row, VOLUME_OFF to VOLUME_FULL. The font has no '%'. */
static const char *g_volume_labels[VOLUME_COUNT] = {
    "OFF", "25", "50", "75", "100"
};
/* Where each VIDEO MODE's artwork is, under res/. */
static const char *g_video_mode_dirs[VIDEO_MODE_COUNT] = {
    "tiles", "ega-tiles", "cga-tiles"
};

/* Pause menu FILTERS row: matches filter.h's FILTER_OFF..FILTER_BOTH order. */
static const char *g_filter_labels[FILTER_MODE_COUNT] = {
    "OFF", "SCANLINES", "NTSC", "BOTH"
};

/* A new run's lives: the one being played plus the three the HUD shows. */
#define GAME_START_LIVES 4

/*
 * Pause menu ASSISTS row. Unlike the other rows it is not in config_t and never
 * reaches the settings file: every launch starts with it OFF. Each one is its
 * own mode, not a stack of the ones before it, and the points earned while it
 * is on are divided by its index plus one (see game_add_score()).
 */
#define ASSIST_OFF            0
#define ASSIST_NO_ENEMIES     1
#define ASSIST_INFINITE_LIVES 2
#define ASSIST_GOD_MODE       3
#define ASSIST_COUNT          4
static int g_assist = ASSIST_OFF;
static const char *g_assist_labels[ASSIST_COUNT] = {
    "OFF", "NO ENEMIES", "INFINITE LIVES", "GOD MODE"
};

/* Read from highscores.ini at startup and written back once a new row is named. */
static highscore_table_t g_highscores;

/*
 * The attract mode: the title screen times out into one of the original's
 * demos (see demo.c), played through the same state machine as a game, with
 * the demo's input in place of the player's. g_demo_active is set for the
 * length of that gameloop() only.
 */
static demo_t g_demo;
static int g_demo_active;
/*
 * The demos the attract mode picks from. All five of the original's are in
 * res/demos, but only these two play through on this port: its Dave is a
 * reconstruction, not the original's code, so a few pixels of difference
 * build up over a demo, and in demos 1, 2 and 5 they end with him walking
 * into a fire the original's Dave jumped. A demo recorded with -record on this
 * port plays back exactly; add its number here.
 */
static const int g_attract_demos[] = { 3, 4 };
#define ATTRACT_DEMO_COUNT ((int)(sizeof(g_attract_demos) / sizeof(g_attract_demos[0])))
/*
 * -record (a development build only, see main.c): the number of the demo the
 * next game is recorded into, res/demos/demo<number>.dav, or 0. The buttons'
 * timers are the original's, see game_level().
 */
static int g_record_number;
static int g_recording;
static demo_recorder_t g_recorder;
static int g_record_fire_timer;
static int g_record_jetpack_timer;
/*
 * The original's title waits 200 loops of 6 frames for a key before it plays
 * a demo, one of its frames being one 14 ms step here: about 17 seconds.
 */
#define INTRO_ATTRACT_STEPS 1200

/* What start_intro() ends on, and what game_main() does next. */
#define INTRO_QUIT  0
#define INTRO_START 1
#define INTRO_DEMO  2

/* gameloop()'s return codes. */
#define GAMELOOP_QUIT       1
#define GAMELOOP_TITLE      2
/* A key was pressed during a demo or the table after it: a game starts. */
#define GAMELOOP_START_GAME 3

/* Defined further down, alongside the other keyboard shortcut handling. */
static void toggle_fullscreen(void);
/* Defined further down, alongside the rest of the controller handling. */
static void gamepad_rumble(uint16_t low, uint16_t high, uint32_t ms);
static void toggle_scale_mode(void);
/* Defined further down, alongside the rest of the level HUD drawing. */
static void draw_level_frame(game_context_t *game);
/* Defined further down, alongside the level file loading it wraps. Returns 0 or a load error. */
static int game_load_current_level(game_context_t *game, tile_t *map);
/* Defined further down, alongside the rest of the secret level handling. */
static int game_level_has_secret(int level);

/* Sprites that are XORed over what is behind them instead of painted on top. */
static const int blended_sprites[] = {
    SPRITE_IDX_BULLET_RIGHT, SPRITE_IDX_BULLET_LEFT,
    SPRITE_IDX_MONSTER_SUN1, SPRITE_IDX_MONSTER_SUN2,
    SPRITE_IDX_MONSTER_SUN3, SPRITE_IDX_MONSTER_SUN4,
    SPRITE_IDX_MONSTER_SPIDER1, SPRITE_IDX_MONSTER_SPIDER2,
    SPRITE_IDX_MONSTER_SPIDER3, SPRITE_IDX_MONSTER_SPIDER4,
    SPRITE_IDX_MONSTER_SWIRL1, SPRITE_IDX_MONSTER_SWIRL2,
    SPRITE_IDX_MONSTER_SWIRL3, SPRITE_IDX_MONSTER_SWIRL4,
    SPRITE_IDX_MONSTER_BONES1, SPRITE_IDX_MONSTER_BONES2,
    SPRITE_IDX_MONSTER_BONES3, SPRITE_IDX_MONSTER_BONES4,
    SPRITE_IDX_PLASMA_RIGHT1, SPRITE_IDX_PLASMA_RIGHT2, SPRITE_IDX_PLASMA_RIGHT3,
    SPRITE_IDX_PLASMA_LEFT1, SPRITE_IDX_PLASMA_LEFT2, SPRITE_IDX_PLASMA_LEFT3,
    SPRITE_IDX_MONSTER_UFO1, SPRITE_IDX_MONSTER_UFO2,
    SPRITE_IDX_MONSTER_UFO3, SPRITE_IDX_MONSTER_UFO4,
    SPRITE_IDX_MONSTER_GREEN_DISK1, SPRITE_IDX_MONSTER_GREEN_DISK2,
    SPRITE_IDX_MONSTER_GREEN_DISK3, SPRITE_IDX_MONSTER_GREEN_DISK4,
    SPRITE_IDX_MONSTER_SILVER_DISK1, SPRITE_IDX_MONSTER_SILVER_DISK2,
    SPRITE_IDX_MONSTER_SILVER_DISK3, SPRITE_IDX_MONSTER_SILVER_DISK4
};
static uint8_t g_blended[1000];

/*
 * The window's title, which the title bar, the taskbar and the macOS Dock and
 * window menu all read. The double-clickable macOS bundle shows its own
 * CFBundleName instead.
 */
#define GAME_TITLE "Deadly Dave"

/*
 * Paints the parts of the scene outside the centered 320 pixel wide picture
 * black. The warp corridor is such a picture, and its level data continues
 * past the right edge of it, so the rest has to be hidden. Only the scene
 * band is touched, between the two HUD bars: those are drawn the full width
 * of the window by draw_level_frame() and must stay that way, not be cut down
 * to the 320 pixel picture along with the corridor.
 */
static void clear_screen_sides(void) {
    int screen_width = display_width();
    int left = display_center_offset();

    if (left < 1) {
        return;
    }

    for (int line_idx = DISPLAY_SCENE_TOP; line_idx < DISPLAY_SCENE_BOTTOM; line_idx++) {
        uint32_t *row = g_pixels + line_idx * g_pixels_pitch;

        SDL_memset4(row, 0x000000FF, (size_t)left);
        SDL_memset4(row + left + DISPLAY_BASE_WIDTH, 0x000000FF,
            (size_t)(screen_width - left - DISPLAY_BASE_WIDTH));
    }
}

static void render_tile_idx(int tile_idx, int x, int y) {
    SDL_Surface *surface = g_assets->imgdata[tile_idx];

    if (surface == NULL) {
        return;
    }

    int blend = g_blended[tile_idx];
    int screen_width = display_width();
    int col_begin = 0;
    int col_end = surface->w;

    /*
     * Clip the horizontal span once: every row writes the same columns, so the
     * per-pixel range test the inner loop used to run is not needed any more.
     */
    if (x < 0) {
        col_begin = -x;
    }
    if (x + surface->w > screen_width) {
        col_end = screen_width - x;
    }
    if (col_begin >= col_end) {
        return;
    }

    for (int line_idx = 0; line_idx < surface->h; line_idx++) {
        int dst_y = y + line_idx;

        if (dst_y < 0 || dst_y >= DISPLAY_HEIGHT) {
            continue;
        }

        const uint32_t *src = (const uint32_t *)((const uint8_t *)surface->pixels +
            (size_t)line_idx * (size_t)surface->pitch);
        uint32_t *dst = g_pixels + (size_t)dst_y * (size_t)g_pixels_pitch;

        for (int column_idx = col_begin; column_idx < col_end; column_idx++) {
            int dst_x = x + column_idx;
            uint32_t pixel = src[column_idx];

            if ((pixel & 0x000000FF) == 0) { // a fully transparent pixel is not drawn
                continue;
            }

            if (blend) {
                uint32_t oldpixel = dst[dst_x];

                if (oldpixel != 0x000000FF) {
                    /*
                     * XOR the colours but keep the sprite's alpha. The
                     * alpha byte marks transparency, so mixing it with
                     * the background would punch holes in the level
                     * wherever a blended sprite touches it.
                     */
                    pixel = (pixel & 0x000000FF) |
                            ((pixel ^ oldpixel) & 0xFFFFFF00);
                }
            }
            dst[dst_x] = pixel;
        }
    }
}

static void clear_screen(void) {
    /* The framebuffer is one contiguous block whose stride is the screen width. */
    SDL_memset4(g_pixels, 0x000000FF, (size_t)display_width() * DISPLAY_HEIGHT);
}

/*
 * Paints a horizontal band of the screen black. Used for the strip the score,
 * the level number and the lives sit on: those sprites only add up to 320
 * pixels, so on a wider screen the scene would show through between them.
 */
static void clear_screen_band(int y, int height) {
    int screen_width = display_width();

    if (y < 0) {
        height = height + y;
        y = 0;
    }
    if ((y + height) > DISPLAY_HEIGHT) {
        height = DISPLAY_HEIGHT - y;
    }
    if (height <= 0) {
        return;
    }

    /* Rows are contiguous, so the band is a single run. */
    SDL_memset4(g_pixels + y * g_pixels_pitch, 0x000000FF, (size_t)screen_width * height);
}

/*
 * Repeats a sprite from the left to the right edge of the screen. The top and
 * bottom bars of the HUD are 320 pixels wide but their pattern repeats every 32
 * pixels, so they tile seamlessly over any framebuffer width.
 */
static void render_tile_idx_row(int tile_idx, int y) {
    SDL_Surface *surface = g_assets->imgdata[tile_idx];
    int screen_width = display_width();

    if (surface == NULL || surface->w < 1) {
        return;
    }

    for (int x = 0; x < screen_width; x += surface->w) {
        render_tile_idx(tile_idx, x, y);
    }
}

/*
 * Horizontal position of the visible window in level pixels. A level narrower
 * than the viewport is centered, leaving black on both sides, rather than being
 * pinned to the left edge; a level wider than the viewport scrolls as usual.
 */
static int game_view_x(game_context_t *game) {
    int screen_width = display_width();
    int level_width = (int)game->view_columns * TILE_SIZE;

    if (level_width < screen_width) {
        return -((screen_width - level_width) / 2);
    }
    if (g_config.scrolling == SCROLLING_SMOOTH) {
        int view_x = (int)game->view_px;

        /*
         * The CGA composite colours of a pattern depend on the column it lands
         * on, so a one pixel scroll would flip every dither's colour with each
         * step; moving the view two pixels at a time keeps them steady.
         */
        if (g_config.video_mode == VIDEO_MODE_CGA) {
            view_x &= ~1;
        }
        return view_x;
    }
    return game->scroll_offset * TILE_SIZE;
}

static void draw_tile_offset(tile_t *tile, int view_x) {
    render_tile_idx(tile->get_sprite(tile), tile->x - view_x, tile->y);
}

static void draw_tile(tile_t *tile) {
    draw_tile_offset(tile, 0);
}

/*
 * Draws a tile whose position was authored for a 320 pixel wide screen, keeping
 * it centered when the framebuffer is wider than that.
 */
static void draw_tile_centered(tile_t *tile) {
    render_tile_idx(tile->get_sprite(tile), tile->x + display_center_offset(), tile->y);
}

/*
 * The font tiles follow this order, 100 indices apart for the black set, and
 * scripts/extract-font.py writes them in it from the original's font. A new
 * glyph goes at the end of both; '*' is the high score table's assist mark.
 */
static const char font_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,.()!?-':*";

static void draw_char(char c, int x, int y, int is_black) {
    const char *letter = memchr(font_chars, c, sizeof(font_chars) - 1);

    if (letter != NULL) {
        render_tile_idx(((is_black) ? 600 : 500) + (int)(letter - font_chars), x, y);
    }
}

static void draw_text_line(const char *line, int x, int y, int is_black) {
    size_t length = strlen(line);

    for (size_t i = 0; i < length; i++) {
        draw_char(line[i], x + (i * 8), y, is_black);
    }
}

/*
 * Draws a line centred on the framebuffer. The font tiles are 8 pixels wide, so
 * the width of the line is known without measuring anything.
 */
static void draw_text_line_centered(const char *line, int y) {
    int width = (int)strlen(line) * 8;

    draw_text_line(line, (display_width() - width) / 2, y, 0);
}

static void draw_popup_box(int x, int y, int rows, int columns) {
    // Four corners
    render_tile_idx(SPRITE_IDX_POPUP_BOX_T1, x, y);
    render_tile_idx(SPRITE_IDX_POPUP_BOX_T3, x + ((columns-1) * 8), y);
    render_tile_idx(SPRITE_IDX_POPUP_BOX_B1, x, y + ((rows-1) * 8));
    render_tile_idx(SPRITE_IDX_POPUP_BOX_B3, x + ((columns-1) * 8), y + ((rows-1) * 8));

    // Left & Right panels
    for (int i = 1; i < rows - 1; i++) {
        render_tile_idx(SPRITE_IDX_POPUP_BOX_M1, x, y + (i * 8));
        render_tile_idx(SPRITE_IDX_POPUP_BOX_M3, x + ((columns-1) * 8), y + (i * 8));
    }

    // Top & Bottom panels
    for (int i = 1; i < columns - 1; i++) {
        render_tile_idx(SPRITE_IDX_POPUP_BOX_T2, x + (i * 8), y);
        render_tile_idx(SPRITE_IDX_POPUP_BOX_B2, x + (i * 8), y + ((rows-1) * 8));
    }

    // Center
    for (int i = 1; i < rows - 1; i++) {
        for (int j = 1; j < columns - 1; j++) {
            render_tile_idx(SPRITE_IDX_POPUP_BOX_M2, x + (j*8), y + (i*8));
        }
    }
}

static void draw_map(game_context_t *game, tile_t *map) {
    int view_x = game_view_x(game);
    int first_col = view_x / TILE_SIZE;
    int first;
    int count;

    if (first_col < 0) {
        first_col = 0;
    }
    first = first_col * TILEMAP_HEIGHT;
    /* One extra column on each side keeps tiles from popping at the edges. */
    count = (display_columns() + 2) * TILEMAP_HEIGHT;
    if ((first + count) > (TILEMAP_WIDTH * TILEMAP_HEIGHT)) {
        count = (TILEMAP_WIDTH * TILEMAP_HEIGHT) - first;
    }
    if (count < 0) {
        count = 0;
    }

    for (int i = 0; i < count; i++) {
        if (map[first + i].sprites[0] != 0) {
            draw_tile_offset(&map[first + i], view_x);
        }
    }
}


static void draw_bullet_offset(bullet_t *bullet, int view_x) {
    if (bullet == NULL) {
        return;
    }
    draw_tile_offset(bullet->tile, view_x);
}

static void draw_dave_offset(dave_t *dave, int view_x) {
    int sprite = dave->tile->get_sprite(dave->tile);

    if (sprite != 0) {
        render_tile_idx(sprite, dave->tile->x - view_x, dave->tile->y);
    }
}

static void draw_monsters_offset(monster_t *monsters[MAX_MONSTERS], int view_x) {
    /* NO ENEMIES leaves them loaded, so turning it off brings them back as they were. */
    if (g_assist == ASSIST_NO_ENEMIES) {
        return;
    }

    for (int i = 0; i < MAX_MONSTERS; i++) {
        tile_t *tile;
        int sprite;

        if (monsters[i] == NULL) {
            continue;
        }

        tile = monsters[i]->tile;
        sprite = tile->get_sprite(tile);
        if (sprite != 0) {
            render_tile_idx(sprite, tile->x - view_x, tile->y);
        }

        if (monsters[i]->plasma != NULL) {
            tile = monsters[i]->plasma->tile;
            sprite = monsters[i]->plasma->get_sprite(monsters[i]->plasma);
            if (sprite != 0) {
                render_tile_idx(sprite, tile->x - view_x, tile->y);
            }
        }
    }
}

static void draw_scrollable_area(game_context_t *game, tile_t *map) {
    int view_x = game_view_x(game);

    draw_map(game, map);
    draw_dave_offset(game->dave, view_x);
    draw_monsters_offset(game->monsters, view_x);
    draw_bullet_offset(game->bullet, view_x);
}

/*
 * The intermission banner behind the warp corridor: the number of levels left,
 * except on the corridor that leads into the last one, which gets its own line.
 */
static void draw_intermission_text(int levels_to_go) {
    char text[128];

    if (levels_to_go <= 0) {
        snprintf(text, sizeof(text), "YES! YOU FINISHED THE GAME!");
    } else if (levels_to_go == 1) {
        snprintf(text, sizeof(text), "THIS IS THE LAST LEVEL!!!");
    } else {
        snprintf(text, sizeof(text), "GOOD WORK! ONLY %d MORE TO GO!", levels_to_go);
    }
    draw_text_line(text, 50 + display_center_offset(), 58, 0);
}

static void draw_jetpack(int bars) {
    if (bars < 0) {
        bars = 0;
    } else if (bars > 900) {
        bars = 900;
    }

    render_tile_idx(SPRITE_IDX_JETPACK_LABEL, 0, 170);
    render_tile_idx(SPRITE_IDX_JETPACK_BAR_FRAME, 72, 170);
    for (int i = 0; i < (bars/15); i++) {
        render_tile_idx(SPRITE_IDX_JETPACK_BAR, 76 + i*2, 174);
    }
}

static void draw_level_number(int level) {
    int offset = display_center_offset();

    render_tile_idx(136, 104 + offset, 0);
    /* The HUD always shows two digits, "01" through "10". */
    render_tile_idx(148 + (level / 10), 176 + offset, 0);
    render_tile_idx(148 + (level % 10), 184 + offset, 0);
}

static void draw_lives(int lives) {
    int offset = display_right_offset();
    int start_x = 256 + offset;

    render_tile_idx(135, 192 + offset, 0);

    for (int idx = 0; (idx < (lives - 1)) && (idx < 4); idx++) {
        render_tile_idx(143, start_x + (16 * idx), 0);
    }
}

static void draw_score(int score) {
    render_tile_idx(137, 0, 0);
    for (int i = 0; i < 5; i++) {
        int mod = score % 10;
        score = score / 10;
        render_tile_idx(148 + mod, 96 - (8 * i), 0);
    }
}

#define PAUSE_OPTION_VSYNC   0
#define PAUSE_OPTION_FPS     1
#define PAUSE_OPTION_MODE    2
#define PAUSE_OPTION_SCALING 3
#define PAUSE_OPTION_VIDEO   4
#define PAUSE_OPTION_FILTERS   5
#define PAUSE_OPTION_SCROLLING 6
#define PAUSE_OPTION_VOLUME    7
#define PAUSE_OPTION_RUMBLE    8
#define PAUSE_OPTION_ASSISTS   9
#define PAUSE_OPTION_WARP      10
#define PAUSE_OPTION_QUIT      11
#define PAUSE_OPTION_COUNT     12

static void pause_menu_option_text(game_context_t *game, int option, char *out, size_t out_size) {
    switch (option) {
    case PAUSE_OPTION_VSYNC:
        snprintf(out, out_size, "V-SYNC: %s", g_config.vsync ? "ON" : "OFF");
        break;
    case PAUSE_OPTION_FPS:
        snprintf(out, out_size, "FPS LIMIT: %s", g_fps_limit_labels[g_config.fps_limit]);
        break;
    case PAUSE_OPTION_MODE:
        snprintf(out, out_size, "MODE: %s",
            ((SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0) ? "FULLSCREEN" : "WINDOWED");
        break;
    case PAUSE_OPTION_SCALING:
        snprintf(out, out_size, "SCALING: %s", g_scale_labels[display_scale_mode()]);
        break;
    case PAUSE_OPTION_VIDEO:
        snprintf(out, out_size, "VIDEO MODE: %s", g_video_mode_labels[g_config.video_mode]);
        break;
    case PAUSE_OPTION_FILTERS:
        snprintf(out, out_size, "FILTERS: %s", g_filter_labels[filter_mode()]);
        break;
    case PAUSE_OPTION_SCROLLING:
        snprintf(out, out_size, "SCROLLING: %s", g_scrolling_labels[g_config.scrolling]);
        break;
    case PAUSE_OPTION_VOLUME:
        snprintf(out, out_size, "VOLUME: %s", g_volume_labels[g_config.volume]);
        break;
    case PAUSE_OPTION_RUMBLE:
        snprintf(out, out_size, "RUMBLE: %s", g_config.rumble ? "ON" : "OFF");
        break;
    case PAUSE_OPTION_ASSISTS:
        snprintf(out, out_size, "ASSISTS: %s", g_assist_labels[g_assist]);
        break;
    case PAUSE_OPTION_WARP:
        snprintf(out, out_size, "WARP: %lu%s", (unsigned long)game->level,
            (game->level_secret_state == SECRET_LEVEL_ENTER) ? "S" : "");
        break;
    default:
        snprintf(out, out_size, "QUIT");
        break;
    }
}

/*
 * WARP and ASSISTS both start the run over on the level already picked in game:
 * no points, the lives of a new game, and the level loaded right away so the
 * scene behind the menu shows it. A score is only worth what it was earned
 * under, so neither a jump nor an assist change may carry one over.
 */
static int pause_menu_restart_run(game_context_t *game, tile_t *map) {
    game->score = 0;
    game->lives = GAME_START_LIVES;
    bullet_destroy(game->bullet);
    game->bullet = NULL;
    game->pause_level_changed = 1;
    return game_load_current_level(game, map);
}

/*
 * Applies the currently selected row; QUIT is handled by the caller instead.
 * WARP jumps straight to a level and ASSISTS goes back to level 1, and both
 * load it right away, so the scene behind the menu shows it immediately
 * instead of only once the menu closes. Returns 0, or a load error from one of
 * those two rows.
 */
static int pause_menu_apply_option(game_context_t *game, tile_t *map, int option) {
    switch (option) {
    case PAUSE_OPTION_VSYNC:
        g_config.vsync = !g_config.vsync;
        display_set_vsync(g_config.vsync);
        config_save(&g_config);
        break;
    case PAUSE_OPTION_FPS:
        g_config.fps_limit = (g_config.fps_limit + 1) % FPS_LIMIT_COUNT;
        config_save(&g_config);
        break;
    case PAUSE_OPTION_MODE:
        /* Saves by itself, since the shortcut toggles the mode too. */
        toggle_fullscreen();
        break;
    case PAUSE_OPTION_SCALING:
        /* Saves by itself, since F5 toggles it as well. */
        toggle_scale_mode();
        break;
    case PAUSE_OPTION_VIDEO:
        g_config.video_mode = (g_config.video_mode + 1) % VIDEO_MODE_COUNT;
        g_assets = g_asset_sets[g_config.video_mode];
        filter_set_cga(g_config.video_mode == VIDEO_MODE_CGA);
        config_save(&g_config);
        break;
    case PAUSE_OPTION_FILTERS:
        g_config.filter = (g_config.filter + 1) % FILTER_MODE_COUNT;
        filter_set_mode(g_config.filter);
        config_save(&g_config);
        break;
    case PAUSE_OPTION_SCROLLING:
        /*
         * Each mode starts from the view the other one left, so the scene
         * behind the menu does not jump: SMOOTH then slides to Dave, and
         * ORIGINAL rounds to the nearest column and slides a screen if Dave
         * is past its edge.
         */
        g_config.scrolling = (g_config.scrolling + 1) % SCROLLING_COUNT;
        if (g_config.scrolling == SCROLLING_SMOOTH) {
            game->view_px = game->scroll_offset * TILE_SIZE;
        } else {
            game->scroll_offset = (game->view_px + (TILE_SIZE / 2)) / TILE_SIZE;
        }
        game->scroll_remaining = 0;
        config_save(&g_config);
        break;
    case PAUSE_OPTION_VOLUME:
        g_config.volume = (g_config.volume + 1) % VOLUME_COUNT;
        soundfx_set_volume(g_soundfx, g_config.volume, VOLUME_FULL);
        config_save(&g_config);
        break;
    case PAUSE_OPTION_RUMBLE:
        g_config.rumble = !g_config.rumble;
        config_save(&g_config);
        /* A short buzz says it is on, on the pad that will do it. */
        gamepad_rumble(0x4000, 0x4000, 120);
        break;
    case PAUSE_OPTION_ASSISTS:
        /* Not saved on purpose: a new launch always starts without assists. */
        g_assist = (g_assist + 1) % ASSIST_COUNT;
        game->level = 1;
        game->level_secret_state = SECRET_LEVEL_NOT_VISITED;
        return pause_menu_restart_run(game, map);
    case PAUSE_OPTION_WARP:
        /*
         * A level with a secret twin gets an extra step on it before moving
         * on, so the sequence goes ...4, 5, 5S, 6... instead of skipping it.
         */
        if (game_level_has_secret((int)game->level) && game->level_secret_state != SECRET_LEVEL_ENTER) {
            game->level_secret_state = SECRET_LEVEL_ENTER;
        } else {
            game->level_secret_state = SECRET_LEVEL_NOT_VISITED;
            game->level = (game->level % TOTAL_LEVELS) + 1;
        }
        return pause_menu_restart_run(game, map);
    default:
        break;
    }
    return 0;
}

static void draw_pause_menu(game_context_t *game) {
    int offset = display_center_offset();
    /*
     * 26 columns hold the longest row, "ASSISTS: INFINITE LIVES", with the 18
     * pixel indent the rows are drawn at; 18 rows (144 pixels, the 150 pixel
     * scene less 6) hold the title and the twelve rows, which are 10 pixels
     * apart and start 18 pixels down, so the last one ends 10 pixels above the
     * bottom edge of the box.
     */
    const int columns = 26;
    const int rows = 18;
    const int first_row = 18;
    int box_x = offset + ((DISPLAY_BASE_WIDTH - (columns * 8)) / 2);
    int box_y = DISPLAY_SCENE_TOP + (((DISPLAY_SCENE_BOTTOM - DISPLAY_SCENE_TOP) - (rows * 8)) / 2);
    char line[32];

    draw_popup_box(box_x, box_y, rows, columns);
    draw_text_line("PAUSE", box_x + (((columns * 8) - (5 * 8)) / 2), box_y + 8, 1);

    for (int i = 0; i < PAUSE_OPTION_COUNT; i++) {
        pause_menu_option_text(game, i, line, sizeof(line));
        /* +18, not +16: the cursor's biggest frame fills its 8x8 tile, so it
         * would otherwise touch the text (the tile ends at box_x + 16). */
        draw_text_line(line, box_x + 18, box_y + first_row + (i * 10), 1);
    }

    game->flashing_cursor.x = box_x + 8;
    game->flashing_cursor.y = box_y + first_row + (game->pause_selected * 10);
    draw_tile(&game->flashing_cursor);
    game->flashing_cursor.tick(&game->flashing_cursor);
}

/* Called by whoever opens the pause menu, to start it on a clean cursor and input state. */
static void pause_menu_open(game_context_t *game) {
    game->pause_selected = 0;
    game->pause_prev_up = 0;
    game->pause_prev_down = 0;
    game->pause_prev_confirm = 0;
    game->pause_level_changed = 0;
}

/*
 * One press-release-press cycle per Escape tap, no matter which state reads
 * it: game_level(), game_level_blinking(), game_warp() and the pause menu
 * itself all call this instead of checking keys->escape directly. Without it,
 * the very key-down that opens the menu is still 1 on the next logic step,
 * and the menu (if it read the raw flag) would see that as the press that
 * closes it again - open and close would fight over one physical press.
 */
static int consume_escape_edge(game_context_t *game, keys_state_t *keys) {
    int edge = keys->escape && !game->prev_escape;
    game->prev_escape = keys->escape;
    return edge;
}

/*
 * What opens the pause menu from a level or the warp corridor: a fresh Escape
 * (or Start), or the window losing the focus. The edge is always consumed, so
 * a held Escape is not read again once the menu is open.
 */
static int game_wants_pause(game_context_t *game, keys_state_t *keys) {
    int escape = consume_escape_edge(game, keys);

    /* A demo has no menu: any key, Escape too, ends it (see gameloop()). */
    if (g_demo_active) {
        return 0;
    }
    return escape || keys->focus_lost;
}

/*
 * Drives the pause menu one step: navigates, applies the selected row and
 * closes it, on the same button layout wherever it is opened from. is_warp
 * says which frozen scene to redraw behind the box, since it is redrawn in
 * full every call rather than assumed to still be sitting in the framebuffer
 * from before the menu opened.
 */
static int game_pause_menu(game_context_t *game, tile_t *map, keys_state_t *keys, int stay_state,
        int resume_state, int is_warp) {
    int up_level;
    int down_level;
    int up_edge;
    int down_edge;
    int confirm_level;
    int confirm_edge;

    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    if (consume_escape_edge(game, keys) || keys->key_n) {
        /*
         * WARP already loaded the new level into map so the menu could show
         * it live; on close, drop into it the same way a normal level load
         * does rather than resuming the state (level or warp corridor) that
         * was behind the menu before it jumped.
         */
        if (game->pause_level_changed) {
            return G_STATE_LEVEL_BLINKING;
        }
        g_soundfx->resume(g_soundfx);
        return resume_state;
    }

    /* The arrows always move the cursor, whatever keys up and down are bound to. */
    up_level = keys->climb_up || keys->menu_up;
    down_level = keys->down || keys->menu_down;
    up_edge = up_level && !game->pause_prev_up;
    down_edge = down_level && !game->pause_prev_down;
    game->pause_prev_up = up_level;
    game->pause_prev_down = down_level;

    if (up_edge) {
        game->pause_selected = (game->pause_selected + PAUSE_OPTION_COUNT - 1) % PAUSE_OPTION_COUNT;
    } else if (down_edge) {
        game->pause_selected = (game->pause_selected + 1) % PAUSE_OPTION_COUNT;
    }

    confirm_level = keys->enter || keys->space;
    confirm_edge = confirm_level && !game->pause_prev_confirm;
    game->pause_prev_confirm = confirm_level;

    if (confirm_edge) {
        if (game->pause_selected == PAUSE_OPTION_QUIT) {
            return G_STATE_QUIT_NOW;
        }
        if (pause_menu_apply_option(game, map, game->pause_selected) != 0) {
            /* A WARP row whose level could not be read has nothing left to show. */
            return G_STATE_QUIT_NOW;
        }
    }

    /*
     * Redrawn in full every call, exactly like every other state: the
     * streaming texture behind g_pixels is not guaranteed to keep what was
     * last drawn into it between locks, so drawing only the box on top of an
     * assumed-frozen frame could show whatever an old, different frame left
     * in that particular buffer.
     */
    clear_screen();
    draw_scrollable_area(game, map);
    draw_level_frame(game);
    /* A WARP jump swaps the corridor for a regular level, which isn't clipped to 320 pixels. */
    if (is_warp && !game->pause_level_changed) {
        clear_screen_sides();
    }
    draw_pause_menu(game);
    return stay_state;
}

static void unload_assets(assets_t *assets) {
    for (int i = 0; i < 1000; i++) {
        if (assets->imgdata[i] != NULL) {
            SDL_DestroySurface(assets->imgdata[i]);
            assets->imgdata[i] = NULL;
        }
    }
}

/*
 * Makes the black background of a sprite transparent. The background always
 * reaches the border of the tile, while black inside the art (an outline, a
 * detail) is enclosed, so only the black reachable from the border is cleared.
 */
static void key_out_black_background(SDL_Surface *surface) {
    int w;
    int h;
    int pitch;
    uint32_t *pixels;
    int *stack;
    int top = 0;

    if (surface == NULL || surface->w < 1 || surface->h < 1) {
        return;
    }

    w = surface->w;
    h = surface->h;
    pixels = (uint32_t *)surface->pixels;
    pitch = surface->pitch / (int)sizeof(uint32_t);
    stack = malloc(sizeof(int) * (size_t)w * (size_t)h);
    if (stack == NULL) {
        return;
    }

/* Black is R=G=B=0 in RGBA8888, and the alpha byte is the low one. */
#define PUSH_BLACK(i) do {                                              \
        if ((pixels[(i)] >> 8) == 0 && (pixels[(i)] & 0xFF) != 0) {     \
            pixels[(i)] &= 0xFFFFFF00;                                  \
            stack[top++] = (i);                                         \
        }                                                               \
    } while (0)

    for (int x = 0; x < w; x++) {
        PUSH_BLACK(x);
        PUSH_BLACK((h - 1) * pitch + x);
    }
    for (int y = 0; y < h; y++) {
        PUSH_BLACK(y * pitch);
        PUSH_BLACK(y * pitch + (w - 1));
    }

    while (top > 0) {
        int i = stack[--top];
        int y = i / pitch;
        int x = i - y * pitch;

        if (x > 0) {
            PUSH_BLACK(i - 1);
        }
        if (x < w - 1) {
            PUSH_BLACK(i + 1);
        }
        if (y > 0) {
            PUSH_BLACK(i - pitch);
        }
        if (y < h - 1) {
            PUSH_BLACK(i + pitch);
        }
    }

#undef PUSH_BLACK
    free(stack);
}

/*
 * Loads one artwork set. The EGA and CGA sets carry only what the original drew
 * in those modes, numbered and sized like their VGA twins (see
 * scripts/extract-tiles.py); every tile they do not have, the font and the
 * popup box among them, comes from res/tiles. Returns how many tiles loaded.
 */
static int load_asset_set(assets_t *assets, const char *dir) {
    char fname[64];
    int loaded = 0;

    for (int i = 0; i < 1000; i++) {
        SDL_Surface *surface;

        snprintf(fname, sizeof(fname), "res/%s/tile%u.bmp", dir, i);
        /* A missing file loads as NULL, so no separate existence check is needed. */
        surface = SDL_LoadBMP(fname);
        if (surface == NULL && strcmp(dir, "tiles") != 0) {
            snprintf(fname, sizeof(fname), "res/tiles/tile%u.bmp", i);
            surface = SDL_LoadBMP(fname);
        }
        if (surface != NULL) {
            assets->imgdata[i] = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA8888);
            /*
             * Monsters, plasma and the bullet ship as 24 bit BMPs with no
             * alpha channel, so their black background would be drawn
             * opaque on top of the level. Only those are keyed out, the
             * level tiles and the HUD bars are meant to be opaque.
             */
            if (!SDL_ISPIXELFORMAT_ALPHA(surface->format) &&
                    i >= SPRITE_IDX_MONSTER_SPIDER1 && i <= SPRITE_IDX_BULLET_LEFT) {
                key_out_black_background(assets->imgdata[i]);
            }
            SDL_DestroySurface(surface);
            loaded++;
        }
    }
    return loaded;
}

static int load_assets(void) {
    int loaded = 0;

    for (int mode = 0; mode < VIDEO_MODE_COUNT; mode++) {
        g_asset_sets[mode] = calloc(1, sizeof(struct game_assets));
        if (mode == VIDEO_MODE_VGA) {
            loaded = load_asset_set(g_asset_sets[mode], g_video_mode_dirs[mode]);
        } else {
            load_asset_set(g_asset_sets[mode], g_video_mode_dirs[mode]);
        }
    }
    g_assets = g_asset_sets[g_config.video_mode];

    for (size_t i = 0; i < sizeof(blended_sprites) / sizeof(blended_sprites[0]); i++) {
        g_blended[blended_sprites[i]] = 1;
    }

    /*
     * Nothing loaded means the artwork is not next to the binary. Fail with a
     * message instead of drawing with no tiles at all.
     */
    if (loaded == 0) {
        printf("Could not find the game assets in 'res/tiles'. \n");
        printf("The 'res' directory has to sit next to the executable. \n");
        for (int mode = 0; mode < VIDEO_MODE_COUNT; mode++) {
            unload_assets(g_asset_sets[mode]);
            free(g_asset_sets[mode]);
            g_asset_sets[mode] = NULL;
        }
        g_assets = NULL;
        return -1;
    }

    return 0;
}

/*
 * Set game and monster properties to default values
 */
static void init_game(game_context_t *game) {
    game->lives = GAME_START_LIVES;
    game->score = 0;

    game->scroll_offset = 0;
    game->scroll_remaining = 0;

    game->bullet = NULL;
    game->in_warp = WARP_NONE;
    game->level = 1;
    game->level_columns = TILEMAP_WIDTH;
    game->view_columns = TILEMAP_WIDTH;
    game->level_secret_state = SECRET_LEVEL_NOT_VISITED;

    tile_create_flashing_cursor(&game->flashing_cursor, 224, 96);
    tile_create_bottom_separator(&game->bottom_separator, 0, DISPLAY_SCENE_BOTTOM);
    /* The 4 pixel separator plus a 1 pixel gap sit at the bottom of the top bar. */
    tile_create_top_separator(&game->top_separator, 0, DISPLAY_SCENE_TOP - 5);
    tile_create_grail_banner(&game->grail_banner, 70, 183);
    tile_create_gun_banner(&game->gun_banner, 240, 170);

    for (int i = 0; i < MAX_MONSTERS; i++) {
        game->monsters[i] = NULL;
    }
}

/* The desktop's usual full screen shortcut: Command on macOS, Alt elsewhere. */
#if defined(__APPLE__)
#define TOGGLE_FULLSCREEN_MOD SDL_KMOD_GUI
#else
#define TOGGLE_FULLSCREEN_MOD SDL_KMOD_ALT
#endif

/*
 * A window created full screen has no windowed geometry for SDL to go back to,
 * so one is picked here. The window stays resizable in both modes.
 */
static void toggle_fullscreen(void) {
    if ((SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0) {
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowSize(g_window, DISPLAY_BASE_WIDTH * 3, DISPLAY_HEIGHT * 3);
        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        g_config.fullscreen = 0;
    } else {
        SDL_SetWindowFullscreen(g_window, true);
        g_config.fullscreen = 1;
    }
    /* Remembered here rather than by the caller: the keyboard shortcut does this too. */
    config_save(&g_config);
    SDL_SyncWindow(g_window);
}

/*
 * The SCALING row and the F5 shortcut both come through here, so the settings
 * file follows whichever one moved it. The display picks the new mode up at the
 * next display_sync().
 */
static void toggle_scale_mode(void) {
    g_config.scaling = (g_config.scaling + 1) % DISPLAY_SCALE_COUNT;
    display_set_scale_mode(g_config.scaling);
    config_save(&g_config);
}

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

static void gamepad_open(void) {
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
static void gamepad_rumble(uint16_t low, uint16_t high, uint32_t ms) {
    if (g_gamepad == NULL || !g_config.rumble) {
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
        gamepad_open();

    } else if (event->type == SDL_EVENT_GAMEPAD_REMOVED) {
        if (g_gamepad != NULL && SDL_GetGamepadID(g_gamepad) == event->gdevice.which) {
            SDL_CloseGamepad(g_gamepad);
            g_gamepad = NULL;
        }
        gamepad_open();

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
static int key_action_held(const bool *keystate, int action) {
    for (int i = 0; i < KEYS_PER_ACTION; i++) {
        int scancode = g_config.keys[action][i];

        if (scancode > SDL_SCANCODE_UNKNOWN && scancode < SDL_SCANCODE_COUNT && keystate[scancode]) {
            return 1;
        }
    }
    return 0;
}

/* Whether `scancode` is one of the keys bound to `action`. */
static int key_action_is(SDL_Scancode scancode, int action) {
    for (int i = 0; i < KEYS_PER_ACTION; i++) {
        if (g_config.keys[action][i] != SDL_SCANCODE_UNKNOWN &&
                g_config.keys[action][i] == (int)scancode) {
            return 1;
        }
    }
    return 0;
}

static void get_keys(keys_state_t* state) {
    SDL_Event event;

    /*
     * The keys config.ini binds, WASD and the arrows unless it says otherwise:
     * up jumps, down climbs down, the space bar shoots and Ctrl does too.
     */
    const bool *keystate = SDL_GetKeyboardState(NULL);
    state->right      = key_action_held(keystate, KEY_ACTION_RIGHT);
    state->left       = key_action_held(keystate, KEY_ACTION_LEFT);
    state->jump       = key_action_held(keystate, KEY_ACTION_UP);
    state->down       = key_action_held(keystate, KEY_ACTION_DOWN);
    state->escape     = (keystate[SDL_SCANCODE_ESCAPE] != 0) ? 1 : 0;
    state->fire       = key_action_held(keystate, KEY_ACTION_FIRE);
    state->jetpack_held = key_action_held(keystate, KEY_ACTION_JETPACK);
    state->space      = (keystate[SDL_SCANCODE_SPACE] != 0) ? 1 : 0;
    state->key_y      = (keystate[SDL_SCANCODE_Y] != 0) ? 1 : 0;
    state->key_n      = (keystate[SDL_SCANCODE_N] != 0) ? 1 : 0;
    /*
     * Up without jumping, see keys_state_t: the pause menu points its cursor
     * with it too, so the up keys move it there without also being read as jump.
     */
    state->climb_up   = key_action_held(keystate, KEY_ACTION_UP);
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
            if (key_action_is(event.key.scancode, KEY_ACTION_JETPACK) && is_repeat == 0) {
                state->jetpack = 1;
            }
            if (event.key.scancode == SDL_SCANCODE_RETURN && is_repeat == 0) {
                if ((event.key.mod & TOGGLE_FULLSCREEN_MOD) != 0) {
                    toggle_fullscreen();
                } else {
                    state->enter = 1;
                }
            }
            if (event.key.scancode == SDL_SCANCODE_F5 && is_repeat == 0) {
                toggle_scale_mode();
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

/*
 * Basically this function should return 1 if any keyboard key is pressed, however for now it is only
 * counting known keys
 */
static int is_any_key_pressed(keys_state_t* key_state) {
    if (key_state->right || key_state->left || key_state->space || key_state->down || key_state->jump ||
            key_state->fire) {
        return 1;
    }
    return 0;
}

/*
 * Frame pacing.
 *
 * The game logic is a fixed 14 ms step: every movement, animation, timer and
 * monster tick advances exactly once per step, so the step length IS the game
 * speed and it must not follow the display.
 *
 * The picture runs on a clock of its own: one frame per refresh of the screen
 * the window is on, presented on the vertical blank. The rate is asked of the
 * display rather than pinned to 60, because with vsync on the two have to
 * agree. SDL_RenderPresent() returns at the blank, so a budget built from the
 * panel's own rate lines the frames up with it, while a budget that is a
 * multiple and a half of it hands out frames that are alternately one blank and
 * two blanks long: a 16.6 ms budget on a 90 Hz panel (the Steam Deck OLED)
 * still averages 60 fps, but every second frame stays up twice as long as the
 * one before it, and that unevenness is what the eye picks up in a scroll. A
 * display that will not say what it runs at gets 60 Hz out of
 * display_frame_period_ns(), and then the sleep alone is what bounds the frames.
 *
 * The two clocks are kept apart by an accumulator. Each frame adds the time it
 * really took to the logic clock and spends it in whole 14 ms steps, so a frame
 * runs however many steps have come due: a frame that came early runs none and
 * leaves the time in the accumulator, a 40 ms frame runs the 2 steps it owes
 * plus whatever was left over. The game therefore advances at the very same
 * 1000/14 steps per second it always did, whatever the frame rate is, and no
 * time is invented or lost because only whole steps are ever taken out of the
 * accumulator.
 */
#define LOGIC_STEP_NS   ((int64_t)14 * 1000000)   /* the 14 ms tick, unchanged */
#define LOGIC_MAX_STEPS 5                         /* catch-up bound, 70 ms of logic */
/*
 * The budget is aimed a shade under one refresh, about 1.6%, and the direction
 * is the whole point. Our idea of the refresh period is never exactly the
 * panel's: SDL may report a rounded 60 for a 59.94 Hz mode, and the clock this
 * loop reads drifts against the one the panel scans out on. Aim a hair long and
 * the loop asks for a frame just after each blank has gone by, drifts further
 * every frame, and once the gap grows past what is left to draw in it drops a
 * frame and starts over - a hitch every few seconds. Aim a hair short and the
 * loop is always already late for its own budget, never sleeps, and vsync alone
 * decides when the frame goes out, which is what we want it to do.
 */
#define FRAME_BUDGET_MARGIN(period) ((period) / 64)

typedef struct frame_pacer_struct {
    uint64_t frame_begin;   /* when the current frame started                  */
    uint64_t next_frame;    /* earliest moment the next frame may be drawn     */
    uint64_t frame_period;  /* the frame budget: one refresh, less the margin  */
    int64_t  accumulator;   /* nanoseconds owed to the logic clock             */
} frame_pacer_t;

/*
 * The FPS LIMIT pause menu option overrides the budget with a fixed period,
 * except REFRESH (its default) and UNLIMITED, which keep pacing off the
 * display: REFRESH is one refresh of the screen the window is on, less the
 * margin above, and UNLIMITED is no budget at all - the loop never sleeps and
 * only vsync, if it's on, still paces the frames.
 */
static uint64_t pacer_budget_ns(void) {
    uint64_t period;

    switch (g_config.fps_limit) {
    case 0: return (uint64_t)SDL_NS_PER_SECOND / 30;
    case 1: return (uint64_t)SDL_NS_PER_SECOND / 60;
    case 2: return (uint64_t)SDL_NS_PER_SECOND / 120;
    case FPS_LIMIT_UNLIMITED_INDEX: return 0;
    default:
        period = display_frame_period_ns();
        return period - FRAME_BUDGET_MARGIN(period);
    }
}

static void pacer_init(frame_pacer_t *pacer) {
    pacer->frame_begin = SDL_GetTicksNS();
    pacer->next_frame = pacer->frame_begin;
    pacer->frame_period = pacer_budget_ns();
    pacer->accumulator = 0;
}

/*
 * Opens a frame: sleeps until the display is ready for another one and returns
 * how many 14 ms logic steps that frame has to run before it draws.
 *
 * The wait is an SDL_DelayNS(), never a spin, so a frame with nothing to do
 * gives the CPU back instead of burning a battery. It is also the fallback and
 * not the main event: with the budget a shade under one refresh the loop is
 * always already past it, so this sleep does nothing and vsync inside
 * SDL_RenderPresent() is what the frames line up on. It is what paces the game
 * when vsync could not be turned on. Either way the time both of them spend is
 * measured here and handed to the logic clock, so neither changes the game
 * speed.
 *
 * The step count is clamped to LOGIC_MAX_STEPS and the rest of the accumulator
 * is dropped with it: after a dragged window, a suspended machine or a
 * breakpoint the game skips the time it could not keep up with instead of
 * spiralling into a catch-up storm it would never come out of.
 */
static int pacer_begin_frame(frame_pacer_t *pacer) {
    uint64_t now = SDL_GetTicksNS();
    int steps;

    if (now < pacer->next_frame) {
        SDL_DelayNS(pacer->next_frame - now);
        now = SDL_GetTicksNS();
    }

    /* The window may have been dragged onto a screen with another refresh rate. */
    pacer->frame_period = pacer_budget_ns();

    pacer->next_frame += pacer->frame_period;
    if (pacer->next_frame < now) {
        /* The frame overran its budget; line the ceiling back up with now. */
        pacer->next_frame = now + pacer->frame_period;
    }

    pacer->accumulator += (int64_t)(now - pacer->frame_begin);
    pacer->frame_begin = now;

    steps = (int)(pacer->accumulator / LOGIC_STEP_NS);
    if (steps > LOGIC_MAX_STEPS) {
        steps = LOGIC_MAX_STEPS;
        pacer->accumulator = 0;
    } else {
        pacer->accumulator -= (int64_t)steps * LOGIC_STEP_NS;
    }

    return steps;
}

/*
 * Shows the intro until the player starts the game. Returns 0 when the player
 * quit or closed the window, so the caller can shut the game down.
 */
static int start_intro(void) {
    int32_t intro_should_finish = 0;
    int attract_steps = 0;
    frame_pacer_t pacer;

    keys_state_t key_state = {0};
    // Clear screen
    SDL_SetRenderDrawColor(g_renderer, 0x00, 0x00, 0x00, 0xFF);
    SDL_RenderClear(g_renderer);

    // This will consume all keys waiting prior such as the enter starting the game
    get_keys(&key_state);
    get_keys(&key_state);
    get_keys(&key_state);

    /* A close requested while those ran still has to end the game. */
    if (key_state.quit) {
        return INTRO_QUIT;
    }
    memset(&key_state, 0x00, sizeof(keys_state_t));

    tile_t block[41];

    tile_create_intro_banner(&block[0], 103, 0);
    tile_create_block(&block[1], SPRITE_IDX_DIRT, 80, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[2], SPRITE_IDX_DIRT, 112, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[3], SPRITE_IDX_DIRT, 128, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[4], SPRITE_IDX_DIRT, 144, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[5], SPRITE_IDX_DIRT, 160, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[6], SPRITE_IDX_DIRT, 192, 64, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[7], SPRITE_IDX_DIRT, 224, 64, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[8], SPRITE_IDX_DIRT, 80, 80, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[9], SPRITE_IDX_DIRT, 112, 80, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[10], SPRITE_IDX_CROWN, 128, 80, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[11], SPRITE_IDX_DIRT, 224, 80, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[12], SPRITE_IDX_DIRT, 80, 96, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[13], SPRITE_IDX_DIRT, 112, 96, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[14], SPRITE_IDX_DIRT, 160, 96, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[15], SPRITE_IDX_DIRT, 176, 96, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[16], SPRITE_IDX_DIRT, 192, 96, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[17], SPRITE_IDX_DIRT, 224, 96, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[18], SPRITE_IDX_DIRT, 80, 112, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[19], SPRITE_IDX_DIRT, 112, 112, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[20], SPRITE_IDX_CROWN, 208, 112, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[21], SPRITE_IDX_DIRT, 224, 112, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[22], SPRITE_IDX_DIRT, 80, 128, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[23], SPRITE_IDX_DIRT, 112, 128, TILE_SIZE, TILE_SIZE);
    tile_create_intro_fire(&block[24], 128, 128);
    tile_create_block(&block[25], SPRITE_IDX_DIRT, 144, 128, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[26], SPRITE_IDX_DIRT, 160, 128, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[27], SPRITE_IDX_DIRT, 176, 128, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[28], SPRITE_IDX_DIRT, 224, 128, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[29], SPRITE_IDX_DIRT, 80, 144, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[30], SPRITE_IDX_DIRT, 224, 144, TILE_SIZE, TILE_SIZE);

    tile_create_block(&block[31], SPRITE_IDX_DIRT, 80, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[32], SPRITE_IDX_DIRT, 96, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[33], SPRITE_IDX_DIRT, 112, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[34], SPRITE_IDX_DIRT, 128, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[35], SPRITE_IDX_DIRT, 144, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[36], SPRITE_IDX_DIRT, 160, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[37], SPRITE_IDX_DIRT, 176, 160, TILE_SIZE, TILE_SIZE);
    tile_create_block(&block[38], SPRITE_IDX_DIRT, 192, 160, TILE_SIZE, TILE_SIZE);
    tile_create_intro_fire(&block[39], 208, 160);
    tile_create_block(&block[40], SPRITE_IDX_DIRT, 224, 160, TILE_SIZE, TILE_SIZE);

    pacer_init(&pacer);

    while (!intro_should_finish) {
        int steps = pacer_begin_frame(&pacer);

        if (steps == 0) {
            /*
             * The screen refreshes faster than the 14 ms step and none came
             * due, so nothing has moved and there is no new picture to put up.
             * Sending the same one again would buy a blit and a wait for the
             * blank and change nothing on the screen, so the frame is dropped
             * and the window keeps what it already shows.
             */
            continue;
        }

        SDL_SetRenderDrawColor(g_renderer, 0x00, 0x00, 0x00, 0xFF);
        SDL_RenderClear(g_renderer);
        /* Picks up window resizes and aspect-ratio changes before anything is drawn. */
        display_sync();

        g_pixels = display_lock(&g_pixels_pitch);
        if (g_pixels == NULL) {
            return INTRO_QUIT;
        }

        /*
         * One get_keys() per logic step, exactly as before: the one shot flags
         * (jetpack, enter) come out of the event queue, so a single J or Enter
         * is only ever seen by the one step that polled its event.
         */
        for (int step = 0; step < steps; step++) {
            get_keys(&key_state);

            /*
             * Enter, space, Escape or any of the pad's face buttons starts the
             * game - Escape and Start (which raises escape too) are not "quit"
             * here, only closing the window is.
             */
            if (key_state.enter || key_state.space || key_state.jump ||
                    key_state.fire || key_state.jetpack || key_state.escape) {
                intro_should_finish = 1;

            /* The window was closed: leave so the game can shut down. */
            } else if (key_state.quit) {
                display_unlock();
                return INTRO_QUIT;

            /* Nobody pressed anything for long enough: the attract mode. */
            } else if (++attract_steps >= INTRO_ATTRACT_STEPS) {
                display_unlock();
                return INTRO_DEMO;
            }

            /*
             * The picture is the state before the last tick, which is the order
             * the tiles were drawn in when the loop drew once per step; the
             * steps before it only advance the animation.
             */
            if (step == (steps - 1)) {
                clear_screen();

                // Draw all tiles
                for (int idx = 0; idx < 41; idx++) {
                    draw_tile_centered(&block[idx]);
                }

                draw_text_line_centered("BY JOHN ROMERO", 50);
                draw_text_line_centered("(C) 1990 SOFTDISK, INC.", 57);
                draw_text_line_centered("MODERNIZED BY VITOR MACHADO", 184);
            }

            for (int idx = 0; idx < 41; idx++) {
                block[idx].tick(&block[idx]);
            }
        }

        display_unlock();
        display_present();
    }

    return INTRO_START;
}

static void clear_monsters(game_context_t *game) {
    for (int i = 0; i < MAX_MONSTERS; i++) {
        monster_destroy(game->monsters[i]);
        game->monsters[i] = NULL;
    }
}

static void clear_map(tile_t *map) {
    for (int i = 0; i < TILEMAP_WIDTH * TILEMAP_HEIGHT; i++) {
        map[i].sprites[0] = 0;
        map[i].sprites[1] = 0;
        map[i].mod = 0;
        map[i].x = 0;
        map[i].y = 0;
    }
}

static int game_warp_popup(game_context_t *game, tile_t *map, keys_state_t *keys) {
    return game_pause_menu(game, map, keys, G_STATE_WARP_POPUP, G_STATE_WARP, 1);
}

static int game_popup_routine(game_context_t *game, tile_t *map, keys_state_t *keys) {
    return game_pause_menu(game, map, keys, G_STATE_LEVEL_POPUP, G_STATE_LEVEL, 0);
}

/*
 * When dave nears screen edge and there is more tiles in that edge, we will scroll the screen
 * to make new screen visible under the assumption usually the player moving to one direction.
 *
 *  offset = 0                             offset = 0 + delta
 *  +-------------------+                 +--------------------+
 *  |        1          .                 .           2        |
 *  |                   .                 .                    |
 *  |              DAVE .      ---->      . DAVE               |
 *  |                   .                 .                    |
 *  +-------------------+                 +--------------------+
 */
static int game_adjust_scroll_to_dave(game_context_t *game) {
    int screen_width = display_width();

    /* SMOOTH never stops the game to slide: game_follow_dave() moves the view every step. */
    if (g_config.scrolling == SCROLLING_SMOOTH) {
        return 0;
    }
    /*
     * Last column the viewport may start at, so that it never scrolls past the
     * end of the level. The wider the screen the more columns are on it, and
     * the window can be resized while playing, so it is recomputed every frame.
     */
    int max_offset = (int)game->level_columns - display_columns();

    if (max_offset < 0) {
        max_offset = 0;
    }
    if (game->scroll_offset > max_offset) {
        game->scroll_offset = max_offset;
    }

    /* Here we still have scrolling to do so we just scroll the screen a bit */
    if (game->scroll_remaining != 0) {
        if (game->scroll_remaining > 0) {
            game->scroll_remaining--;
            game->scroll_offset++;
        } else if (game->scroll_remaining < 0) {
            game->scroll_remaining++;
            game->scroll_offset--;
        }
        return 1;
    }
    /*
     * If we got here we have no previous scrolling in progress and we need to caluclate 
     * and decide if any scrolling is needed. 
     */
    else {
        int delta = (game->dave->tile->x - (game->scroll_offset * 16));
        if (delta > screen_width - (16 + 16 + 8) && game->scroll_offset < max_offset) {
            if ((max_offset -  game->scroll_offset) < 15) {
                game->scroll_remaining = (max_offset - game->scroll_offset);
            } else {
                game->scroll_remaining = 15;
            }
            return 1;

        } else if (delta < (16 + 14) && game->scroll_offset > 0) {
            if (game->scroll_offset < 15) {
                game->scroll_remaining = (0 - game->scroll_offset);
            } else {
                game->scroll_remaining = -15;
            }
            return 1;
        } else {
            return 0;
        }
    }
}

/*
 * SCROLLING SMOOTH: Dave may move this far either side of the middle of the
 * screen before the view moves with him, so turning around or a small step
 * back does not shake the picture.
 */
#define SMOOTH_DEAD_ZONE 16
/*
 * The most the view moves in one step while it catches up, after the row was
 * switched in the pause menu: faster than Dave's 2 pixels, so he cannot outrun
 * it, and slow enough to be seen sliding rather than jumping.
 */
#define SMOOTH_CATCH_UP 4

/*
 * Moves the SMOOTH view so Dave is back inside the dead zone around the middle
 * of the screen, never past either end of the level. With snap it goes there
 * at once (a level start or a respawn), otherwise at most SMOOTH_CATCH_UP.
 */
static void game_follow_dave(game_context_t *game, int snap) {
    int screen_width = display_width();
    int max_x = (int)game->level_columns * TILE_SIZE - screen_width;
    int centre = game->dave->tile->x + (TILE_SIZE / 2);
    int view_x = (int)game->view_px;
    int wanted = view_x;

    if (centre - view_x < (screen_width / 2) - SMOOTH_DEAD_ZONE) {
        wanted = centre - ((screen_width / 2) - SMOOTH_DEAD_ZONE);
    } else if (centre - view_x > (screen_width / 2) + SMOOTH_DEAD_ZONE) {
        wanted = centre - ((screen_width / 2) + SMOOTH_DEAD_ZONE);
    }
    if (wanted > max_x) {
        wanted = max_x;
    }
    if (wanted < 0) {
        wanted = 0;
    }
    if (!snap) {
        if (wanted > view_x + SMOOTH_CATCH_UP) {
            wanted = view_x + SMOOTH_CATCH_UP;
        } else if (wanted < view_x - SMOOTH_CATCH_UP) {
            wanted = view_x - SMOOTH_CATCH_UP;
        }
    }
    game->view_px = wanted;
}

static void game_set_scroll_to_dave(game_context_t *game) {
    if (g_config.scrolling == SCROLLING_SMOOTH) {
        game_follow_dave(game, 1);
        return;
    }
    while (game_adjust_scroll_to_dave(game) != 0) {};
}

/* Points earned while an assist is on are cut to a half, a third or a quarter. */
static void game_add_score(game_context_t *game, int value) {
    game->score = game->score + (uint64_t)(value / (g_assist + 1));
}

static void game_do_map(tile_t *map) {
    for (int i = 0; i < TILEMAP_WIDTH * TILEMAP_HEIGHT; i++) {
        if (map[i].sprites[0] != 0) {
            map[i].tick(&map[i]);
        }
    }
}

static void game_do_plasmas(game_context_t *game, tile_t *map) {
    for (int i = 0; i < MAX_MONSTERS; i++) {
        if (game->monsters[i] != NULL) {
            if (game->monsters[i]->plasma != NULL) {
                if (game->monsters[i]->plasma->is_dead(game->monsters[i]->plasma)) {
                    plasma_destroy(game->monsters[i]->plasma);
                    game->monsters[i]->plasma = NULL;
                } else {
                    /*
                     * The range is measured from where it was fired, like the
                     * original 320 pixel view did, so a wider viewport does not
                     * make a plasma travel further.
                     */
                    int reach = DISPLAY_BASE_WIDTH + 80;
                    plasma_t *plasma = game->monsters[i]->plasma;
                    plasma->tick(plasma, map, plasma->spawn_x - reach, plasma->spawn_x + reach);
                }
            }
        }
    }
}

static void game_do_bullets(game_context_t *game, tile_t *map, keys_state_t *keys) {
    if (game->bullet != NULL) {
        /* Same as the plasma: the bullet's range is the original one. */
        int reach = DISPLAY_BASE_WIDTH;
        game->bullet->tick(game->bullet, map,
            game->bullet->spawn_x - reach, game->bullet->spawn_x + reach);

        if (game->bullet->is_dead(game->bullet)) {
            bullet_destroy(game->bullet);
            game->bullet = NULL;
        }
    } else {
        /* A Dave that is exploding (BURNING) or already gone cannot shoot. */
        if (keys->fire && game->dave->has_gun &&
            game->dave->state != DAVE_STATE_BURNING && game->dave->state != DAVE_STATE_DEAD) {
            if (game->dave->face_direction == DAVE_DIRECTION_LEFT ||
                game->dave->face_direction == DAVE_DIRECTION_FRONTL) {
                game->bullet = bullet_create_left(game->dave->tile->x - 8, game->dave->tile->y + 8);
            } else if (game->dave->face_direction == DAVE_DIRECTION_RIGHT ||
                game->dave->face_direction == DAVE_DIRECTION_FRONTR) {
                game->bullet = bullet_create_right(game->dave->tile->x + 8, game->dave->tile->y + 8);
            }
        }
    }
}

static void draw_level_frame(game_context_t *game) {
    clear_screen_band(0, game->top_separator.y);
    render_tile_idx_row(game->bottom_separator.sprites[0], game->bottom_separator.y);
    render_tile_idx_row(game->top_separator.sprites[0], game->top_separator.y);
    if (game->dave->has_trophy) {
        game->grail_banner.x = 70 + display_center_offset();
        draw_tile(&game->grail_banner);
    }
    if (game->dave->has_gun) {
        game->gun_banner.x = 240 + display_right_offset();
        draw_tile(&game->gun_banner);
    }
    if (game->dave->jetpack_bars > 0) {
        draw_jetpack(game->dave->jetpack_bars);
    }
    draw_score(game->score);
    draw_level_number(game->level);
    draw_lives(game->lives);
}

/*
 * tile collision box calculation:
 *                 ex. collision box inside sprite                 ex. collision box bigger than sprite
 * y              +---------------------------+          y        +------------------------+
 *                |                           |                   |                        |
 * y+dy           |   +------------+          |          y+dy     |  +---------------------------+
 *                |   |            |          |                   |  |                     |     |
 *                |   |            |          |    or             |  |                     |     |
 *                |   |            |          |                   |  |                     |     |
 * (y+dy)+(h+dh)  |   +------------+          |                   |  |                     |     |
 *                |                           |                   |  |                     |     |
 * y+h            +---------------------------+          y+h      +--|---------------------+     |
 *                                                                   |                           |
 *                                                 (y+dy)+(h+dh)     +---------------------------+
 *
 *                x  x+dx    (x+dx)+(w+dw)     x+w                x  x+dx               x+w  (x+dx)+(w+dw)
 *
 */
static int collision_detect(tile_t *tile1, tile_t *tile2) {
    int box1_x = tile1->x + tile1->collision_dx;
    int box1_y = tile1->y + tile1->collision_dy;
    int box1_w = tile1->width + tile1->collision_dw;
    int box1_h = tile1->height + tile1->collision_dh;

    int box2_x = tile2->x + tile2->collision_dx;
    int box2_y = tile2->y + tile2->collision_dy;
    int box2_w = tile2->width + tile2->collision_dw;
    int box2_h = tile2->height + tile2->collision_dh;

    if (box1_x < box2_x + box2_w &&
        box1_x + box1_w > box2_x &&
        box1_y < box2_y + box2_h &&
        box1_y + box1_h > box2_y) {
        return 1;
    }

    return 0;
}

/*
 * Game loop routing while user didn't press any key after level started,
 * screen will be same as game_level, however dave will blink and monsters freeze.
 */
static int game_level_blinking(game_context_t *game, tile_t *map, keys_state_t *keys) {
    dave_t *dave = game->dave;

    // blinking_timer makes sure:
    // [1, 10] - blinking (cannot interrupt)
    // [11,20] - visible
    // [21,31] - blinking
    // [32 --> 11] -> ringed to 11
    game->blinking_timer++;
    if (game->blinking_timer >= 32) {
        game->blinking_timer = 11;
    }

    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    if (game_wants_pause(game, keys)) {
        g_soundfx->stop(g_soundfx);
        pause_menu_open(game);
        return G_STATE_LEVEL_POPUP;
    }

    /* A demo's first frame is the first frame of the level, as in the original. */
    if (g_demo_active) {
        return G_STATE_LEVEL;
    }

    // Minimal time for blinking, to avoid releasing dave due to any keys still
    // pressed from intro menu or previous round
    if (game->blinking_timer >= 10) {
        if (is_any_key_pressed(keys)) {
            return G_STATE_LEVEL;
        }
    }

    game_do_map(map);

    clear_screen();
    draw_map(game, map);
    draw_monsters_offset(game->monsters, game_view_x(game));
    if (game->blinking_timer >= 11 && game->blinking_timer <= 20) {
        draw_dave_offset(dave, game_view_x(game));
    }
    draw_level_frame(game);

    return G_STATE_LEVEL_BLINKING;
}


/*
 * Levels whose chunk also stores a warp zone (a bonus area reached by going
 * off the edge of the level): level5_secret.ddt and friends.
 */
static int game_level_has_secret(int level) {
    if (level == 5 || level == 8 || level == 9 || level == 10) {
        return 1;
    }
    return 0;
}

/*
 * Where a warp zone hands Dave back when its door is reached. Taken from the
 * original: a warp drops him into the next level that has a warp zone, and
 * level 10's wraps around to level 3 (5->8, 8->9, 9->10, 10->3).
 */
static int game_warp_exit_level(int level) {
    switch (level) {
    case 5:
        return 8;
    case 8:
        return 9;
    case 9:
        return 10;
    case 10:
        return 3;
    default:
        return level + 1;
    }
}

/*
 * Ends the run, on the last life or after the ending, as the original does on
 * both: a score that beats a row of the table takes it and the player names it,
 * otherwise a lost run shows GAME OVER first; either way the table follows and
 * then the title screen. A score earned under an assist is marked in its row.
 */
static int game_end_run(game_context_t *game, int won) {
    int level = won ? HIGHSCORE_LEVEL_WON : (int)game->level;

    game->run_won = won;
    game->end_timer = 0;
    /* A demo's score is nobody's: its end only shows the table, as the original's. */
    if (g_demo_active) {
        game->highscore_row = -1;
        return G_STATE_HIGHSCORE_TABLE;
    }
    game->highscore_row = highscore_insert(&g_highscores, (uint32_t)game->score, level,
        g_assist != ASSIST_OFF);

    if (game->highscore_row >= 0) {
        game->highscore_name_length = 0;
        game->highscore_pick = 0;
        game->highscore_picking = 0;
        return G_STATE_HIGHSCORE_NAME;
    }
    return won ? G_STATE_HIGHSCORE_TABLE : G_STATE_GAMEOVER_BANNER;
}

static int game_level(game_context_t *game, tile_t *map, keys_state_t *keys) {
    dave_t *dave = game->dave;
    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    if (game_wants_pause(game, keys)) {
        g_soundfx->stop(g_soundfx);
        pause_menu_open(game);
        return G_STATE_LEVEL_POPUP;
    }


    // If we need to adjust screen by scrolling, just draw scene without progressing any game objects.
    if (game_adjust_scroll_to_dave(game)) {
        clear_screen();
        draw_scrollable_area(game, map);
        draw_level_frame(game);

        return G_STATE_LEVEL;
    }

    /*
     * A demo frame is read on the steps the game moves, as the original reads
     * one per pass of its main loop; the scroll above stands the game still,
     * and the demo with it.
     */
    if (g_demo_active) {
        demo_input_t input;
        int alive = !game->dave->on_fire &&
            game->dave->state != DAVE_STATE_BURNING && game->dave->state != DAVE_STATE_DEAD;

        if (!demo_next(&g_demo, alive, &input)) {
            return game_end_run(game, 0);
        }
        keys->left = input.left;
        keys->right = input.right;
        keys->jump = input.up;
        keys->climb_up = input.up;
        keys->down = input.down;
        keys->fire = input.fire;
        keys->jetpack = input.jetpack;
    } else if (g_recording) {
        /*
         * The frame goes in as held, and the buttons act the way the demo
         * will make them act on playback, so the recording replays exactly.
         * Up both jumps and climbs in a demo, so it does while recording too.
         */
        demo_input_t held;
        int alive = !game->dave->on_fire &&
            game->dave->state != DAVE_STATE_BURNING && game->dave->state != DAVE_STATE_DEAD;

        held.left = keys->left;
        held.right = keys->right;
        held.up = keys->jump || keys->climb_up;
        held.down = keys->down;
        held.fire = keys->fire;
        held.jetpack = keys->jetpack_held;
        demo_record_frame(&g_recorder, &held);
        keys->jump = held.up;
        keys->climb_up = held.up;
        keys->fire = demo_button(&g_record_fire_timer, held.fire, alive);
        keys->jetpack = demo_button(&g_record_jetpack_timer, held.jetpack, alive);
    }

    // Tick dave, monsters, and all block tiles in map
    game->dave->solid_hazards = (g_assist == ASSIST_GOD_MODE);
    game->dave->tick(game->dave, map, keys->left, keys->right, keys->jump, keys->climb_up, keys->down, keys->jetpack);
    /* After Dave moved and before anything is drawn, so he never lags the view by a step. */
    if (g_config.scrolling == SCROLLING_SMOOTH) {
        game_follow_dave(game, 0);
    }

    /* NO ENEMIES freezes the monsters and their plasma where they are, unseen. */
    if (g_assist != ASSIST_NO_ENEMIES) {
        monster_world_t world;

        world.dave_x = game->dave->tile->x;
        world.dave_alive = !game->dave->on_fire &&
            game->dave->state != DAVE_STATE_BURNING && game->dave->state != DAVE_STATE_DEAD;
        world.view_x = game_view_x(game);
        world.view_width = display_width();
        for (int i = 0; i < MAX_MONSTERS; i++) {
            if (game->monsters[i] != NULL) {
                game->monsters[i]->tick(game->monsters[i], &world);
            }
        }
    }

    game_do_map(map);
    if (g_assist != ASSIST_NO_ENEMIES) {
        game_do_plasmas(game, map);
    }
    game_do_bullets(game, map, keys);

    if (dave->is_dead(game->dave)) {
        if (g_assist != ASSIST_INFINITE_LIVES) {
            game->lives--;
        }
        game->dave->state = DAVE_STATE_STANDING;
        game->dave->jump_state = 0;
        game->dave->step_count = 0;
        game->dave->on_fire = 0;

        if (game->lives == 0) {
            return game_end_run(game, 0);
        }

        return G_STATE_LEVEL_START;
    }

    for (int idx = 0; idx < TILEMAP_WIDTH * TILEMAP_HEIGHT ; idx++) {
        if ((map[idx].sprites[0] != 0) &&
                collision_detect(game->dave->tile, &map[idx])) {

            if (map[idx].mod == LOOT) {
                game_add_score(game, map[idx].score_value);
                map[idx].sprites[0] = 0;
                map[idx].mod = 0;
                g_soundfx->play(g_soundfx, TUNE_TREASURE);

            } else if (map[idx].mod == TROPHY) {
                game->dave->has_trophy = 1;
                map[idx].mod = 0;
                map[idx].sprites[0] = 0;
                game_add_score(game, map[idx].score_value);
                g_soundfx->play(g_soundfx, TUNE_GOT_TROPHY);
                gamepad_rumble(0x3000, 0x6000, 150);

            } else if (map[idx].mod == GUN) {
                game->dave->has_gun = 1;
                map[idx].mod = 0;
                map[idx].sprites[0] = 0;
                game_add_score(game, map[idx].score_value);
                g_soundfx->play(g_soundfx, TUNE_GOT_SOMETHING);

            } else if (map[idx].mod == JETPACK) {
                game->dave->jetpack_bars = 900;
                map[idx].mod = 0;
                map[idx].sprites[0] = 0;
                g_soundfx->play(g_soundfx, TUNE_GOT_SOMETHING);

            } else if (map[idx].mod == DOOR) {
                if (game->dave->has_trophy) {
                    g_soundfx->play(g_soundfx, TUNE_NEXTLEVEL);
                    game->in_warp = WARP_RIGHT;
                    return G_STATE_WARP_START;
                }

            } else if (map[idx].mod == FIRE) {
                /* In GOD MODE fire is solid instead (see dave_is_solid()). */
                if (game->dave->on_fire != 1 && g_assist != ASSIST_GOD_MODE) {
                    game->dave->on_fire = 1;
                    g_soundfx->stop(g_soundfx);
                    g_soundfx->play(g_soundfx, TUNE_OUCH);
                }
            } else if (map[idx].mod == CLIMB) {
                game->dave->on_tree = 1;
            }
        }
    }

    // Checking secret level (warp down) condition (left side)
    if (game->dave->tile->x < 0) {
        if (game->level_secret_state == SECRET_LEVEL_NOT_VISITED &&
            game_level_has_secret(game->level)) {
            g_soundfx->stop(g_soundfx);
            game->in_warp = WARP_DOWN;
            return G_STATE_WARP_START;
        } else {
            game->dave->tile->x = 0;
        }
    }

    // Checking secret level (warp down) condition (right side)
    if (game->dave->tile->x > (16 * 99)) {
        if (game->level_secret_state == SECRET_LEVEL_NOT_VISITED &&
            game_level_has_secret(game->level)) {
            g_soundfx->stop(g_soundfx);
            game->in_warp = WARP_DOWN;
            return G_STATE_WARP_START;
        } else {
            game->dave->tile->x = (16 * 99);
        }
    }

    // In game mechanics when dave falls under the screen he will appear on top like a loop
    if (game->dave->tile->y > 200) {
        game->dave->tile->y = -20;
    }

    /*
     * Hidden monsters cannot be shot or touched, and in GOD MODE neither a
     * monster nor its plasma does anything to Dave: they go through him.
     */
    for (int idx = 0; idx < 5 && g_assist != ASSIST_NO_ENEMIES; idx++) {
        if (game->monsters[idx] != NULL) {
            if (game->bullet != NULL) {
                if (collision_detect(game->bullet->tile, game->monsters[idx]->tile)) {
                    if (game->monsters[idx]->on_fire != 1) {
                        bullet_destroy(game->bullet);
                        game->bullet = NULL;
                        game->monsters[idx]->on_fire = 1;
                        g_soundfx->stop(g_soundfx);
                        g_soundfx->play(g_soundfx, TUNE_EXPLOSION);
                    }
                }
            }

            if (g_assist != ASSIST_GOD_MODE &&
                    collision_detect(game->dave->tile, game->monsters[idx]->tile)) {
                if (game->monsters[idx]->is_alive(game->monsters[idx])) {
                    game->dave->on_fire = 1;
                    game->monsters[idx]->on_fire = 1;
                    g_soundfx->stop(g_soundfx);
                    g_soundfx->play(g_soundfx, TUNE_EXPLOSION);
                }
            }
        }
    }

    for (int idx = 0; idx < MAX_MONSTERS &&
            g_assist != ASSIST_NO_ENEMIES && g_assist != ASSIST_GOD_MODE; idx++) {
        if (game->monsters[idx] != NULL) {
            if (game->monsters[idx]->plasma != NULL) {
                if (collision_detect(game->dave->tile, game->monsters[idx]->plasma->tile)) {
                    plasma_destroy(game->monsters[idx]->plasma);
                    game->monsters[idx]->plasma = NULL;
                    game->dave->on_fire = 1;
                    g_soundfx->stop(g_soundfx);
                    g_soundfx->play(g_soundfx, TUNE_EXPLOSION);
                }
            }
        }
    }

    /*
     * Whatever set Dave alight (fire, a monster, a plasma), the pad feels it
     * once, on the step it happened.
     */
    if (game->dave->on_fire && !game->dave_was_on_fire) {
        gamepad_rumble(0xC000, 0xFFFF, 400);
    }
    game->dave_was_on_fire = game->dave->on_fire;

    clear_screen();
    draw_scrollable_area(game, map);
    draw_level_frame(game);

    return G_STATE_LEVEL;
}


static int game_warp(game_context_t *game, tile_t *map, keys_state_t *keys) {
    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    if (game_wants_pause(game, keys)) {
        pause_menu_open(game);
        return G_STATE_WARP_POPUP;
    }

    game->dave->mute = 1;
    if (game->dave->tile->y > 200) {
        game->level_secret_state = SECRET_LEVEL_ENTER;
        game->dave->mute = 0;
        return G_STATE_NONE;
    }

    /*
     * The warp corridor is authored for the original 320 pixel wide screen and
     * its level data is wider than that, so the walk is measured against the
     * original width and not against the viewport: on a wide window Dave used to
     * walk the whole level data instead of the length of the original screen,
     * which is a long wait once the corridor fits on screen in full. The
     * corridor's own right edge still ends the walk when that comes first.
     */
    if (game->dave->tile->x > (DISPLAY_BASE_WIDTH - 20) ||
            game->dave->tile->x > ((int)game->level_columns * TILE_SIZE) - 20) {
        if (game->level_secret_state == SECRET_LEVEL_ENTER) {
            /* A warp zone's door hands Dave back to a fixed level. */
            game->level = game_warp_exit_level((int)game->level);
        } else {
            game->level++;
        }
        game->level_secret_state = SECRET_LEVEL_NOT_VISITED;
        /* The last level's door rolls the ending instead of loading level 11. */
        if (game->level > TOTAL_LEVELS) {
            game->dave->mute = 0;
            return G_STATE_CONGRATS;
        }
        game->dave->mute = 0;
        return G_STATE_NONE;
    }

    if (game->in_warp == WARP_RIGHT) {
        game->dave->tick(game->dave, map, 0, 1, 0, 0, 0, 0);
    } else {
        game->dave->tick(game->dave, map, 0, 0, 0, 0, 0, 0);
    }
    game_do_map(map);

    clear_screen();
    draw_scrollable_area(game, map);
    draw_level_frame(game);
    /* Only the original 320 pixels of corridor are the picture. */
    clear_screen_sides();

    if (game->in_warp == WARP_DOWN) {
        tile_t warp_label;
        tile_t zone_label;

        tile_create_label_warp(&warp_label, 32 + display_center_offset(), 92);
        tile_create_label_zone(&zone_label, 200 + display_center_offset(), 92);
        draw_tile(&warp_label);
        draw_tile(&zone_label);
    } else if (game->level_secret_state != SECRET_LEVEL_ENTER) {
        /*
         * Only the corridor that follows a level's door carries the countdown.
         * The one that closes a warp zone has no banner: the warp is a detour,
         * not a level of its own, and the count would be wrong anyway.
         */
        draw_intermission_text(TOTAL_LEVELS - game->level);
    }

    return G_STATE_WARP;
}

/*
 * The original's monster table (UNPACKED_DAVE.EXE at 0x25b66, 80 bytes a level:
 * enabled, x, y, path offset and calmness, four of each) holds how calm each
 * monster is, which the .ddt files do not carry. Only the x and the calmness
 * are kept, by level; a monster loaded from a .ddt takes the calmness of the
 * entry nearest its x.
 */
typedef struct monster_calmness_struct {
    int x;
    int calmness;
} monster_calmness_t;

#define MONSTER_TABLE_SLOTS 4
static const monster_calmness_t g_monster_calmness[TOTAL_LEVELS][MONSTER_TABLE_SLOTS] = {
    { {0, 0} },                                              /* level 1  */
    { {0, 0} },                                              /* level 2  */
    { {951, 20}, {711, 20} },                                /* level 3  */
    { {515, 1} },                                            /* level 4  */
    { {240, 10}, {520, 10}, {788, 10}, {1472, 10} },         /* level 5  */
    { {158, 10}, {457, 10}, {694, 10}, {662, 10} },          /* level 6  */
    { {76, 25}, {259, 8}, {743, 8}, {855, 1} },              /* level 7  */
    { {846, 5}, {1136, 2}, {1350, 2} },                      /* level 8  */
    { {563, 20}, {709, 10}, {788, 5}, {1102, 10} },          /* level 9  */
    { {709, 20}, {1040, 20}, {1323, 10}, {819, 10} }         /* level 10 */
};
/* A table entry this far from a monster is some other monster's. */
#define MONSTER_CALMNESS_REACH 48

/*
 * A warp zone is the other half of another level's chunk, and the original
 * keeps that level's monsters in it (level 8's warp is in level 6's chunk,
 * level 9's in level 7's), so it reads that level's row of the table.
 */
static int game_monster_table_level(game_context_t *game) {
    if (game->level_secret_state == SECRET_LEVEL_ENTER) {
        switch (game->level) {
        case 5: return 2;
        case 8: return 6;
        case 9: return 7;
        case 10: return 1;
        default: break;
        }
    }
    return (int)game->level;
}

static void game_assign_monster_calmness(game_context_t *game) {
    int level = game_monster_table_level(game);

    if (level < 1 || level > TOTAL_LEVELS) {
        return;
    }
    for (int i = 0; i < MAX_MONSTERS; i++) {
        monster_t *monster = game->monsters[i];
        int best = -1;
        int best_distance = MONSTER_CALMNESS_REACH + 1;

        if (monster == NULL) {
            continue;
        }
        for (int slot = 0; slot < MONSTER_TABLE_SLOTS; slot++) {
            const monster_calmness_t *entry = &g_monster_calmness[level - 1][slot];
            int distance = abs(entry->x - monster->tile->x);

            if (entry->calmness > 0 && distance < best_distance) {
                best = slot;
                best_distance = distance;
            }
        }
        monster_set_calmness(monster, best >= 0 ?
            g_monster_calmness[level - 1][best].calmness : MONSTER_DEFAULT_CALMNESS);
    }
}

/*
 * Reads a .ddt into map, spawning Dave and the monsters it names. Returns 0 on
 * success and a negative code on failure (missing file, short read, malformed
 * tag), so the caller can shut down instead of the process exiting from here.
 */
static int game_level_load(game_context_t *game, tile_t *map, char *file) {
    int i = 0;
    long fsize;
    char *buf;
    int collected_count = 0;
    int pos = 0, cur_col = 0;
    int in_comment = 0;
    char tag[4] = {0, 0, 0, 0};

    int monsters_count = 0;
    FILE* f = fopen(file, "rb");
    if (f == NULL) {
        printf("Error loading level file: %s \n", file);
        return -4;
    }
    fseek(f, 0, SEEK_END);
    fsize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (fsize < 0) {
        printf("Could not read level file: %s \n", file);
        fclose(f);
        return -5;
    }

    buf = malloc((size_t)fsize + 1);
    if (buf == NULL) {
        printf("Could not allocate the level file: %s \n", file);
        fclose(f);
        return -6;
    }
    if (fread(buf, 1, (size_t)fsize, f) != (size_t)fsize) {
        printf("Could not read level file: %s \n", file);
        free(buf);
        fclose(f);
        return -7;
    }
    fclose(f);

    buf[fsize] = 0;

    while (buf[i] != 0) {
        if (in_comment) {
            if (buf[i] == '\n' || buf[i] == '\r') {
                in_comment = 0;
            }
        } else {
            if (buf[i] == '#') {
                in_comment = 1;
            } else if (buf[i] == ',') {
                if (collected_count == 3) {
                    collected_count = 0;
                    if ((strcmp(tag, " D ") == 0) || (strcmp(tag, "D+M") == 0)) {
                        game->dave = dave_create(g_soundfx, cur_col * 16, pos * 16);
                    } else if (strcmp(tag, "SU1") == 0) {
                        game->monsters[monsters_count] = monster_create_sun(cur_col * 16, pos * 20);
                        monsters_count++;
                    } else if (strcmp(tag, "SU2") == 0) {
                        game->monsters[monsters_count] = monster_create_sun((cur_col * 16) - 8, (pos * 20) - 16);
                        monsters_count++;
                    } else if (strcmp(tag, "SP1") == 0) {
                        game->monsters[monsters_count] = monster_create_spider(cur_col * 16, (pos * 20) - 12);
                        monsters_count++;
                    } else if (strcmp(tag, "SW1") == 0) {
                        // Tested vs original and its +3, -14 exactly
                        game->monsters[monsters_count] = monster_create_swirl((cur_col * 16) + 3, (pos * 20) - 14);
                        monsters_count++;
                    } else if (strcmp(tag, "BZ1") == 0) {
                        game->monsters[monsters_count] = monster_create_bones(cur_col * 16, (pos * 16) - 2);
                        monsters_count++;
                    } else if (strcmp(tag, "UF1") == 0) {
                        game->monsters[monsters_count] = monster_create_ufo(cur_col * 16, pos * 16);
                        monsters_count++;
                    } else if (strcmp(tag, "GD1") == 0) {
                        game->monsters[monsters_count] = monster_create_guard(cur_col * 16, pos * 16);
                        monsters_count++;
                    } else if (strcmp(tag, "GRD") == 0) {
                        game->monsters[monsters_count] = monster_create_green_disk(cur_col * 16, pos * 16);
                        monsters_count++;
                    } else if (strcmp(tag, "SLV") == 0) {
                        game->monsters[monsters_count] = monster_create_silver_disk(cur_col * 16, pos * 16);
                        monsters_count++;
                    }

                    tile_create(&map[cur_col * TILEMAP_HEIGHT + pos], tag, cur_col * 16, pos*16);
                    pos++;
                } else {
                    free(buf);
                    return -1;
                }
            } else if (buf[i] == ';') {
                if (collected_count == 3) {
                    collected_count = 0;
                    tile_create(&map[cur_col * TILEMAP_HEIGHT + pos], tag, cur_col*16, pos*16);
                    cur_col++;
                    pos = 0;
                } else {
                    free(buf);
                    return -2;
                }
            } else if (buf[i] == '\n' || buf[i] == '\r') {
                /*
                 * A newline closes the column just like the ';' does when a
                 * whole tag is waiting. level8.ddt shipped without the ';' at
                 * the end of one line and the parse stopped right there, so
                 * everything to the right of it stayed blank and the level
                 * looked cut in half; a missing ';' must not do that again.
                 */
                if (collected_count == 3) {
                    collected_count = 0;
                    tile_create(&map[cur_col * TILEMAP_HEIGHT + pos], tag, cur_col*16, pos*16);
                    cur_col++;
                    pos = 0;
                }
            } else {
                if (collected_count >= 3) {
                    free(buf);
                    return -3;
                }
                tag[collected_count] = buf[i];
                collected_count++;
            }
        }
        i++;
    }

    free(buf);

    game->level_columns = (cur_col > 0 && cur_col <= TILEMAP_WIDTH) ? (uint64_t)cur_col : TILEMAP_WIDTH;
    game->view_columns = game->level_columns;
    game_assign_monster_calmness(game);

    return 0;
}

/*
 * Loads game->level into map and resets Dave to its start, the same load
 * G_STATE_NONE and G_STATE_LEVEL_START do together over two ticks. The pause
 * menu's WARP row calls this directly so the scene behind the box shows the
 * new level right away instead of only once the menu closes. Returns 0, or the
 * load error so the caller can quit.
 */
static int game_load_current_level(game_context_t *game, tile_t *map) {
    char level_path[4096];
    int rc;

    clear_map(map);
    clear_monsters(game);

    if (game->level_secret_state == SECRET_LEVEL_ENTER) {
        snprintf(level_path, sizeof(level_path), "res/levels/level%ld_secret.ddt", (long)game->level);
    } else {
        snprintf(level_path, sizeof(level_path), "res/levels/level%ld.ddt", (long)game->level);
    }

    rc = game_level_load(game, map, level_path);
    if (rc != 0) {
        return rc;
    }

    game->dave->tile->x = game->dave->default_x;
    game->dave->tile->y = game->dave->default_y;
    /* Only the warp corridor mutes Dave; a level jumped to straight out of it must not stay muted. */
    game->dave->mute = 0;
    game->scroll_offset = 0;
    game->blinking_timer = 0;
    game_set_scroll_to_dave(game);
    return 0;
}

/* The grails of the ending's frame, in animation order. */
static const int g_grail_frames[] = {
    SPRITE_IDX_TROPHY0, SPRITE_IDX_TROPHY1, SPRITE_IDX_TROPHY2,
    SPRITE_IDX_TROPHY3, SPRITE_IDX_TROPHY4
};
#define GRAIL_FRAME_COUNT ((int)(sizeof(g_grail_frames) / sizeof(g_grail_frames[0])))

/*
 * Draws one grail of that frame, one animation frame further along than the one
 * drawn before it, and moves `step` on. The five frames then travel around the
 * frame of trophies as a wave (1 2 3 4 5 1 ...) instead of every grail glowing
 * in step; `phase` is what the clock advances.
 */
static void draw_grail(int x, int y, int phase, int *step) {
    int index = (phase + *step) % GRAIL_FRAME_COUNT;

    render_tile_idx(g_grail_frames[index], x, y);
    (*step)++;
}

/*
 * Draws that frame around the ending's text: `columns` by `rows` grails with the
 * top left one at (x, y), walked clockwise so the wave keeps travelling the same
 * way round the box. The four corners are drawn once, by the top and the bottom
 * row.
 */
static void draw_grail_frame(int x, int y, int columns, int rows, int phase) {
    int step = 0;
    int i;

    /* Along the top, down the right side, back along the bottom, up the left. */
    for (i = 0; i < columns; i++) {
        draw_grail(x + (i * TILE_SIZE), y, phase, &step);
    }
    for (i = 1; i < rows - 1; i++) {
        draw_grail(x + ((columns - 1) * TILE_SIZE), y + (i * TILE_SIZE), phase, &step);
    }
    for (i = columns - 1; i >= 0; i--) {
        draw_grail(x + (i * TILE_SIZE), y + ((rows - 1) * TILE_SIZE), phase, &step);
    }
    for (i = rows - 2; i >= 1; i--) {
        draw_grail(x, y + (i * TILE_SIZE), phase, &step);
    }
}

/*
 * The ending screen, shown once the last level is done: the text the original
 * puts in the executable, inside a frame of grails (the trophies that open a
 * level's door). The line under the title carries the score the run ended on.
 * It is also the scene behind the high score table of a won run.
 */
static void draw_congrats(game_context_t *game) {
    char points[16];
    const char *lines[] = {
        "CONGRATULATIONS!",
        /* Filled in below; the array is built per frame so it can hold it. */
        points,
        "",
        "YOU MADE IT THROUGH ALL THE PERIL-",
        "OUS AREAS IN CLYDE'S HIDEOUT!",
        "",
        "VERY GOOD WORK! DID YOU FIND",
        "THE 4 WARP ZONES? THEY ARE LOCATED",
        "ON LEVELS 5,8,9 AND 10. JUST JUMP",
        "OFF THE TOP OF THE SCREEN AT THE",
        "EXTREME LEFT OR RIGHT EDGE OF THE",
        "WORLD AND VOILA! YOU'RE THERE!",
        "",
        "PRESS ANY BUTTON"
    };

    /* Five digits with leading zeroes, the way the HUD's score is drawn. */
    snprintf(points, sizeof(points), "POINTS: %05lu", (unsigned long)game->score);

    clear_screen();

    /*
     * The frame wraps the text rather than the window, and the box it makes is
     * centered with black around it: the widest line and the block of lines,
     * each with the few pixels of air the original 320 pixel screen had around
     * them, rounded up to whole grails and framed by one more on every side.
     * The text is broken into those lines for that screen, so the box is 320
     * pixels wide however wide the window is.
     */
    {
        const int line_count = (int)(sizeof(lines) / sizeof(lines[0]));
        const int line_height = 8;
        const int text_height = ((line_count - 1) * line_height) + 6;
        const int text_margin = 4;
        int text_width = 0;
        int interior_width;
        int interior_height;
        int box_columns;
        int box_rows;
        int box_x;
        int box_y;
        int text_top;
        int i;

        for (i = 0; i < line_count; i++) {
            int width = (int)strlen(lines[i]) * 8;

            if (width > text_width) {
                text_width = width;
            }
        }

        interior_width = ((text_width + (2 * text_margin) + TILE_SIZE - 1) / TILE_SIZE) * TILE_SIZE;
        interior_height = ((text_height + (2 * text_margin) + TILE_SIZE - 1) / TILE_SIZE) * TILE_SIZE;
        box_columns = (interior_width / TILE_SIZE) + 2;
        box_rows = (interior_height / TILE_SIZE) + 2;
        box_x = (display_width() - (box_columns * TILE_SIZE)) / 2;
        /*
         * Centered on the scene, not on the framebuffer: display_compute_geometry()
         * pushes the picture down by half the difference between the two HUD bars
         * so that the scene is what looks centered on the screen. This screen draws
         * no HUD, and a box centered on the framebuffer would sit that much low.
         */
        box_y = DISPLAY_SCENE_TOP +
            (((DISPLAY_SCENE_BOTTOM - DISPLAY_SCENE_TOP) - (box_rows * TILE_SIZE)) / 2);
        text_top = box_y + TILE_SIZE + ((interior_height - text_height) / 2);

        {
            static int tick = 0;

            draw_grail_frame(box_x, box_y, box_columns, box_rows, tick++ / 10);
        }

        for (i = 0; i < line_count; i++) {
            int width = (int)strlen(lines[i]) * 8;

            draw_text_line(lines[i], box_x + TILE_SIZE + ((interior_width - width) / 2),
                text_top + (i * line_height), 0);
        }
    }
}

/*
 * Any key or pad button ends the run, which checks the score against the
 * table and then goes back to the title screen, as the original does.
 */
static int game_congrats(game_context_t *game, keys_state_t *keys) {
    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    draw_congrats(game);

    if (keys->enter || keys->space || keys->jump || keys->fire || keys->jetpack ||
            keys->climb_up || keys->down || keys->left || keys->right ||
            keys->key_y || keys->key_n) {
        return game_end_run(game, 1);
    }
    return G_STATE_CONGRATS;
}

/*
 * How long the GAME OVER banner and the table stay up with nobody touching
 * anything: the original waits 1000 of its frames on each, and one of its
 * frames is one 14 ms step here.
 */
#define RUN_END_SCREEN_STEPS 1000
/*
 * A press this early is still the fight that lost the last life, so it does
 * not skip the screen the player has not had the time to read.
 */
#define RUN_END_SCREEN_GUARD 30

/* The high score box, in 8 pixel popup tiles, and where its columns start. */
#define HIGHSCORE_BOX_COLUMNS 26
#define HIGHSCORE_BOX_ROWS    15
#define HIGHSCORE_SCORE_X     32
#define HIGHSCORE_NAME_X      88
#define HIGHSCORE_LEVEL_X     152

/*
 * One step of the scene the end of a run shows its boxes over: the ending for a
 * won run, otherwise the level Dave lost his last life on, with its fire and
 * water still moving, as the original keeps animating it, and the monsters
 * where they stopped.
 */
static void run_end_scene_step(game_context_t *game, tile_t *map) {
    if (game->run_won) {
        draw_congrats(game);
        return;
    }

    game_do_map(map);
    clear_screen();
    draw_map(game, map);
    draw_monsters_offset(game->monsters, game_view_x(game));
    draw_level_frame(game);
}

/*
 * The original's message bar: a popup box across the bottom three text rows of
 * the 320 pixel screen, over the lower HUD, with one line centred in it.
 */
static void draw_bottom_banner(const char *text) {
    const int columns = DISPLAY_BASE_WIDTH / 8;
    const int rows = 3;
    int box_x = display_center_offset();
    int box_y = DISPLAY_HEIGHT - (rows * 8);

    draw_popup_box(box_x, box_y, rows, columns);
    draw_text_line(text, box_x + ((DISPLAY_BASE_WIDTH - ((int)strlen(text) * 8)) / 2),
        box_y + 8, 1);
}

/*
 * The HIGH SCORES box, laid out as the original's: SCORE, NAME and LEVEL under
 * their dashes, five rows two text lines apart. A finished game's level reads
 * WON and an assisted row has a star after its level. editing_row is the row
 * whose name is being typed, which gets the cursor, or -1.
 */
static void draw_highscore_table(game_context_t *game, int editing_row) {
    int box_x = display_center_offset() + ((DISPLAY_BASE_WIDTH - (HIGHSCORE_BOX_COLUMNS * 8)) / 2);
    int box_y = DISPLAY_SCENE_TOP +
        (((DISPLAY_SCENE_BOTTOM - DISPLAY_SCENE_TOP) - (HIGHSCORE_BOX_ROWS * 8)) / 2);
    char text[16];

    draw_popup_box(box_x, box_y, HIGHSCORE_BOX_ROWS, HIGHSCORE_BOX_COLUMNS);
    draw_text_line("HIGH SCORES", box_x + (((HIGHSCORE_BOX_COLUMNS * 8) - (11 * 8)) / 2), box_y + 8, 1);
    draw_text_line("SCORE  NAME  LEVEL", box_x + HIGHSCORE_SCORE_X, box_y + 24, 1);
    draw_text_line("-----  ----  -----", box_x + HIGHSCORE_SCORE_X, box_y + 32, 1);

    for (int i = 0; i < HIGHSCORE_COUNT; i++) {
        const highscore_entry_t *entry = &g_highscores.entries[i];
        int y = box_y + 40 + (i * 16);
        int level_x = box_x + HIGHSCORE_LEVEL_X;

        snprintf(text, sizeof(text), "%05lu", (unsigned long)entry->score);
        draw_text_line(text, box_x + HIGHSCORE_SCORE_X, y, 1);
        draw_text_line(entry->name, box_x + HIGHSCORE_NAME_X, y, 1);

        if (entry->level == HIGHSCORE_LEVEL_WON) {
            /* One column to the left, so WON sits centred under LEVEL. */
            snprintf(text, sizeof(text), "WON%s", entry->assisted ? "*" : "");
            level_x -= 8;
        } else {
            snprintf(text, sizeof(text), "%d%s", entry->level, entry->assisted ? "*" : "");
        }
        draw_text_line(text, level_x, y, 1);

        if (i == editing_row && game->highscore_name_length < HIGHSCORE_NAME_LENGTH) {
            int x = box_x + HIGHSCORE_NAME_X + (game->highscore_name_length * 8);

            /*
             * The controller's picker shows the letter it would take, blinking;
             * until it is used, the slot has the flashing cursor instead.
             */
            if (game->highscore_picking) {
                if ((game->end_timer / 16) % 2 == 0) {
                    draw_char(highscore_name_chars[game->highscore_pick], x, y, 1);
                }
            } else {
                game->flashing_cursor.x = x;
                game->flashing_cursor.y = y;
                draw_tile(&game->flashing_cursor);
                game->flashing_cursor.tick(&game->flashing_cursor);
            }
        }
    }
}

/*
 * A lost run with no high score: GAME OVER in the bottom bar over the level,
 * as the original, until a press or the timeout, and then the table.
 */
static int game_gameover_banner(game_context_t *game, tile_t *map, keys_state_t *keys) {
    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    run_end_scene_step(game, map);
    draw_bottom_banner("GAME OVER");

    game->end_timer++;
    if ((keys->pressed && game->end_timer > RUN_END_SCREEN_GUARD) ||
            game->end_timer >= RUN_END_SCREEN_STEPS) {
        game->end_timer = 0;
        return G_STATE_HIGHSCORE_TABLE;
    }
    return G_STATE_GAMEOVER_BANNER;
}

/*
 * The name of a new high score, up to three characters. On the keyboard it is
 * typed, Backspace or Left erases and Enter keeps it, as in the original. On a
 * controller Up and Down step through the characters, A or Right takes the one
 * shown and B or Left erases; A with the name full, or Start, keeps it. The
 * table is saved once the name is in, and the title screen follows.
 */
static int game_highscore_name(game_context_t *game, tile_t *map, keys_state_t *keys) {
    const int char_count = (int)strlen(highscore_name_chars);
    char *name = g_highscores.entries[game->highscore_row].name;
    int confirm = 0;

    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    if (keys->typed != 0 && highscore_name_char_ok((char)keys->typed)) {
        if (game->highscore_name_length < HIGHSCORE_NAME_LENGTH) {
            name[game->highscore_name_length++] = (char)keys->typed;
            name[game->highscore_name_length] = '\0';
        }
        game->highscore_picking = 0;
    } else if (keys->erase) {
        if (game->highscore_name_length > 0) {
            name[--game->highscore_name_length] = '\0';
        }
    } else if (keys->pick_up || keys->pick_down) {
        /* The first step only brings the picker up, on the letter it last showed. */
        if (game->highscore_picking) {
            game->highscore_pick = (game->highscore_pick + (keys->pick_up ? char_count - 1 : 1)) % char_count;
        }
        game->highscore_picking = 1;
        game->end_timer = 0;
    } else if (keys->pick_accept) {
        if (game->highscore_name_length >= HIGHSCORE_NAME_LENGTH) {
            confirm = 1;
        } else if (game->highscore_picking) {
            name[game->highscore_name_length++] = highscore_name_chars[game->highscore_pick];
            name[game->highscore_name_length] = '\0';
        } else {
            game->highscore_picking = 1;
            game->end_timer = 0;
        }
    } else if (keys->enter) {
        /* Enter on the keyboard, or the pad's Start; the pad's A was taken above. */
        confirm = 1;
    }

    game->end_timer++;
    run_end_scene_step(game, map);
    draw_highscore_table(game, confirm ? -1 : game->highscore_row);
    draw_bottom_banner("YOU GOT A HIGH SCORE!");

    if (confirm) {
        highscore_save(&g_highscores);
        return G_STATE_GAMEOVER;
    }
    return G_STATE_HIGHSCORE_NAME;
}

/* The table with nothing to type, until a press or the timeout, then the title. */
static int game_highscore_table(game_context_t *game, tile_t *map, keys_state_t *keys) {
    if (keys->quit) {
        return G_STATE_QUIT_NOW;
    }

    run_end_scene_step(game, map);
    draw_highscore_table(game, -1);

    game->end_timer++;
    if ((keys->pressed && game->end_timer > RUN_END_SCREEN_GUARD) ||
            game->end_timer >= RUN_END_SCREEN_STEPS) {
        return G_STATE_GAMEOVER;
    }
    return G_STATE_HIGHSCORE_TABLE;
}

static void clear_gameloop(game_context_t *game) {
    clear_monsters(game);
    dave_destroy(game->dave);
    bullet_destroy(game->bullet);
}
/*
 * One 14 ms logic step of the game: it advances the state it is given and
 * draws the result into g_pixels, which is exactly what it did when the loop
 * ran one step per frame. Only the loop around it changed, so the state
 * machine still moves forward by a single tick per call. Returns the next
 * state; the two states that end the game are left to the caller, which owns
 * the framebuffer lock and the teardown.
 */
static int game_state_step(game_context_t *game, tile_t *map, keys_state_t *key_state, int state) {
    char level_path[4096];
    int next_state = state;

    /* F10, the development shortcut to the ending, leaves from wherever the game is. */
    if (key_state->congrats) {
        return G_STATE_CONGRATS;
    }

    if (state == G_STATE_NONE) {
        clear_map(map);
        clear_monsters(game);

        if (game->level_secret_state == SECRET_LEVEL_ENTER) {
            snprintf(level_path, 4096, "res/levels/level%ld_secret.ddt", (long)game->level);
        } else {
            snprintf(level_path, 4096, "res/levels/level%ld.ddt", (long)game->level);
        }

        if (game_level_load(game, map, level_path) != 0) {
            return G_STATE_QUIT_NOW;
        }
        next_state = G_STATE_LEVEL_START;

    } else if (state == G_STATE_LEVEL_START) {
        game->dave->tile->x = game->dave->default_x;
        game->dave->tile->y = game->dave->default_y;
        game->scroll_offset = 0;
        game->blinking_timer = 0;
        game_set_scroll_to_dave(game);
        next_state = G_STATE_LEVEL_BLINKING;

    } else if (state == G_STATE_LEVEL_BLINKING) {
        next_state = game_level_blinking(game, map, key_state);

    } else if (state == G_STATE_LEVEL) {
        next_state = game_level(game, map, key_state);

    } else if (state == G_STATE_LEVEL_POPUP) {
        next_state = game_popup_routine(game, map, key_state);

    } else if (state == G_STATE_WARP_START) {
        int rc;
        clear_map(map);
        clear_monsters(game);

        game->scroll_offset = 0;
        game->view_px = 0;

        if (game->in_warp == WARP_RIGHT) {
            rc = game_level_load(game, map, "res/levels/warp_right.ddt");
        } else {
            rc = game_level_load(game, map, "res/levels/warp_down.ddt");
        }
        if (rc != 0) {
            return G_STATE_QUIT_NOW;
        }
        if (game->in_warp != WARP_RIGHT) {
            game->dave->face_direction = DAVE_DIRECTION_FRONT;
        }
        /* The corridor is the original 320 pixel wide screen, whatever the window. */
        game->view_columns = DISPLAY_BASE_WIDTH / TILE_SIZE;
        next_state = G_STATE_WARP;

    } else if (state == G_STATE_WARP) {
        next_state = game_warp(game, map, key_state);

    } else if (state == G_STATE_WARP_POPUP) {
        next_state = game_warp_popup(game, map, key_state);

    } else if (state == G_STATE_CONGRATS) {
        next_state = game_congrats(game, key_state);

    } else if (state == G_STATE_GAMEOVER_BANNER) {
        next_state = game_gameover_banner(game, map, key_state);

    } else if (state == G_STATE_HIGHSCORE_NAME) {
        next_state = game_highscore_name(game, map, key_state);

    } else if (state == G_STATE_HIGHSCORE_TABLE) {
        next_state = game_highscore_table(game, map, key_state);
    }

    return next_state;
}

/*
 * Ends a gameloop() run: the demo, if one was playing, is closed and the
 * player's assist is back.
 */
static int gameloop_leave(game_context_t *game, int assist, int ret) {
    clear_gameloop(game);
    free(game);
    if (g_recording) {
        char path[64];

        snprintf(path, sizeof(path), "res/demos/demo%d.dav", g_record_number);
        if (demo_record_finish(&g_recorder) == 0 &&
                SDL_SaveFile(path, g_recorder.data, g_recorder.size)) {
            printf("Recorded the demo to '%s'. \n", path);
        } else {
            printf("Could not save the demo to '%s'. Error: (%s) \n", path, SDL_GetError());
        }
        demo_record_free(&g_recorder);
        g_recording = 0;
        /* One game is recorded; the next ones are played as usual. */
        g_record_number = 0;
    }
    if (g_demo_active) {
        demo_close(&g_demo);
        g_demo_active = 0;
        g_assist = assist;
    }
    return ret;
}

/*
 * Runs a game from starting_level, or with demo_number (1 to DEMO_COUNT) the
 * original's demo of that number, on its own level. Returns one of the
 * GAMELOOP_* codes.
 */
static int gameloop(int starting_level, int demo_number) {
    game_context_t* game;
    tile_t map[TILEMAP_WIDTH * TILEMAP_HEIGHT];
    keys_state_t key_state = {0};
    int player_assist = g_assist;

    int state = G_STATE_NONE;
    frame_pacer_t pacer;

    if (demo_number > 0) {
        if (demo_load(&g_demo, demo_number) != 0) {
            return GAMELOOP_TITLE;
        }
        g_demo_active = 1;
        /* A demo is played as recorded: no assist changes what it does. */
        g_assist = ASSIST_OFF;
        starting_level = g_demo.level;
    } else if (g_record_number > 0) {
        if (demo_record_start(&g_recorder, starting_level) == 0) {
            g_recording = 1;
            g_record_fire_timer = DEMO_BUTTON_REST;
            g_record_jetpack_timer = DEMO_BUTTON_REST;
        }
    }

    game = calloc(1, sizeof(game_context_t));
    init_game(game);
    game->level = starting_level;

    /*
     * Escape (or gamepad Start) is what leaves the title screen, and the same
     * press is often still held on the very first step here: without this,
     * consume_escape_edge() would see it as a brand new press and open the
     * pause menu immediately instead of a plain level start.
     */
    get_keys(&key_state);
    game->prev_escape = key_state.escape;

    pacer_init(&pacer);

    while (1) {
        /*
         * How many 14 ms steps this frame owes, after the pacer has waited out
         * the FPS LIMIT budget for it. Everything below runs once per frame,
         * the state machine runs once per step.
         */
        int steps = pacer_begin_frame(&pacer);

        if (steps == 0) {
            /*
             * The screen refreshes faster than the 14 ms step and none came
             * due: nothing in the game has moved, so the frame is dropped
             * rather than spent redrawing and presenting the same picture. The
             * display never pulls the logic forward to fill it.
             */
            continue;
        }

        SDL_SetRenderDrawColor(g_renderer, 0x00, 0x00, 0x00, 0xFF);
        SDL_RenderClear(g_renderer);

        // Picks up window resizes and aspect-ratio changes before anything is drawn
        display_sync();

        g_pixels = display_lock(&g_pixels_pitch);
        if (g_pixels == NULL) {
            return gameloop_leave(game, player_assist, GAMELOOP_QUIT);
        }

        for (int step = 0; step < steps; step++) {
            if (state == G_STATE_GAMEOVER) {
                display_unlock();
                return gameloop_leave(game, player_assist, GAMELOOP_TITLE);

            } else if (state == G_STATE_QUIT_NOW) {
                display_unlock();
                return gameloop_leave(game, player_assist, GAMELOOP_QUIT);
            }

            /*
             * One get_keys() per logic step, as before. The one shot flags
             * (jetpack, enter, key_y, key_n) are rebuilt by every call - jetpack
             * and enter are zeroed, key_y/key_n reassigned from the keyboard -
             * and the presses behind them come out of the event queue, which
             * only hands each event to the single step that polled it. A J or a
             * pad B pressed once therefore toggles the jetpack once, however
             * many steps this frame runs.
             */
            get_keys(&key_state);

            /*
             * As in the original, a key pressed during a demo, or the table
             * after it, starts a game; closing the window still quits.
             */
            if (g_demo_active && !key_state.quit && key_state.pressed) {
                display_unlock();
                return gameloop_leave(game, player_assist, GAMELOOP_START_GAME);
            }

            state = game_state_step(game, map, &key_state, state);
        }

        // Render screen
        display_unlock();
        display_present();
    }

    return 0;
}

/*
 * Single exit point, so however the game ends the audio device, the assets and
 * SDL are released and the process can really terminate.
 */
static int game_shutdown(void) {
    printf("bye bye \n");
    if (g_soundfx != NULL) {
        soundfx_destroy(g_soundfx);
        g_soundfx = NULL;
    }
    for (int mode = 0; mode < VIDEO_MODE_COUNT; mode++) {
        if (g_asset_sets[mode] != NULL) {
            unload_assets(g_asset_sets[mode]);
            free(g_asset_sets[mode]);
            g_asset_sets[mode] = NULL;
        }
    }
    g_assets = NULL;
    if (g_gamepad != NULL) {
        SDL_CloseGamepad(g_gamepad);
        g_gamepad = NULL;
    }
    display_quit();
    SDL_Quit();
    return 0;
}

int game_main(int is_windowed, int starting_level, int record_demo) {
    int ret = 0;
    /* A recording starts on the level right away, with no title screen. */
    int skip_intro = (record_demo > 0);

    g_record_number = record_demo;
    int fullscreen;
    const int windowed_scale = 3;

    SDL_SetMainReady();
    /* SDL3 returns true on success, and dropped SDL_INIT_NOPARACHUTE. */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("Failed to initialize SDL video. Error: (%s) \n", SDL_GetError());
        return -1;
    }

    /*
     * The settings from the last run, before anything reads them. `-w` is an
     * override for this run only, so it is not written back: the file still
     * says what the pause menu last left the game as.
     */
    config_load(&g_config);
    highscore_load(&g_highscores);
    fullscreen = is_windowed ? 0 : g_config.fullscreen;

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        printf("Failed to initialize SDL audio. Error: (%s) \n", SDL_GetError());
        return -2;
    }

    /* A controller is optional, the game runs fine on the keyboard alone. */
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        printf("Failed to initialize SDL gamepad. Error: (%s) \n", SDL_GetError());
    } else {
        gamepad_open();
    }

    /*
     * SDL3 takes no position here: a windowed run is centered afterwards, and a
     * plain SDL_WINDOW_FULLSCREEN with no mode set is the old fullscreen desktop.
     */
    if (fullscreen) {
        g_window = SDL_CreateWindow(GAME_TITLE,
            DISPLAY_BASE_WIDTH * windowed_scale, DISPLAY_HEIGHT * windowed_scale,
            SDL_WINDOW_FULLSCREEN | SDL_WINDOW_RESIZABLE);
    } else {
        g_window = SDL_CreateWindow(GAME_TITLE,
            DISPLAY_BASE_WIDTH * windowed_scale, DISPLAY_HEIGHT * windowed_scale,
            SDL_WINDOW_RESIZABLE);
    }

    if (g_window == NULL) {
        printf("Failed to create the window. Error: (%s) \n", SDL_GetError());
        return -4;
    }

    if (!fullscreen) {
        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }

    /*
     * Let SDL pick the backend. The accelerated one scales the framebuffer on
     * the GPU, which matters on a large window, and every platform SDL runs on
     * still has the software renderer as a fallback.
     */
    g_renderer = SDL_CreateRenderer(g_window, NULL);

    if (g_renderer == NULL) {
        printf("Failed to create the renderer. Error: (%s) \n", SDL_GetError());
        return -5;
    }

    /*
     * The filter decides where the picture lands and how wide and tall the
     * texture has to be, so it is in place before the display is built. NTSC
     * still builds its palette on the first frame, as it does when the row is
     * toggled.
     */
    filter_set_mode(g_config.filter);
    filter_set_cga(g_config.video_mode == VIDEO_MODE_CGA);

    if (display_init(g_renderer, g_config.scaling) != 0) {
        printf("Failed to initialize the display. \n");
        return -3;
    }

    /* display_init() turns vsync on for the default; the saved setting may be off. */
    if (!g_config.vsync) {
        display_set_vsync(0);
    }

    // Flush any pre-pressed keys
    SDL_FlushEvent(SDL_EVENT_KEY_DOWN);
    SDL_FlushEvent(SDL_EVENT_MOUSE_BUTTON_DOWN);
    SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);

    /*
     * The artwork and the levels are loaded through paths relative to the
     * binary, not to the working directory, so that the game also runs when it
     * is started from somewhere else (a file manager, for instance).
     */
    const char *base_path = SDL_GetBasePath();
    if (base_path != NULL) {
        if (dd_chdir(base_path) != 0) {
            printf("Failed to switch to the game directory '%s'. \n", base_path);
        }
        /* SDL caches this string and frees it itself on SDL_Quit. */
    }

    if (load_assets() != 0) {
        SDL_Quit();
        return -6;
    }

    /* Window and taskbar icon, the same sprite the packages use as app icon. */
    if (g_asset_sets[VIDEO_MODE_VGA]->imgdata[SPRITE_IDX_ICON] != NULL) {
        SDL_SetWindowIcon(g_window, g_asset_sets[VIDEO_MODE_VGA]->imgdata[SPRITE_IDX_ICON]);
    }

    g_soundfx = soundfx_create();
    if (g_soundfx == NULL) {
        /* The game plays its tunes through Dave and the popups, so it needs them. */
        printf("Failed to create the sound effects. \n");
        return game_shutdown();
    }
    soundfx_set_volume(g_soundfx, g_config.volume, VOLUME_FULL);

    while (1) {
        int intro = skip_intro ? INTRO_START : start_intro();

        skip_intro = 0;
        if (intro == INTRO_QUIT) {
            return game_shutdown();
        }

        if (intro == INTRO_DEMO) {
            /* The original picks one of its demos at random, so does this. */
            ret = gameloop(0, g_attract_demos[SDL_rand(ATTRACT_DEMO_COUNT)]);
        } else {
            ret = gameloop(starting_level, 0);
        }
        printf("game-loop finished with ret-code: %d \n", ret);

        /*
         * GAMELOOP_TITLE is the end of a game or of a demo: the title screen
         * comes back. A key during a demo starts a game straight away.
         */
        if (ret == GAMELOOP_QUIT) {
            return game_shutdown();
        }
        if (ret == GAMELOOP_START_GAME) {
            skip_intro = 1;
        }
    }
}


#include <stdint.h>

#ifndef SOUNDFX_H
#define SOUNDFX_H



#define TUNE_SILENCE        0
#define TUNE_GOT_TROPHY     1
#define TUNE_TREASURE       2
#define TUNE_NEXTLEVEL      3
#define TUNE_WALKING        4
#define TUNE_JUMPING        5
#define TUNE_GOT_SOMETHING  6
#define TUNE_EXPLOSION      7
#define TUNE_OUCH           8
#define TUNE_FLYING         9
#define TUNE_FALLING        10
#define TUNE_TOJETPACK      11
#define TUNE_CLIMBING      12
#define TUNE_BUMP          13
#define TUNE_COUNT         14

typedef struct soundfx_tune_struct {
    uint8_t *raw;
    uint64_t sz;
} soundfx_tune_t;

typedef struct soundfx_struct {
    soundfx_tune_t tunes[TUNE_COUNT];
    int tune_idx;
    int tune_offset;
    /* The priority of the tune playing; 0 once it ends (see soundfx_play()). */
    int priority;

    void (*play)(struct soundfx_struct *sfx, int tune);
    /* Pauses the sound until resume, for the pause menu. */
    void (*stop)(struct soundfx_struct *sfx);
    /* Ends the tune playing, whatever its priority. */
    void (*halt)(struct soundfx_struct *sfx);
    void (*resume)(struct soundfx_struct *sfx);
} soundfx_t;

soundfx_t* soundfx_create(void);
/*
 * The pause menu's VOLUME row: level 0 (silent) to `levels` (the full level the
 * tunes are decoded at), applied as the stream's gain, so it takes effect on
 * the next samples SDL mixes, whatever tune is playing.
 */
void soundfx_set_volume(soundfx_t *sfx, int level, int levels);
void soundfx_destroy(soundfx_t *sfx);

#endif

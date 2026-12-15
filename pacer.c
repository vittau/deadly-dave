#include <SDL3/SDL.h>

#include "config.h"
#include "display.h"
#include "pacer.h"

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

/*
 * The FPS LIMIT pause menu option overrides the budget with a fixed period,
 * except REFRESH (its default) and UNLIMITED, which keep pacing off the
 * display: REFRESH is one refresh of the screen the window is on, less the
 * margin above, and UNLIMITED is no budget at all - the loop never sleeps and
 * only vsync, if it's on, still paces the frames.
 */
uint64_t pacer_budget_ns(int fps_limit, uint64_t refresh_period_ns) {
    switch (fps_limit) {
    case 0: return (uint64_t)SDL_NS_PER_SECOND / 30;
    case 1: return (uint64_t)SDL_NS_PER_SECOND / 60;
    case 2: return (uint64_t)SDL_NS_PER_SECOND / 120;
    case FPS_LIMIT_UNLIMITED_INDEX: return 0;
    default:
        return refresh_period_ns - FRAME_BUDGET_MARGIN(refresh_period_ns);
    }
}

void pacer_init(frame_pacer_t *pacer, int fps_limit) {
    pacer->frame_begin = SDL_GetTicksNS();
    pacer->next_frame = pacer->frame_begin;
    pacer->frame_period = pacer_budget_ns(fps_limit, display_frame_period_ns());
    pacer->accumulator = 0;
}

int pacer_account(frame_pacer_t *pacer, uint64_t now, uint64_t budget) {
    int steps;

    pacer->frame_period = budget;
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
int pacer_begin_frame(frame_pacer_t *pacer, int fps_limit) {
    uint64_t now = SDL_GetTicksNS();

    if (now < pacer->next_frame) {
        SDL_DelayNS(pacer->next_frame - now);
        now = SDL_GetTicksNS();
    }

    /* The window may have been dragged onto a screen with another refresh rate. */
    return pacer_account(pacer, now, pacer_budget_ns(fps_limit, display_frame_period_ns()));
}

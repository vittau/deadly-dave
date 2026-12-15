#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>

#if defined LINUX || __linux__ || _LINUX
#include <execinfo.h>
#include <unistd.h>
#endif

#include "game.h"

#if defined LINUX || __linux__ || _LINUX
static void sigseg_handler(int sig) {
    void *array[10];
    size_t size;

    // get void*'s for all entries on the stack
    size = backtrace(array, 10);

    // print out all the frames to stderr
    fprintf(stderr, "Error: signal %d:\n", sig);
    backtrace_symbols_fd(array, size, STDERR_FILENO);
    exit(1);
}
#endif

static void usage(void) {
    printf("-w             start windowed \n");
    printf("-l <level>     start in level (1 to %d) \n", TOTAL_LEVELS);
#if defined(DD_DEV_SHORTCUTS)
    printf("-record <n>    record the game into res/demos/demo<n>.dav \n");
    printf("-verify-demo <n>  play demo n and check it against tests/demos/demo<n>.trace \n");
#endif
    printf("\n");
    printf("Move with WASD (W jumps, S climbs down), the arrow keys work too. \n");
    printf("Space shoots, J is the jetpack. \n");
    printf("On a controller: stick or D-pad moves, A jumps, B is the jetpack, X shoots, Start is Escape. \n");
    printf("In game, F5 (or the pause menu's SCALING row) cycles pixel perfect scaling, filling the screen and 1x, 2x or 3x pixels. \n");
#if defined(__APPLE__)
    printf("Cmd+Enter switches between full screen and windowed. The game opens the way you left it. \n");
#else
    printf("Alt+Enter switches between full screen and windowed. The game opens the way you left it. \n");
#endif
}

int main(int argc, char **argv) {
    int is_windowed = 0;
    int level = 1;
    int record_demo = 0;
    int verify_demo = 0;

#if defined LINUX || __linux__ || _LINUX
    signal(SIGSEGV, sigseg_handler);
#endif

    argc--;
    argv++;
    while (argc > 0) {
        if (strcmp(argv[0], "-w") == 0) {
            argc--;
            argv++;
            is_windowed = 1;

        } else if (strcmp(argv[0], "-l") == 0) {
            argc--;
            argv++;
            if (argc < 1) {
                usage();
                return 1;
            }
            /* A level that does not exist would only fail later, loading a missing file. */
            {
                char *end;
                long number = strtol(argv[0], &end, 10);

                if (end == argv[0] || *end != '\0' || number < 1 || number > TOTAL_LEVELS) {
                    printf("-l takes a level from 1 to %d. \n\n", TOTAL_LEVELS);
                    usage();
                    return 1;
                }
                level = (int)number;
            }
            argc--;
            argv++;

#if defined(DD_DEV_SHORTCUTS)
        /*
         * Development builds: records the game into res/demos/demo<n>.dav, in
         * the original's demo format, starting on the -l level. Use the
         * keyboard: a demo has one up, so the pad's up, which only climbs,
         * would play back as a jump.
         */
        } else if (strcmp(argv[0], "-record") == 0) {
            argc--;
            argv++;
            if (argc < 1 || atoi(argv[0]) < 1) {
                usage();
                return 1;
            }
            record_demo = atoi(argv[0]);
            argc--;
            argv++;

        /*
         * Development builds: plays demo n as fast as it goes, windowed, and
         * checks every step against what the original does in it; the exit
         * code is 0 if all of them matched. The CI runs it on all five.
         */
        } else if (strcmp(argv[0], "-verify-demo") == 0) {
            argc--;
            argv++;
            if (argc < 1 || atoi(argv[0]) < 1) {
                usage();
                return 1;
            }
            verify_demo = atoi(argv[0]);
            is_windowed = 1;
            argc--;
            argv++;
#endif

        } else {
            usage();
            return 1;
        }
    }

    return game_main(is_windowed, level, record_demo, verify_demo);
}

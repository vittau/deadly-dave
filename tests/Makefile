CC = gcc

# SDL3 headers need a C99 compiler, and SDL3 ships no sdl3-config.
CFLAGS = -g -std=gnu99 -Wall `pkg-config --cflags sdl3` -DHAVE_SDL3
# Extra flags from the command line: the CI builds with -Werror and, in one job,
# with the address and undefined behaviour sanitizers.
CFLAGS += $(EXTRA_CFLAGS)
LDFLAGS += $(EXTRA_LDFLAGS)
LDFLAGS += `pkg-config --libs sdl3`
# display.c pulls in the CRT filters, which use sin/cos/pow/exp.
LDFLAGS += -lm
INCS = -I ../include/

all: test_config test_highscore test_invfreq test_monster test_display test_filter test_demo test_pacer test_trace

test_config: test_config.c ../config.c
	$(CC) test_config.c ../config.c $(INCS) $(CFLAGS) -o test_config $(LDFLAGS)

# highscore.c finds its file through config_pref_path(), so it needs config.c.
test_highscore: test_highscore.c ../highscore.c ../config.c
	$(CC) test_highscore.c ../highscore.c ../config.c $(INCS) $(CFLAGS) -o test_highscore $(LDFLAGS)

# Reads ../res/demos, so it runs from tests/ like the others.
test_demo: test_demo.c ../demo.c
	$(CC) test_demo.c ../demo.c $(INCS) $(CFLAGS) -o test_demo $(LDFLAGS)

# Pure: the line -verify-demo checks a step with.
test_trace: test_trace.c ../trace.c
	$(CC) test_trace.c ../trace.c $(INCS) $(CFLAGS) -o test_trace $(LDFLAGS)

# pacer.c asks display.c for the refresh rate, which brings the filters along.
test_pacer: test_pacer.c ../pacer.c ../display.c ../filter.c ../composite.c ../ntsc.c
	$(CC) test_pacer.c ../pacer.c ../display.c ../filter.c ../composite.c ../ntsc.c $(INCS) $(CFLAGS) -o test_pacer $(LDFLAGS)

test_invfreq: test_invfreq.c ../invfreq.c
	$(CC) test_invfreq.c ../invfreq.c $(INCS) $(CFLAGS) -o test_invfreq $(LDFLAGS)

test_monster: test_monster.c ../tile.c ../plasma.c ../monster.c 
	$(CC) test_monster.c ../tile.c ../plasma.c ../monster.c $(INCS) $(CFLAGS) -o test_monster $(LDFLAGS)

test_display: test_display.c ../display.c ../filter.c ../composite.c ../ntsc.c
	$(CC) test_display.c ../display.c ../filter.c ../composite.c ../ntsc.c $(INCS) $(CFLAGS) -o test_display $(LDFLAGS)

test_filter: test_filter.c ../filter.c ../composite.c ../ntsc.c
	$(CC) test_filter.c ../filter.c ../composite.c ../ntsc.c $(INCS) $(CFLAGS) -o test_filter $(LDFLAGS)

clean:
	rm -f test_config test_highscore test_invfreq test_monster test_display test_filter test_demo test_pacer

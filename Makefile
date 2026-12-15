CC = gcc
BIN = ddave
UNAME_S := $(shell uname -s)

H_FILES := include/bullet.h
H_FILES += include/composite.h
H_FILES += include/config.h
H_FILES += include/dave.h
H_FILES += include/demo.h
H_FILES += include/display.h
H_FILES += include/filter.h
H_FILES += include/game.h
H_FILES += include/highscore.h
H_FILES += include/input.h
H_FILES += include/invfreq.h
H_FILES += include/monster.h
H_FILES += include/pacer.h
H_FILES += include/ntsc.h
H_FILES += include/plasma.h
H_FILES += include/soundfx.h
H_FILES += include/tile.h
H_FILES += include/trace.h

C_FILES := main.c
C_FILES += game.c
C_FILES += config.c
C_FILES += demo.c
C_FILES += trace.c
C_FILES += highscore.c
C_FILES += input.c
C_FILES += display.c
C_FILES += filter.c
C_FILES += composite.c
C_FILES += ntsc.c
C_FILES += tile.c
C_FILES += dave.c
C_FILES += bullet.c
C_FILES += monster.c
C_FILES += plasma.c
C_FILES += invfreq.c
C_FILES += pacer.c
C_FILES += soundfx.c



CFLAGS = -std=c99 -Wall
CFLAGS += $(shell pkg-config --cflags sdl3)
# This is the development build: it keeps the F10 shortcut to the ending (see
# game.c). CMake, which the releases use, leaves it out unless it is a Debug build.
CFLAGS += -DDD_DEV_SHORTCUTS
# main.c's crash handler prints a backtrace on Linux, and backtrace_symbols_fd()
# only resolves names of symbols that are exported.
ifeq ($(UNAME_S),Linux)
CFLAGS += -rdynamic
endif
# Extra flags from the command line, e.g. make EXTRA_CFLAGS=-Werror (the CI does).
CFLAGS += $(EXTRA_CFLAGS)
LIBS := $(shell pkg-config --libs sdl3)
# The Blargg filter and the CGA composite model use sin/cos/pow/exp/sqrt;
# MSVC has them in its CRT.
LIBS += -lm

all: $(BIN)

# On macOS a bare Unix binary is opened by Terminal when double-clicked, so the
# default build also wraps it in the .app, which opens a window on its own.
ifeq ($(UNAME_S),Darwin)
all: app
endif

$(BIN): $(C_FILES) $(H_FILES)
	$(CC) $(C_FILES) $(CFLAGS) -Iinclude $(LIBS) -o $(BIN)

# macOS only: wraps the game in a double-clickable .app, so it opens as a window
# on its own, without a terminal.
app: $(BIN)
	sh scripts/package-macos-app.sh $(BIN) "Deadly Dave.app" 1.0

# Rebuilds assets/icon.* (icns, ico, png) from the sprite used as game icon.
icon:
	python3 scripts/make-icon.py

clean:
	rm -f $(BIN)
	rm -rf "Deadly Dave.app"

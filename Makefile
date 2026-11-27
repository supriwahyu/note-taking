CC      := gcc
CFLAGS  := -std=c11 -O2 -Wall -Wextra -Isrc
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 glesv2)
SDL_LIBS   := $(shell pkg-config --libs sdl2 glesv2) -lm

CORE_SRCS := src/notes_store.c src/renderer_gles2.c src/ui.c

.PHONY: all test clean

all: skyrim-notes

skyrim-notes: $(CORE_SRCS) src/platform_sdl.c
	$(CC) $(CFLAGS) $(SDL_CFLAGS) $^ -o $@ $(SDL_LIBS)

test_notes: src/notes_store.c tests/test_notes.c
	$(CC) $(CFLAGS) $^ -o $@

test: test_notes
	./test_notes

clean:
	rm -f skyrim-notes test_notes

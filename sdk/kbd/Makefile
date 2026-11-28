# libkbd.a: the keyboard SDK's core (kbd.h): text, boards, phone pad, prediction.
#
#   make -C sdk/kbd
#   app: -I<hbc-reborn>/sdk/kbd ... -L<hbc-reborn>/sdk/kbd -lkbd
#
# Or copy the .c and .h files into your project: plain C99, no libogc.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-
CC = $(PREFIX)gcc
AR = $(PREFIX)ar

CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -std=c99 -Wall -Wextra $(EXTRA_CFLAGS)

SOURCES = kbd_char.c kbd_dict.c kbd_predict.c kbd_learned.c kbd_file.c kbd_text.c kbd_board.c
OBJECTS = $(SOURCES:%.c=build/%.o)

libkbd.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

build/%.o: %.c kbd.h kbd_int.h
	mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build libkbd.a

.PHONY: clean

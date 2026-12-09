# libwiifmt.a: read the Wii's own file formats in place (wiifmt.h).
#
#   make -C sdk/wiifmt
#
# The app's link line is in README.md's quick start; examples/minimal uses
# it. Or copy the .c files and wiifmt.h into your project: plain C99, no libogc.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-
CC = $(PREFIX)gcc
AR = $(PREFIX)ar

CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -std=c99 -Wall -Wextra $(EXTRA_CFLAGS)

SOURCES = wf_unpack.c wf_u8.c wf_tex.c wf_font.c wf_lyt.c wf_brres.c wf_anim.c
OBJECTS = $(SOURCES:%.c=build/%.o)

libwiifmt.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

build/%.o: %.c wiifmt.h
	mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build libwiifmt.a

.PHONY: clean

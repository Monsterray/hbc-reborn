# liblytgx.a: draw the Wii's own layouts with GX (lytgx.h). Needs libwiifmt.
#
#   make -C sdk/wiifmt && make -C sdk/lytgx
#   app: -I<hbc-reborn>/sdk/lytgx -L<hbc-reborn>/sdk/lytgx -llytgx -lwiifmt
#
# Or copy the .c files and lytgx.h next to sdk/wiifmt in your project.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif
ifeq ($(strip $(DEVKITPRO)),)
$(error "Set DEVKITPRO in your environment.")
endif

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-
CC = $(PREFIX)gcc
AR = $(PREFIX)ar

CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -std=gnu99 -Wall -Wextra \
         -I$(DEVKITPRO)/libogc/include $(EXTRA_CFLAGS)

SOURCES = lg_tree.c lg_anim.c lg_gx.c
OBJECTS = $(SOURCES:%.c=build/%.o)

liblytgx.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

build/%.o: %.c lytgx.h ../wiifmt/wiifmt.h
	mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build liblytgx.a

.PHONY: clean

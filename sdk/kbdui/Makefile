# libkbdui.a: the Wii Menu's software keyboard (kbdui.h). Needs liblytgx,
# libwiifmt and libkbd.
#
#   make -C sdk/wiifmt && make -C sdk/lytgx && make -C sdk/kbd && make -C sdk/kbdui
#   app: -I<hbc-reborn>/sdk/kbdui -L<hbc-reborn>/sdk/kbdui -L<hbc-reborn>/sdk/lytgx -L<hbc-reborn>/sdk/kbd
#        -L<hbc-reborn>/sdk/wiifmt -lkbdui -llytgx -lkbd -lwiifmt
#
# Or copy the .c and .h files next to sdk/lytgx, sdk/kbd and sdk/wiifmt in
# your project.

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

SOURCES = ku_core.c ku_controls.c ku_config.c ku_memo.c ku_anim.c ku_focus.c ku_place.c ku_bg.c ku_textbox.c ku_wrap.c ku_letter.c ku_bigbox.c ku_qwerty.c ku_phone.c \
          ku_symbols.c ku_strip.c ku_toolbar.c ku_dict.c ku_feedback.c ku_user.c ku_app.c ku_gx.c ku_files.c
OBJECTS = $(SOURCES:%.c=build/%.o)

libkbdui.a: $(OBJECTS)
	rm -f $@
	$(AR) rcs $@ $^

build/%.o: %.c kbdui.h kbdui_app.h kbdui_debug.h ku_int.h ku_place.h ../lytgx/lytgx.h ../kbd/kbd.h ../wiifmt/wiifmt.h
	mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf build libkbdui.a

.PHONY: clean

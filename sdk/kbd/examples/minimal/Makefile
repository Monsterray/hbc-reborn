# sdk/kbd's smallest app: make -C sdk/kbd/examples/minimal, then send
# kbd_minimal.dol with Wiiload (or put it in sd:/apps/kbd_minimal/boot.dol).
#
# It links libkbd.a with the README's link line, building it first. libwiiuse
# and libbte are for the Wii Remote; kbd itself needs only the C library.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

KBD = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(KBD) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(KBD) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lkbd -lwiiuse -lbte -logc -lm

kbd_minimal.dol: kbd_minimal.elf
	$(ELF2DOL) $< $@

kbd_minimal.elf: main.c $(KBD)/libkbd.a $(KBD)/kbd.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(KBD)/libkbd.a: $(wildcard $(KBD)/*.c) $(KBD)/kbd.h $(KBD)/kbd_int.h
	$(MAKE) -C $(KBD) EXTRA_CFLAGS="$(EXTRA_CFLAGS)"

clean:
	rm -f kbd_minimal.elf kbd_minimal.dol

.PHONY: clean

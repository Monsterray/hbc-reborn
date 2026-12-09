# sdk/mboard's smallest app: make -C sdk/mboard/examples/minimal, then send
# mboard_minimal.dol with Wiiload (or put it in sd:/apps/mboard_minimal/boot.dol).
#
# mboard is one source file: it is compiled into the app with the README's
# lines (mboard.c beside the app's own sources, -logc). libwiiuse and libbte
# are for the Wii Remote only.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

MBOARD = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(MBOARD) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lwiiuse -lbte -logc -lm   # mboard's own: -logc
SOURCES = main.c $(MBOARD)/mboard.c
APP = mboard_minimal

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: $(SOURCES) $(MBOARD)/mboard.h
	$(CC) $(CFLAGS) $(SOURCES) $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f $(APP).elf $(APP).dol

.PHONY: clean

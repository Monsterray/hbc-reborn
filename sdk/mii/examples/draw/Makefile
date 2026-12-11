# sdk/mii's drawing example: make -C sdk/mii/examples/draw, then send
# mii_draw.dol with Wiiload (or put it in sd:/apps/mii_draw/boot.dol).
#
# Drawing needs all six of sdk/mii's files: mii.h, mii.c, miidraw.h,
# miidraw.c, miibody.c and miifx.c. The link line is the README's,
# -lwiiuse -lbte -logc -lm, with -lfat first for this app's SD card.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

MII = ../..
# LIBOGC=$(DEVKITPRO)/libogc2 with devkitPPC r41 builds it against libogc2.
LIBOGC ?= $(DEVKITPRO)/libogc
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
SOURCES = main.c $(MII)/mii.c $(MII)/miidraw.c $(MII)/miibody.c $(MII)/miifx.c
HEADERS = $(MII)/mii.h $(MII)/miidraw.h
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(MII) -I$(LIBOGC)/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(LIBOGC)/lib/wii
LIBS = -lfat -lwiiuse -lbte -logc -lm
APP = mii_draw

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(SOURCES) $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f $(APP).elf $(APP).dol

.PHONY: clean

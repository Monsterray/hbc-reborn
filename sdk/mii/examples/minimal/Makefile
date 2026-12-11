# sdk/mii's smallest app, the data part only: make -C sdk/mii/examples/minimal,
# then send mii_minimal.dol with Wiiload (or put it in
# sd:/apps/mii_minimal/boot.dol).
#
# In your own Makefile, the parts that matter are compiling mii.c as C and
# the README's link line: -lwiiuse -lbte -logc -lm, in that order.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

MII = ../..
# LIBOGC=$(DEVKITPRO)/libogc2 with devkitPPC r41 builds it against libogc2.
LIBOGC ?= $(DEVKITPRO)/libogc
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(MII) -I$(LIBOGC)/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(LIBOGC)/lib/wii
LIBS = -lwiiuse -lbte -logc -lm
APP = mii_minimal

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: main.c $(MII)/mii.c $(MII)/mii.h
	$(CC) $(CFLAGS) main.c $(MII)/mii.c $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f $(APP).elf $(APP).dol

.PHONY: clean

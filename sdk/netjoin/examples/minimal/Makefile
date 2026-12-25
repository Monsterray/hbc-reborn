# sdk/netjoin's smallest app: make -C sdk/netjoin/examples/minimal, then
# python3 tools/hbc.py run sdk/netjoin/examples/minimal/netjoin_minimal.dol
#
# The header needs nothing linked beyond libogc: the include path is the
# whole change to an app's Makefile (README.md, "Quick start").

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

SDK = ../../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(SDK)/netjoin -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -logc

netjoin_minimal.dol: netjoin_minimal.elf
	$(ELF2DOL) $< $@

netjoin_minimal.elf: main.c $(SDK)/netjoin/netjoin.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f netjoin_minimal.elf netjoin_minimal.dol

.PHONY: clean

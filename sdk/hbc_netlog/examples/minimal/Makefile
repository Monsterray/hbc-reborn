# sdk/hbc_netlog's smallest app: make -C sdk/hbc_netlog/examples/minimal, then
# python3 tools/hbc.py run sdk/hbc_netlog/examples/minimal/netlog_minimal.dol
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
	-I$(SDK)/hbc_netlog -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -logc

netlog_minimal.dol: netlog_minimal.elf
	$(ELF2DOL) $< $@

netlog_minimal.elf: main.c $(SDK)/hbc_netlog/hbc_netlog.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f netlog_minimal.elf netlog_minimal.dol

.PHONY: clean

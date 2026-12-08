# sdk/wiispk's smallest app: make -C sdk/wiispk/examples/minimal, then send
# wiispk_minimal.dol with Wiiload (or put it in sd:/apps/wiispk_minimal/boot.dol).
#
# It builds sdk/wiispk's library first and links it with the README's line.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

WIISPK = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(WIISPK) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -L$(WIISPK) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lwiispk -lfat -lwiiuse -lbte -logc -lm

wiispk_minimal.dol: wiispk_minimal.elf
	$(ELF2DOL) $< $@

wiispk_minimal.elf: main.c $(WIISPK)/wiispk.h $(WIISPK)/libwiispk.a
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(WIISPK)/libwiispk.a: $(WIISPK)/wiispk.c $(WIISPK)/wiispk.h
	$(MAKE) -C $(WIISPK)

clean:
	rm -f wiispk_minimal.elf wiispk_minimal.dol

.PHONY: clean

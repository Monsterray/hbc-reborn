# sdk/slotled's smallest app: make -C sdk/slotled/examples/minimal, then send
# slotled_minimal.dol with Wiiload (or put it in sd:/apps/slotled_minimal/boot.dol).
#
# It links libslotled.a with the README's link line, building it first.
# libwiiuse, libbte and libm are for the Wii Remote; slotled needs only libogc.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

SLOTLED = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(SLOTLED) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(SLOTLED) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lslotled -lwiiuse -lbte -logc -lm

slotled_minimal.dol: slotled_minimal.elf
	$(ELF2DOL) $< $@

slotled_minimal.elf: main.c $(SLOTLED)/libslotled.a $(SLOTLED)/slotled.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(SLOTLED)/libslotled.a: $(SLOTLED)/slotled.c $(SLOTLED)/slotled.h
	$(MAKE) -C $(SLOTLED)

clean:
	rm -f slotled_minimal.elf slotled_minimal.dol

.PHONY: clean

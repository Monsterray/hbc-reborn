ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I../../../sdk/mboard -I$(DEVKITPRO)/libogc/include -I$(DEVKITPRO)/portlibs/ppc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(DEVKITPRO)/libogc/lib/wii -L$(DEVKITPRO)/portlibs/ppc/lib

wc24new.dol: wc24new.elf
	$(ELF2DOL) $< $@

wc24new.elf: main.c ../../../sdk/mboard/mboard.c ../../../sdk/mboard/mboard.h
	$(CC) $(CFLAGS) main.c ../../../sdk/mboard/mboard.c $(LDFLAGS) -lfat -logc -o $@

clean:
	rm -f wc24new.elf wc24new.dol

.PHONY: clean

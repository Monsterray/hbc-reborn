ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

# To link another build of libogc (a patched one, for `join libogc`):
#   make LIBOGC_INC=<its include folder> LIBOGC_LIB=<its lib/wii folder>
# after a `make clean`. libfat still comes from the installed one.
LIBOGC_INC ?= $(DEVKITPRO)/libogc/include
LIBOGC_LIB ?= $(DEVKITPRO)/libogc/lib/wii

CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(LIBOGC_INC) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(LIBOGC_LIB) \
	-L$(DEVKITPRO)/libogc/lib/wii

netprobe.dol: netprobe.elf
	$(ELF2DOL) $< $@

netprobe.elf: main.c ../../../sdk/netjoin/netjoin.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) -lfat -logc -o $@

clean:
	rm -f netprobe.elf netprobe.dol

.PHONY: clean

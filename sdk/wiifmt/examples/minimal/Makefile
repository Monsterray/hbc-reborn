# sdk/wiifmt's smallest app: make -C sdk/wiifmt/examples/minimal, then send
# wiifmt_minimal.dol with Wiiload (or put it in sd:/apps/wiifmt_minimal/boot.dol).
#
# It links libwiifmt.a with the README's link line, building it first.
# libfat reads the SD card; libwiiuse, libbte and libm are for the Wii Remote.
# wiifmt itself needs nothing but the C library.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

WIIFMT = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(WIIFMT) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(WIIFMT) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lwiifmt -lfat -lwiiuse -lbte -logc -lm

wiifmt_minimal.dol: wiifmt_minimal.elf
	$(ELF2DOL) $< $@

wiifmt_minimal.elf: main.c $(WIIFMT)/libwiifmt.a $(WIIFMT)/wiifmt.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(WIIFMT)/libwiifmt.a: $(wildcard $(WIIFMT)/*.c) $(WIIFMT)/wiifmt.h
	$(MAKE) -C $(WIIFMT)

clean:
	rm -f wiifmt_minimal.elf wiifmt_minimal.dol

.PHONY: clean

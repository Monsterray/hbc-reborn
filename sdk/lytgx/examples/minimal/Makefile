# sdk/lytgx's smallest app: make -C sdk/lytgx/examples/minimal, then send
# lytgx_minimal.dol with Wiiload (or put it in sd:/apps/lytgx_minimal/boot.dol).
#
# It links liblytgx.a and libwiifmt.a with the README's link line, building
# them first. libfat reads the SD card; libwiiuse and libbte are for the Wii
# Remote.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

LYTGX = ../..
WIIFMT = ../../../wiifmt
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(LYTGX) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(LYTGX) -L$(WIIFMT) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -llytgx -lwiifmt -lfat -lwiiuse -lbte -logc -lm

lytgx_minimal.dol: lytgx_minimal.elf
	$(ELF2DOL) $< $@

lytgx_minimal.elf: main.c $(LYTGX)/liblytgx.a $(WIIFMT)/libwiifmt.a $(LYTGX)/lytgx.h
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(LYTGX)/liblytgx.a: $(wildcard $(LYTGX)/*.c) $(LYTGX)/lytgx.h $(WIIFMT)/wiifmt.h
	$(MAKE) -C $(LYTGX) EXTRA_CFLAGS="$(EXTRA_CFLAGS)"

$(WIIFMT)/libwiifmt.a: $(wildcard $(WIIFMT)/*.c) $(WIIFMT)/wiifmt.h
	$(MAKE) -C $(WIIFMT) EXTRA_CFLAGS="$(EXTRA_CFLAGS)"

clean:
	rm -f lytgx_minimal.elf lytgx_minimal.dol

.PHONY: clean

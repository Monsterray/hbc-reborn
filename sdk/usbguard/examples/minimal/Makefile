# sdk/usbguard's smallest app: make -C sdk/usbguard/examples/minimal, then send
# usbguard_minimal.dol with Wiiload (or put it in sd:/apps/usbguard_minimal/boot.dol).
#
# It builds libusbguard.a (sdk/usbguard/Makefile) and links it with the
# README's link line.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

USBGUARD = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(USBGUARD) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(USBGUARD) -L$(DEVKITPRO)/libogc/lib/wii
LIBS = -lusbguard -lfat -lwiiuse -lbte -logc -lm   # usbguard's own: -lusbguard -lfat -logc
APP = usbguard_minimal

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: main.c $(USBGUARD)/libusbguard.a
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(USBGUARD)/libusbguard.a: $(USBGUARD)/usbguard.c $(USBGUARD)/usbguard.h
	$(MAKE) -C $(USBGUARD)

clean:
	rm -f $(APP).elf $(APP).dol

.PHONY: clean

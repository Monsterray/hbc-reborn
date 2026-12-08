# sdk/kbdui's smallest app: make -C sdk/kbdui/examples/minimal, then send
# kbdui_minimal.dol with Wiiload (or put it in sd:/apps/kbdui_minimal/boot.dol).
#
# It builds the keyboard SDK's files into its own link: kbdui, and kbd, lytgx
# and wiifmt under it. Your own Makefile may link their libraries instead
# (sdk/kbdui/Makefile). make AGENT=1 builds kbdui_minimal-agent.dol with
# sdk/hbc_agent, for the test bench (hbc.py exit).

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

SDK = ../../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
SOURCES = main.c $(wildcard $(SDK)/kbdui/*.c $(SDK)/kbd/*.c $(SDK)/lytgx/*.c $(SDK)/wiifmt/*.c)
HEADERS = $(wildcard $(SDK)/kbdui/*.h $(SDK)/kbd/*.h $(SDK)/lytgx/*.h $(SDK)/wiifmt/*.h)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -std=gnu99 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(SDK)/kbdui -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack -L$(DEVKITPRO)/libogc/lib/wii
APP = kbdui_minimal
LIBS = -lfat -lwiiuse -lbte -logc -lm

ifeq ($(AGENT),1)
APP = kbdui_minimal-agent
CFLAGS += -DHBC_AGENT -I$(SDK)/hbc_agent
LDFLAGS += -L$(SDK)/hbc_agent -L$(DEVKITPRO)/portlibs/ppc/lib
LIBS = -lhbcagent -lfat -lwiiuse -lbte -lz -logc -lm
endif

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(SOURCES) $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f kbdui_minimal*.elf kbdui_minimal*.dol

.PHONY: clean

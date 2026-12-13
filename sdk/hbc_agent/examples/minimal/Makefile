# sdk/hbc_agent's smallest app: make -C sdk/hbc_agent/examples/minimal, then
# python3 tools/hbc.py run sdk/hbc_agent/examples/minimal/agent_minimal.dol
#
# It builds libhbcagent.a (sdk/hbc_agent/Makefile) and links it with the
# README's link line, nothing more: -lhbcagent -lwiiuse -lbte -lfat -lz -logc
# -lm, with devkitPro's portlibs for zlib. An app without the HOME overlay
# can leave out -lwiiuse -lbte.

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

AGENT = ../..
CC = $(DEVKITPPC)/bin/powerpc-eabi-gcc
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
CFLAGS = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float -O2 -Wall -Wextra $(EXTRA_CFLAGS) \
	-I$(AGENT) -I$(DEVKITPRO)/libogc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-L$(AGENT) -L$(DEVKITPRO)/libogc/lib/wii -L$(DEVKITPRO)/portlibs/ppc/lib
LIBS = -lhbcagent -lwiiuse -lbte -lfat -lz -logc -lm
APP = agent_minimal

$(APP).dol: $(APP).elf
	$(ELF2DOL) $< $@

$(APP).elf: main.c $(AGENT)/libhbcagent.a
	$(CC) $(CFLAGS) main.c $(LDFLAGS) $(LIBS) -o $@

$(AGENT)/libhbcagent.a: FORCE
	$(MAKE) -C $(AGENT) EXTRA_CFLAGS="$(EXTRA_CFLAGS)"

clean:
	rm -f $(APP).elf $(APP).dol

FORCE:
.PHONY: clean FORCE

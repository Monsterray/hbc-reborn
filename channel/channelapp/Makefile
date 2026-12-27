#pngcrush -rem iTXt -rem tEXt -d out *.png

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-

CC = $(PREFIX)gcc
AS = $(PREFIX)as
OBJCOPY = $(PREFIX)objcopy
# Windows installs elf2dol.exe; make needs the real file name.
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)
GDB = $(PREFIX)gdb
BIN2S = $(DEVKITPRO)/tools/bin/bin2s
TARGET_STUB = stub
TARGET_APP = channelapp
TARGET_CHAN = channelapp-channel

WIIPAX = ../../wiipax/client/wiipax
PYTHON ?= python3

BASE_ADDR = 0x81330000

DIR_STUB = stub
DIR_SRC = source
DIR_DATA = data
DIR_DATA_CRYPT = $(DIR_DATA)/crypt
DIR_I18N = i18n
DIR_BUILD = build
DIR_BUILD_CHAN = $(DIR_BUILD)/channel

# The Message Board's play log is sdk/mboard's writer (playtime.c), built
# here without its libogc half: HBC reaches cdb.vff through its own IOS code.
MBOARD = ../../sdk/mboard
# The avatar (source/avatar.c) is sdk/mii and its drawing, built in whole.
MII = ../../sdk/mii
# The stuck-USB guard (usbstart.c's start-up check, unplug and replug check).
USBGUARD = ../../sdk/usbguard
# The keyboard SDK's core and the Wii's file formats (kbdtest.c).
KBD = ../../sdk/kbd
WIIFMT = ../../sdk/wiifmt
KBD_OBJ = $(patsubst $(KBD)/%.c,$(DIR_BUILD)/%.o,$(wildcard $(KBD)/*.c))
WIIFMT_OBJ = $(patsubst $(WIIFMT)/%.c,$(DIR_BUILD)/%.o,$(wildcard $(WIIFMT)/*.c))
# The Wii Menu's layouts drawn with GX (the keyboard test's look).
LYTGX = ../../sdk/lytgx
LYTGX_OBJ = $(patsubst $(LYTGX)/%.c,$(DIR_BUILD)/%.o,$(wildcard $(LYTGX)/*.c))
# The Wii Menu's software keyboard on those layouts (the keyboard test).
KBDUI = ../../sdk/kbdui
KBDUI_OBJ = $(patsubst $(KBDUI)/%.c,$(DIR_BUILD)/%.o,$(wildcard $(KBDUI)/*.c))

DIR_INCLUDES = $(DIR_BUILD) \
		$(MBOARD) \
		$(MII) \
		$(USBGUARD) \
		$(DEVKITPRO)/libogc/include \
		$(DEVKITPRO)/portlibs/ppc/include \
		$(DEVKITPRO)/portlibs/ppc/include/freetype2

# The HOME menu is the in-app agent's overlay (source/home.c). Its library
# also holds copies of HBC's own devfile/devstream/tcp code; HBC's objects
# come first on the link line, so those members are never pulled in.
AGENT = ../../sdk/hbc_agent

DIR_LIBS = \
		$(AGENT) \
		$(DEVKITPRO)/libogc/lib/wii \
		$(DEVKITPRO)/portlibs/ppc/lib

LIBS = hbcagent mxml freetype brotlidec brotlicommon png bz2 z db fat wiiuse bte ogc m

MACHDEP = -g -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
CFLAGS = $(MACHDEP) -Os -Wall $(EXTRA_CFLAGS) -DBASE_ADDR=$(BASE_ADDR) $(DIR_INCLUDES:%=-I%)
# using -Os for the stub makes it dependent on libgcc
CFLAGS_STUB = $(MACHDEP) -O2 -Wall -fno-asynchronous-unwind-tables $(EXTRA_CFLAGS) -DBASE_ADDR=$(BASE_ADDR) $(DIR_INCLUDES:%=-I%)
ASFLAGS = -D_LANGUAGE_ASSEMBLY -DHW_RVL
# The Wii has no no-execute stack; say so, since toolchain crt objects lack the note.
LDFLAGS_COMMON = -Wl,-z,noexecstack
LDFLAGS_STUB = $(MACHDEP) $(LDFLAGS_COMMON) -Wl,-Ttext=0x80001800 -Wl,--section-start,.sbss=0x80005000 -Wl,-e,_start -nostartfiles -nodefaultlibs
LDFLAGS_APP = $(MACHDEP) $(LDFLAGS_COMMON) -specs=newrvl.spec -Wl,--section-start,.init=$(BASE_ADDR) \
	      $(DIR_LIBS:%=-L%) $(LIBS:%=-l%) -Wl,-Map,channelapp.map
# The Wii Remotes' command queues, out of libogc's kernel heap (source/wpadqueue.c).
LDFLAGS_APP += -Wl,--wrap=wiiuse_init_cmd_queue
# make DEBUG_POISON=1: poison fresh and freed heap memory (source/poison.c)
ifeq ($(DEBUG_POISON),1)
CFLAGS += -DDEBUG_POISON $(if $(POISON_MODE),-DPOISON_MODE=$(POISON_MODE))
LDFLAGS_APP += -Wl,--wrap=malloc,--wrap=memalign,--wrap=free
endif
LDFLAGS_CHAN = $(MACHDEP) $(LDFLAGS_COMMON) -specs=newrvl.spec -Wl,--section-start,.init=$(BASE_ADDR) -Wl,-e,_stub_start $(DIR_LIBS:%=-L%) $(LIBS:%=-l%) -Wl,-Map,channelapp_chan.map

FILES_STUB = $(wildcard $(DIR_STUB)/*.S) $(wildcard $(DIR_STUB)/*.c)
FILES_STUB_OBJx = $(FILES_STUB:$(DIR_STUB)/%.S=$(DIR_BUILD)/%.o)
FILES_STUB_OBJ = $(FILES_STUB_OBJx:$(DIR_STUB)/%.c=$(DIR_BUILD)/%.o)

BANNER_BIN = banner/banner.bin
BANNER_OBJ = $(DIR_BUILD)/banner_bin.o

FILES_TTF = $(wildcard $(DIR_DATA)/*.ttf)
FILES_TTF_OBJ = $(FILES_TTF:$(DIR_DATA)/%.ttf=$(DIR_BUILD)/%_ttf.o)

FILES_PNG = $(wildcard $(DIR_DATA)/*.png)
FILES_PNG_OBJ = $(FILES_PNG:$(DIR_DATA)/%.png=$(DIR_BUILD)/%_png.o)

POTPL = $(DIR_I18N)/template.pot
POTPL_MRG = $(DIR_I18N)/template.merge.pot
FILES_PO = $(wildcard $(DIR_I18N)/*.po)
FILES_PO_ENC = $(FILES_PO:$(DIR_I18N)/%.po=$(DIR_BUILD)/%.enc.po)
FILES_MO = $(FILES_PO_ENC:$(DIR_BUILD)/%.enc.po=$(DIR_BUILD)/%.mo)
FILES_MO_OBJ = $(FILES_MO:$(DIR_BUILD)/%.mo=$(DIR_BUILD)/%_mo.o)
ENCODING = utf-8
FILES_PO_MRG = $(FILES_PO:$(DIR_I18N)/%.po=$(DIR_I18N)/merge/%.po)

FILES_SRC = $(wildcard $(DIR_SRC)/*.c)
FILES_SRC_OBJ = $(FILES_SRC:$(DIR_SRC)/%.c=$(DIR_BUILD)/%.o) $(DIR_BUILD)/mboard.o \
		$(DIR_BUILD)/mii.o $(DIR_BUILD)/miidraw.o $(DIR_BUILD)/miibody.o $(DIR_BUILD)/miifx.o \
		$(DIR_BUILD)/usbguard.o $(KBD_OBJ) $(WIIFMT_OBJ) $(LYTGX_OBJ) $(KBDUI_OBJ) $(DIR_BUILD)/$(TARGET_STUB)_bin.o $(BANNER_OBJ) \
		$(FILES_PNG_OBJ) $(FILES_MO_OBJ) $(FILES_TTF_OBJ)

FILES_CHAN = $(DIR_CHAN)/nandloader.S
FILES_CHAN_OBJ = $(DIR_BUILD)/nandloader.o $(FILES_SRC_OBJ)

.PHONY: all channel world clean upload gdb debug memmap

all:
	@[ -d $(DIR_BUILD) ] || mkdir $(DIR_BUILD)
	@$(MAKE) --no-print-directory title_id.h build_tag.h
	@$(MAKE) --no-print-directory data
	@$(MAKE) --no-print-directory $(TARGET_APP).elf

channel:
	@$(MAKE) --no-print-directory all
	@$(MAKE) --no-print-directory $(TARGET_CHAN).dol

world:
	@$(MAKE) --no-print-directory all
	@$(MAKE) --no-print-directory $(TARGET_CHAN).dol

data: $(BANNER_OBJ) $(FILES_PNG_OBJ) $(FILES_MO_OBJ) \
		$(FILES_PNG_INT_OBJ) $(FILES_INT_OBJ) \
		$(FILES_TTF_OBJ)

%.bin: %.elf
	@echo $(@F)
	@$(OBJCOPY) -O binary $< $@

%.dol: %.elf $(ELF2DOL)
	@echo $(@F)
	@$(ELF2DOL) $< $@

$(TARGET_STUB).elf: $(FILES_STUB_OBJ) Makefile
	@echo $(@F)
	@$(CC) $(FILES_STUB_OBJ) $(LDFLAGS_STUB) -o $@

$(TARGET_APP)_nopax.elf: $(FILES_SRC_OBJ) newrvl.ld $(AGENT)/libhbcagent.a
	@echo $(@F)
	@$(CC) $(FILES_SRC_OBJ) $(LDFLAGS_APP) -o $@
	@$(MEM1_CHECK)

# What .bss, libogc's 64 KiB kernel heap and zlib's pool (zmem.c) leave of
# MEM1. Without room the pool goes to MEM2, where zlib is slower.
define MEM1_CHECK
at() { $(PREFIX)nm $@ | sed -n "s/ . $$1\$$//p"; }; \
pool=$$(( $$(sed -n 's/^#define ZMEM_SIZE (\(.*\))$$/\1/p' $(DIR_SRC)/zmem.c) )); \
spare=$$((0x$$(at __Arena1Hi) - 0x$$(at __Arena1Lo) - 65536 - pool)); \
if [ $$spare -lt 0 ]; then \
	echo "warning: zlib's pool goes to MEM2, $$((-spare)) bytes too big for the MEM1 left after .bss"; \
elif [ $$spare -lt 16384 ]; then \
	echo "warning: only $$spare bytes of MEM1 left after .bss, libogc's heap and zlib's pool"; \
fi
endef

# make memmap: each symbol's address, size, section and object file, from
# the map (tools/memmap.py).
memmap: $(TARGET_APP)_nopax.elf
	@NM="$(PREFIX)nm" "$(PYTHON)" ../../tools/memmap.py $(TARGET_APP).map $< > $(TARGET_APP)_memmap.csv
	@echo $(TARGET_APP)_memmap.csv

$(AGENT)/libhbcagent.a: FORCE
	@$(MAKE) --no-print-directory -C $(AGENT) EXTRA_CFLAGS="$(EXTRA_CFLAGS)"

.PHONY: FORCE
FORCE:

# The title ID (config.h), four characters: rewritten only when TITLE
# changes, so a change rebuilds what uses it and nothing else.
TITLE ?= OHBC
TITLE_HEX := $(shell printf '%s' '$(TITLE)' | od -An -tx1 | tr -dc 0-9a-f)
title_id.h: FORCE
	@[ $$(printf '%s' '$(TITLE)' | wc -c) -eq 4 ] || { echo "TITLE must be 4 characters"; exit 1; }
	@echo '#define MY_TITLEID 0x00010001$(TITLE_HEX)ull' > $@.tmp
	@cmp -s $@.tmp $@ || { mv $@.tmp $@; echo "title ID 00010001-$(TITLE_HEX) ($(TITLE))"; }
	@rm -f $@.tmp

$(FILES_SRC_OBJ) $(FILES_STUB_OBJ): title_id.h

# make BSS_PAD=N, test builds only: N more bytes of .bss, so a test can move
# the end of .bss (tests/dolphin/dolphin_bss_sweep.py). The version says so.
BSS_PAD ?= 0
$(DIR_BUILD)/bss_pad.h: FORCE
	@echo '#define BSS_PAD $(BSS_PAD)' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

$(DIR_BUILD)/main.o: $(DIR_BUILD)/bss_pad.h

# The version HBC reports (CHANNEL_BUILD_STR): the release in config.h, and
# between releases "+<commits since the release's bump>.g<hash>", ".dirty"
# for uncommitted changes, so every test build names itself. Rewritten only
# when it changes; only the files that include it rebuild.
build_tag.h: FORCE
	@rel=$$(sed -n 's/^#define CHANNEL_VERSION_STR "\(.*\)"$$/\1/p' config.h); \
	bump=$$(git log -1 --format=%H -G'CHANNEL_VERSION_STR' -- config.h 2>/dev/null); \
	n=$$(git rev-list --count $$bump..HEAD 2>/dev/null); \
	hash=$$(git rev-parse --short HEAD 2>/dev/null); \
	git diff --quiet HEAD -- . ../../sdk 2>/dev/null; dirty=$$?; \
	tag=$$rel; \
	if [ -n "$$hash" ] && [ "$$n" != 0 -o $$dirty != 0 ]; then tag="$$rel+$${n:-0}.g$$hash"; fi; \
	if [ -n "$$hash" ] && [ $$dirty != 0 ]; then tag="$$tag.dirty"; fi; \
	if [ "$(BSS_PAD)" != 0 ]; then tag="$$tag.pad$(BSS_PAD)"; fi; \
	echo "#define CHANNEL_BUILD_STR \"$$tag\"" > $@.tmp; \
	cmp -s $@.tmp $@ || { mv $@.tmp $@; echo "build $$tag"; }; \
	rm -f $@.tmp

$(TARGET_APP).elf: $(TARGET_APP)_nopax.elf
	@$(WIIPAX) -s devkitppc $< $@

$(TARGET_CHAN).elf: $(TARGET_APP)_nopax.elf
	@echo $(@F)
	@$(WIIPAX) -s dkppcchannel $< $@

$(DIR_BUILD)/$(TARGET_STUB)_bin.o: $(TARGET_STUB).bin
	@echo $(@F)
	@$(BIN2S) -a 32 $< | $(CC) -x assembler-with-cpp -c -o $@ -

$(BANNER_BIN):
	@$(MAKE) -C banner

$(BANNER_OBJ): $(BANNER_BIN)
	@echo $(@F)
	@$(BIN2S) -a 32 $< | $(CC) -x assembler-with-cpp -c -o $@ -
	@echo "extern const u8 $(<F:%.bin=%_bin)[];" > $(@:%.o=%.h)
	@echo "extern const u8 $(<F:%.bin=%_bin)_end;" >> $(@:%.o=%.h)
	@echo "extern const u32 $(<F:%.bin=%_bin)_size;" >> $(@:%.o=%.h)

$(DIR_BUILD)/%_png.o: $(DIR_DATA)/%.png
	@echo $(@F)
	@$(BIN2S) -a 32 $< | $(CC) -x assembler-with-cpp -c -o $@ -
	@echo "extern const u8 $(<F:%.png=%_png)[];" > $(@:%.o=%.h)
	@echo "extern const u8 $(<F:%.png=%_png)_end;" >> $(@:%.o=%.h)
	@echo "extern const u32 $(<F:%.png=%_png)_size;" >> $(@:%.o=%.h)

$(DIR_BUILD)/%_ttf.o: $(DIR_DATA)/%.ttf
	@echo $(@F)
	@$(BIN2S) -a 32 $< | $(CC) -x assembler-with-cpp -c -o $@ -
	@echo "extern const u8 $(<F:%.ttf=%_ttf)[];" > $(@:%.o=%.h)
	@echo "extern const u8 $(<F:%.ttf=%_ttf)_end;" >> $(@:%.o=%.h)
	@echo "extern const u32 $(<F:%.ttf=%_ttf)_size;" >> $(@:%.o=%.h)

$(DIR_BUILD)/%_mo.o: $(DIR_BUILD)/%.mo
	@echo $(@F)
	@$(BIN2S) -a 32 $< | $(CC) -x assembler-with-cpp -c -o $@ -
	@echo "extern const u8 $(<F:%.mo=%_mo)[];" > $(@:%.o=%.h)
	@echo "extern const u8 $(<F:%.mo=%_mo)_end;" >> $(@:%.o=%.h)
	@echo "extern const u32 $(<F:%.mo=%_mo)_size;" >> $(@:%.o=%.h)

$(DIR_BUILD)/%.mo: $(DIR_BUILD)/%.enc.po
	@echo $(@F)
	@msgfmt --no-hash -o $@ $<

$(DIR_BUILD)/%.enc.po: $(DIR_I18N)/%.po
	@echo $(@F)
	@msgconv -t $(ENCODING) -o $@ $<

$(DIR_BUILD)/%.o: $(DIR_STUB)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS_STUB) -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(DIR_STUB)/%.S
	@echo $(@F)
	@$(CC) $(ASFLAGS) -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(DIR_SRC)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/mboard.o: $(MBOARD)/mboard.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -DMBOARD_NO_OGC -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/mii.o: $(MII)/mii.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/miidraw.o: $(MII)/miidraw.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/miibody.o: $(MII)/miibody.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/miifx.o: $(MII)/miifx.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/usbguard.o: $(USBGUARD)/usbguard.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(KBD)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(WIIFMT)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(LYTGX)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

$(DIR_BUILD)/%.o: $(KBDUI)/%.c
	@echo $(@F)
	@$(CC) $(CFLAGS) -O2 -MMD -MP -MF $(@:%.o=%.d) -c $< -o $@

-include $(FILES_SRC_OBJ:%.o=%.d) $(FILES_STUB_OBJ:%.o=%.d)

clean:
	rm -f title_id.h build_tag.h
	rm -rf $(DIR_BUILD) \
		*.elf *.dol *.bin *.map *_memmap.csv i18n/merge/* $(POTPL).gen
	@$(MAKE) -C banner clean

wiiload:
	@$(MAKE) --no-print-directory all
	@$(DEVKITPPC)/bin/wiiload $(TARGET_APP).elf

upload: wiiload

$(POTPL).gen: source/*.c
	@echo "GETTEXT $(POTPL).gen"
	@xgettext --from-code=UTF-8 -C -o $(POTPL).gen --keyword=_ --keyword=N_ source/*.c
	@sed -i.bak s/CHARSET/UTF-8/g $(POTPL).gen

$(POTPL): $(POTPL).gen
	@echo "MERGE $(POTPL_MRG)"
	@msgmerge $(POTPL) $(POTPL).gen > $(POTPL_MRG)
	@mv -v $(POTPL_MRG) $(POTPL)
	@rm $(POTPL).gen.bak

genmsgs: $(POTPL)
msgmerge: $(POTPL) $(FILES_PO_MRG)
movemerge:
	@mv -v i18n/merge/* i18n

msgupdate: msgmerge movemerge msgstats

%.postats: %.po
	@echo -n "$<: "
	@msgfmt --statistics -o /dev/null $<

msgstats: $(FILES_PO:%.po=%.postats)
msgmergestats: msgmerge $(FILES_PO_MRG:%.po=%.postats)

$(DIR_I18N)/merge/%.po : $(DIR_I18N)/%.po $(POTPL)
	@[ ! -d $(DIR_I18N)/merge ] && mkdir -p $(DIR_I18N)/merge || true
	@echo "MERGE $(@F)"
	@msgmerge -o $@ $(@:$(DIR_I18N)/merge/%.po=$(DIR_I18N)/%.po) $(POTPL)

gdb:
	$(GDB) -n $(TARGET_APP)_nopax.elf

debug:
	$(GDB) -n $(TARGET_APP)_nopax.elf -x gdb.txt

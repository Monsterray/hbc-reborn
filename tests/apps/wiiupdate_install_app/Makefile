ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment.")
endif

PREFIX = $(DEVKITPPC)/bin/powerpc-eabi-
CC = $(PREFIX)gcc
AR = $(PREFIX)ar
ELF2DOL := $(firstword $(wildcard $(DEVKITPRO)/tools/bin/elf2dol.exe) $(DEVKITPRO)/tools/bin/elf2dol)

# The test key's header (git-ignored; tools/wadsign.py pubkey KEY.pem > it). Never the
# project's key.
KEY_HEADER ?= ../../../keys/pr16-test-pubkey.h
ifeq ($(wildcard $(KEY_HEADER)),)
$(error "$(KEY_HEADER) is missing: tools/wadsign.py keygen keys/pr16-test.pem, then pubkey")
endif

# The IOS patches update.c uses, as channelapp builds them.
APPSRC = ../../../channel/channelapp/source

# sdk/wiiupdate and the mbedTLS it carries, built as channel/channelapp/Makefile does.
WIIUPDATE = ../../../sdk/wiiupdate
WIIUPDATE_SRC = $(wildcard $(WIIUPDATE)/*.c)
WIIUPDATE_OBJ = $(WIIUPDATE_SRC:$(WIIUPDATE)/%.c=build/wiiupdate_%.o)
MBEDTLS = $(WIIUPDATE)/mbedtls
MBEDTLS_SRC = $(wildcard $(MBEDTLS)/library/*.c)
MBEDTLS_OBJ = $(MBEDTLS_SRC:$(MBEDTLS)/library/%.c=build/mbedtls/%.o)
MBEDTLS_FLAGS = -I$(WIIUPDATE) -I$(MBEDTLS)/include -DMBEDTLS_CONFIG_FILE=\"hbc_mbedtls_config.h\"

MACHDEP = -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
CFLAGS = $(MACHDEP) -Os -Wall $(EXTRA_CFLAGS) -I$(WIIUPDATE) -I$(APPSRC) -DTEST_KEY_HEADER=\"$(KEY_HEADER)\" \
	-I$(DEVKITPRO)/libogc/include -I$(DEVKITPRO)/portlibs/ppc/include
LDFLAGS = -mrvl -mcpu=750 -meabi -mhard-float -Wl,-z,noexecstack \
	-Lbuild -L$(DEVKITPRO)/libogc/lib/wii -L$(DEVKITPRO)/portlibs/ppc/lib

wiiupdate_install_app.dol: wiiupdate_install_app.elf
	$(ELF2DOL) $< $@

wiiupdate_install_app.elf: build/main.o build/nandperm.o build/sigscan.o $(WIIUPDATE_OBJ) build/libmbedtls.a
	$(CC) $(MACHDEP) $(LDFLAGS) build/main.o build/nandperm.o build/sigscan.o $(WIIUPDATE_OBJ) -lmbedtls -lfat -lwiiuse -lbte -logc -lm -o $@

build/nandperm.o build/sigscan.o: build/%.o: $(APPSRC)/%.c
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/main.o: main.c $(WIIUPDATE)/wiiupdate.h $(KEY_HEADER)
	@mkdir -p build
	$(CC) $(CFLAGS) -Wextra -c $< -o $@

build/wiiupdate_%.o: $(WIIUPDATE)/%.c $(WIIUPDATE)/wiiupdate.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(MBEDTLS_FLAGS) -c $< -o $@

build/mbedtls/%.o: $(MBEDTLS)/library/%.c $(WIIUPDATE)/hbc_mbedtls_config.h
	@mkdir -p build/mbedtls
	$(CC) $(CFLAGS) $(MBEDTLS_FLAGS) -c $< -o $@

build/libmbedtls.a: $(MBEDTLS_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

clean:
	rm -rf build wiiupdate_install_app.elf wiiupdate_install_app.dol

.PHONY: clean

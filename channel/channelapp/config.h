#ifndef _CONFIG_H_
#define _CONFIG_H_

#define CHANNEL_VERSION_DATE 202611091200llu
#define CHANNEL_VERSION_STR "1.15.22"

//#define DEBUG_APP
//#define DEBUG_STUB

#define ENABLE_WIDESCREEN
#define ENABLE_SCREENSHOTS
#define ENABLE_UPDATES
//#define FORCE_LANG CONF_LANG_JAPANESE

#ifdef DEBUG_APP
void gprintf_enable(int enable);
int gprintf(const char *format, ...) __attribute__ ((format (printf, 1, 2)));
void hexdump(const void *d, int len);
void memstats(int reset);
#define CHKBUFACC(access, ptr, len) \
	do { \
		if ((access < ptr) || (access >= ptr + len)) \
			gprintf("WARNING: buffer access out of range: %s:%d\n", __FILE__, __LINE__); \
	} while (0)
#else
#define gprintf(...)
#define hexdump(...)
#define memstats(...)
#define gprintf_enable(...)
#define CHKBUFACC(...)
#endif

// A few events, always logged: they go to the HOME menu's DEV > Log (the
// agent keeps stdout) and, with Log to PC, to `hbc.py log`. gprintf is the
// debug build's chatter and compiles to nothing in a release.
#define hlog(...) printf(__VA_ARGS__)

// Updates (source/update.c): the GitHub repository whose releases carry
// the channel's WAD, hbc-reborn-VERSION-TITLE.wad, and beside it the detached
// signature, the same name plus .sig (tools/wadsign.py, tools/release_sign.py).
// HBC looks for an asset ending in -TITLE.wad; the prefix is free.
#define UPDATE_OWNER "Monsterray"
#define UPDATE_REPO "hbc-reborn"
// The public key those signatures are checked against: an uncompressed
// NIST P-256 point, 04 || X || Y (`tools/wadsign.py pubkey KEY.pem`). This
// is the project's release key; its private half stays with the owner, off
// every repository and CI. All zeros would mean no key: no update check.
// A test build (tests/apps/wiiupdate_install_app) names a header of its own that
// defines UPDATE_PUBLIC_KEY, with -DUPDATE_KEY_HEADER=\"keys/test.h\"; no
// release build sets it.
#ifdef UPDATE_KEY_HEADER
#include UPDATE_KEY_HEADER
#else
#define UPDATE_PUBLIC_KEY { \
	0x04, \
	0xaf, 0xea, 0xf1, 0xc9, 0x97, 0x46, 0x08, 0xe1, 0x31, 0xd3, 0x78, 0xe1, 0x82, 0x3c, 0x88, 0xca, \
	0x4c, 0x0b, 0x4d, 0x63, 0x7b, 0x0a, 0x50, 0xdb, 0xc8, 0xd7, 0x6e, 0xd9, 0x95, 0xc1, 0xef, 0xa2, \
	0x58, 0xd2, 0x66, 0x0f, 0xfa, 0x2f, 0x90, 0x26, 0xf0, 0x65, 0x9f, 0x79, 0xe7, 0xc8, 0xd6, 0x96, \
	0x48, 0x8e, 0x63, 0x0c, 0xbc, 0xd8, 0x60, 0x39, 0xd8, 0x7d, 0x41, 0xcb, 0x5b, 0x7b, 0x83, 0xf1 }
#endif

#define USBGECKO_CHANNEL 1

#define STUB_MAGIC 0x4c4f41444b544858ull
#define STUB_ADDR_MAGIC ((u64 *) 0x80002f00)
#define STUB_ADDR_TITLE ((u64 *) 0x80002f08)

#define BOOTMII_IOS 254
#define TITLEID_BOOTMII (0x0000000100000000LL | BOOTMII_IOS)

#define PREFERRED IOS_GetPreferredVersion()
#define UNCHANGED IOS_GetVersion()

// The channel's title ID. OHBC by default; `make -C channel TITLE=LULZ`
// builds one that installs over the original Homebrew Channel (LULZ), so a
// Wii has only one. The Makefile writes it to title_id.h.
#if defined(__has_include)
#if __has_include("title_id.h")
#include "title_id.h"
#endif
#endif
#ifndef MY_TITLEID
#define MY_TITLEID 0x000100014f484243ull
#endif
#define STUB_LOAD_IOS_VERSION UNCHANGED
#define APPS_IOS_VERSION PREFERRED

#define VIEW_Z_ORIGIN -420

#define GFX_ORIGIN_STACK_SIZE 16

// peak bubbles
#define MAX_BUBBLE_COUNT 20
// minimum bubbles
#define MIN_BUBBLE_COUNT 4
// cycle time in minutes
#define BUBBLE_TIME_CYCLE (60*24)
// time (in minutes, inside cycle) of minimum bubbles
#define BUBBLE_MIN_TIME (60*4)
// time (in minutes) offset from BUBBLE_MIN_TIME of maximum bubbles
#define BUBBLE_MAX_OFFSET (60*12)
// bubble size
#define BUBBLE_SIZE_MIN 0.4
#define BUBBLE_SIZE_MAX 1.0
// bubble pop radius modifier
#define BUBBLE_POP_RADIUS 0.8
// bubble pop generates this many bubbles
#define BUBBLE_POP_MAX 10
#define BUBBLE_POP_MIN 5
// bubble pop sub-bubble size
#define BUBBLE_POP_SIZE_MIN 0.2
#define BUBBLE_POP_SIZE_MAX 0.4
// bubble pop spread out range
#define BUBBLE_POP_SPREAD_X 40
#define BUBBLE_POP_SPREAD_Y 30

#define IRAND(max) ((int) ((float) (max) * (rand () / (RAND_MAX + 1.0))))
#define FRAND(max) ((max) * (rand () / (RAND_MAX + 1.0)))

#define WIDGET_DISABLED_COLOR 0xFFFFFF54

#define DIALOG_MASK_COLOR 0x101010a0

#define TEX_LAYER_WIDGETS 2
#define TEX_LAYER_DIALOGS 30

#define TEX_LAYER_CURSOR 80

#define APP_ENTRY_ICON_X 8
#define APP_ENTRY_ICON_Y 8
#define GRID_APP_ENTRY_ICON_X 8
#define GRID_APP_ENTRY_ICON_Y 8
#define APP_ENTRY_ICON_WIDTH 128
#define APP_ENTRY_ICON_HEIGHT 48
#define APP_ENTRY_TEXT1_X 156
#define APP_ENTRY_TEXT1_Y 8
#define APP_ENTRY_TEXT2_X 156
#define APP_ENTRY_TEXT2_Y 54

#define MAX_ENTRIES 1024

#define TCP_CONNECT_TIMEOUT 5000
#define TCP_BLOCK_SIZE (16 * 1024)
#define TCP_BLOCK_RECV_TIMEOUT 10000
#define TCP_BLOCK_SEND_TIMEOUT 4000

#define WIILOAD_MIN_VERSION 0x0005
#define ARGS_MAX_LEN 1024

#define LD_TCP_PORT 4299
// A 16-level rm -r (op E, the deepest devfile allows) used 6344 bytes of 8 KB
// on the bench Wii (1.14.16): 12 KB keeps a margin for libfat.
#define LD_THREAD_STACKSIZE (1024 * 12)
#define LD_THREAD_PRIO 48
#define LD_TIMEOUT 3000
// A request header must arrive this soon after the connection is accepted.
#define LD_HEADER_TIMEOUT 2000
// Compressed Wiiload uploads are received and inflated in pieces this size.
#define LD_STREAM_CHUNK (16 * 1024)
#define LD_MIN_ADDR 0x80003400
#define LD_MAX_ADDR (BASE_ADDR - 1 - ARGS_MAX_LEN)
#define LD_MAX_SIZE (LD_MAX_ADDR - LD_MIN_ADDR)
#define LD_ARGS_ADDR (LD_MAX_ADDR + 1)

#define HTTP_THREAD_STACKSIZE (1024 * 8)
#define HTTP_THREAD_PRIO 48
#define HTTP_TIMEOUT 30000

#define MANAGE_THREAD_STACKSIZE (1024 * 16)
#define MANAGE_THREAD_PRIO 48

#define APPENTRY_THREAD_STACKSIZE (1024 * 16)
#define APPENTRY_THREAD_PRIO 62

// TLS's handshake (sdk/wiiupdate) needs a deep stack; it is taken from the
// heap only while a check, download or install runs.
#define UPDATE_THREAD_STACKSIZE (1024 * 128)
#define UPDATE_THREAD_PRIO 58

#define FORCE_INLINE __attribute__((always_inline))

#endif

/* The prelude of each file that builds an agent source on the PC (agent_tu.c,
 * overlay_tu.c, draw_tu.c): the C library first, then the libogc stub
 * (ogc/ogc_stub.h), then the few C library calls the stub takes over, so a
 * scenario sees them and the PC is left alone: exit() and the agent's way out
 * end the scenario instead of the process, usleep() moves the stub's clock,
 * and the SD card's calls fail as with no card. */

#ifndef HBC_AGENT_OGC_HOST_H
#define HBC_AGENT_OGC_HOST_H

#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "ogc_stub.h"

/* What the stub saw, and what a scenario steers. ogc_stub.c, stub_reset(). */
typedef struct {
	char calls[4096];         /* the steered and checked calls, in order, each "name " */
	int threads;              /* LWP_CreateThread calls */
	void *(*last_entry)(void *);
	int wiispk_play;          /* what wiispk_play returns */
	bool wpad_up[4];          /* WPAD_Probe answers WPAD_ERR_NONE */
	WPADData wpad[4];         /* what WPAD_Data gives a remote that is up */
	u32 down[4];              /* WPAD_ButtonsDown, for one scan */
	void *shown;              /* VIDEO_GetCurrentFramebuffer() */
	GXRModeObj mode;          /* VIDEO_GetPreferredMode() */
	int vsyncs, vsync_limit;  /* past the limit, the scenario ends (STUB_OUT_VSYNC) */
	u64 now;                  /* the time base */
	u32 arena2_hi;
	u32 prii_at_reset, prii_at_leave;   /* Priiloader's word (0x8132fffb) at those calls */
	u16 menu;                 /* the Wii Menu's TMD version (ES_GetStoredTMD); 0: no TMD */
	char model[16];           /* setting.txt's MODEL (ISFS_Read); "": no setting.txt */
	void (*tick)(void);       /* called as usleep() and net_poll() move the clock */
	s32 net;                  /* net_get_status(); not 0: accept fails too */
	int net_starts;           /* netjoin_start()s that got as far as its memory (none is left) */
	u64 net_start_at;         /* the first one */
	int net_deinits, net_closes;
	u32 bound;                /* net_bind()'s address, and its calls */
	int binds;
	bool vwii;                /* agent_vwii(): HW_CHIPREVID read, and a Wii U's */
} stub_state;
extern stub_state stub;
void stub_reset(void);
void stub_call(const char *name);

/* exit(), agent_leave(), __reload() and too many frames end a scenario by
 * longjmp to stub_out, with what ended it. */
enum { STUB_OUT_EXIT = 1, STUB_OUT_LEAVE, STUB_OUT_RELOAD, STUB_OUT_VSYNC };
extern jmp_buf stub_out;

/* The Wii's MEM1 and MEM2 at their cached (0x80000000, 0x90000000) and
 * uncached (0xc0000000, 0xd0000000) addresses, one memory under both, as the
 * agent's fixed addresses and agent_cached()/agent_uncached() need. False
 * where the PC cannot map them (macOS keeps the low 4 GiB unmapped). */
bool wii_mem_map(void);

__attribute__((noreturn)) void stub_exit(int code);
int stub_atexit(void (*fn)(void));
int stub_usleep(unsigned us);
int stub_access(const char *path, int mode);
int stub_mkdir(const char *path, int mode);
int stub_statvfs(const char *path, struct statvfs *st);
#define exit(code) stub_exit(code)
#define atexit(fn) stub_atexit(fn)
#define usleep(us) stub_usleep(us)
#define access(path, mode) stub_access(path, mode)
#define mkdir(path, mode) stub_mkdir(path, mode)
#define statvfs(path, st) stub_statvfs(path, st)

#define CHECK(cond, ...) do { \
		if (cond) { printf("  PASS: " __VA_ARGS__); printf("\n"); } \
		else { printf("  FAIL: " __VA_ARGS__); printf("\n"); failures++; } \
	} while (0)
extern int failures;

#endif

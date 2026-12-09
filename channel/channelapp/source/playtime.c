// The Wii Menu's play record, and HBC's own play log on the Message Board.
//
// The Wii Menu writes play_rec.dat when it launches a title and logs it to
// the Message Board at its next start. HBC spoils that record, as it always
// has: one record cannot tell HBC from the apps it runs. Instead HBC logs
// each session itself, straight into the Message Board's play log in
// cdb.vff (sdk/mboard's mboard_play_vff(), docs/mboard/play-log.md): its own time in the menu, and
// each app it launched, timed from the launch to HBC's return. A pending
// launch is kept in HBC's data folder so it survives the app.
//
// cdb.vff belongs to the Wii Menu; IOS refuses HBC its folder. With AHBPROT,
// HBC lifts IOS's NAND permission check for the moment it writes, and puts
// it back. Without AHBPROT, or from a DOL with no installed title, there is
// no play log.

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <malloc.h>
#include <network.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../config.h"
#include "mboard.h"
#include "devnet.h"
#include "bootlog.h"
#include "isfs.h"
#include "nandperm.h"
#include "playtime.h"
#include "title.h"

static char _playtime_path[] __attribute__((aligned(32))) =
	"/title/00000001/00000002/data/play_rec.dat";
static char cdb_path[] __attribute__((aligned(32))) =
	"/title/00000001/00000002/data/cdb.vff";
static char wiiid_path[] __attribute__((aligned(32))) =
	"/title/00000001/00000002/data/nocopy/cdbwiiid.dat";

#define PLAYTIME_THREAD_PRIO 40
#define PLAYTIME_STACK (16 * 1024)

// A play record the Wii Menu wrote this long before HBC started means the
// Wii Menu launched HBC (and not HBC's reload stub, after an app).
#define FROM_MENU_TICKS (120 * MBOARD_TICKS_PER_SEC)
// No app session is logged as longer than this: the clock was likely changed.
#define MAX_SESSION_TICKS (24 * 3600 * MBOARD_TICKS_PER_SEC)

// playlog.bin: a new layout gets a new magic. 'HBPL' (to 1.16.6) held a
// 40-unit name, 120 bytes; 'HBP2' the two-line name, 128 bytes. state_get
// refuses another size or magic (tests/host/test_mboard.py).
#define STATE_MAGIC 0x48425032  // 'HBP2'

typedef struct {
	u32 magic;
	u32 pending;  // an app was launched and has not come back yet
	u32 wiiload;  // sent over Wiiload: its agent may name it better
	mboard_session app;
} state;

static void folder_id(char *id, const char *dir);

static lwp_t pt_thread = LWP_THREAD_NULL;
static u8 pt_stack[PLAYTIME_STACK] ATTRIBUTE_ALIGN(32);
static u64 hbc_boot, session_start;

// ---- cdb.vff through IOS --------------------------------------------------

#define BOUNCE (8 * 1024)
static u8 bounce[BOUNCE] ATTRIBUTE_ALIGN(32);

static int ios_read(void *ctx, u32 off, void *buf, u32 len) {
	s32 fd = (s32) ctx;
	u8 *out = buf;

	while (len) {
		u32 n = len < BOUNCE ? len : BOUNCE;
		if (IOS_Seek(fd, off, SEEK_SET) != (s32) off || IOS_Read(fd, bounce, n) != (s32) n)
			return -1;
		memcpy(out, bounce, n);
		out += n;
		off += n;
		len -= n;
	}
	return 0;
}

static int ios_write(void *ctx, u32 off, const void *buf, u32 len) {
	s32 fd = (s32) ctx;
	const u8 *in = buf;

	while (len) {
		u32 n = len < BOUNCE ? len : BOUNCE;
		memcpy(bounce, in, n);
		if (IOS_Seek(fd, off, SEEK_SET) != (s32) off || IOS_Write(fd, bounce, n) != (s32) n)
			return -1;
		in += n;
		off += n;
		len -= n;
	}
	return 0;
}

static void log_session(const mboard_session *s) {
	static u8 dat[0x40] ATTRIBUTE_ALIGN(32);
	u8 mac[6];
	mboard_io io;
	int patched, res;
	s32 fd, got = 0;

	if (!nand_ahbprot() || !title_get_path()[0] || s->end <= s->start)
		return;
	patched = nand_unlock();
	// The console ID as the Wii Menu takes it: cdbwiiid.dat when it is its
	// 0x28 bytes, else from the wireless MAC (mboard_wiiid).
	fd = IOS_Open(wiiid_path, IPC_OPEN_READ);
	if (fd >= 0) {
		got = IOS_Read(fd, dat, sizeof(dat));
		IOS_Close(fd);
	}
	if (got != 0x28 && net_get_mac_address(mac) == 0) {
		mboard_wiiid(mac, dat);
		got = 0x28;
	}
	fd = got == 0x28 ? IOS_Open(cdb_path, IPC_OPEN_RW) : -1;
	if (got != 0x28) {
		res = -1;
		hlog("Play log: no console ID (no cdbwiiid.dat, no MAC)\n");
	} else if (fd < 0) {
		res = fd;
		hlog("Play log: cannot open the Message Board (%d)\n", (int) fd);
	} else {
		io.ctx = (void *) fd;
		io.read = ios_read;
		io.write = ios_write;
		res = mboard_play_vff(&io, s, gettime(), dat);
		IOS_Close(fd);
		hlog("Play log: %u min, %s\n", (unsigned) ((s->end - s->start) / MBOARD_TICKS_PER_SEC / 60),
			 mboard_strerror(res));
	}
	if (patched)
		nand_relock();
	devnet_boot_mark(res >= 0 ? "playlog_logged" : "playlog_failed");
}

// ---- HBC's state: a launch that has not come back yet ---------------------

static void state_path(char *buf, size_t size) {
	snprintf(buf, size, "%s/playlog.bin", title_get_path());
}

static bool state_get(state *st) {
	STACK_ALIGN(char, path, 64, 32);
	u8 *buf = NULL;
	s32 n;

	if (!title_get_path()[0])
		return false;
	state_path(path, 64);
	n = isfs_get(path, &buf, sizeof(*st), sizeof(*st), false);
	if (n == sizeof(*st))
		memcpy(st, buf, sizeof(*st));
	free(buf);
	return n == sizeof(*st) && st->magic == STATE_MAGIC;
}

static void state_put(const state *st) {
	STACK_ALIGN(char, path, 64, 32);
	static state copy ATTRIBUTE_ALIGN(32);

	if (!title_get_path()[0])
		return;
	state_path(path, 64);
	copy = *st;
	isfs_put(path, &copy, sizeof(copy));
}

// ---- The Wii Menu's play record -------------------------------------------

static bool record_valid(const u8 *r) {
	u32 sum = 0, i;

	for (i = 1; i < 32; ++i)
		sum += *(const u32 *) (r + 4 * i);
	return sum && sum == *(const u32 *) r;
}

// Spoil the Wii Menu's record (so it cannot log HBC too), and tell whether
// it was a fresh one for this start: then the Wii Menu launched HBC, at the
// time it gives.
static bool playtime_clear(bool *from_menu, u64 *menu_start) {
	static u8 rec[128] __attribute__((aligned(32)));
	s32 res;
	s32 pt_fd = -1;

	*from_menu = false;
	pt_fd = IOS_Open(_playtime_path, IPC_OPEN_RW);
	if (pt_fd < 0) {
		gprintf("playtime open failed: %d\n", pt_fd);
		return false;
	}
	if (IOS_Read(pt_fd, rec, sizeof(rec)) == sizeof(rec) && record_valid(rec)) {
		u64 start = *(u64 *) (rec + 0x58);
		if (start <= hbc_boot && hbc_boot - start < FROM_MENU_TICKS) {
			*from_menu = true;
			*menu_start = start;
		}
	}
	IOS_Seek(pt_fd, 0, SEEK_SET);
	memset(rec, 0, 4);
	res = IOS_Write(pt_fd, rec, 4);
	IOS_Close(pt_fd);
	if (res != 4) {
		gprintf("error destroying playtime (%d)\n", res);
		return false;
	}
	return true;
}

static void *playtime_func(void *arg) {
	bool from_menu;
	u64 menu_start = 0;
	state st;

	(void) arg;
	bootlog_thread("play");
	devnet_boot_mark(BOOTLOG("playtime_clear (NAND)", playtime_clear(&from_menu, &menu_start)) ?
					 "playtime_cleared" : "playtime_failed");
	session_start = from_menu ? menu_start : hbc_boot;

	// An app HBC launched: back through HBC's reload stub, it ran until this
	// start. After the Wii Menu (the app went there, or the Wii was off), its
	// end is unknown, so it is not logged.
	if (state_get(&st) && st.pending) {
		st.pending = 0;
		state_put(&st);
		st.app.end = hbc_boot;
		// A Wiiload upload with the agent named itself in its kept log.
		if (st.wiiload && devnet_lastlog_app()) {
			mboard_play_name(st.app.name, devnet_lastlog_app());
			folder_id(st.app.id, devnet_lastlog_app());
		}
		if (from_menu)
			hlog("Play log: the last app's end is unknown (the Wii Menu ran since)\n");
		else if (st.app.end > st.app.start && st.app.end - st.app.start < MAX_SESSION_TICKS)
			log_session(&st.app);
	}
	return NULL;
}

void playtime_destroy(u64 started) {
	if (pt_thread != LWP_THREAD_NULL)
		return;
	hbc_boot = session_start = started;
	if (LWP_CreateThread(&pt_thread, playtime_func, NULL, pt_stack, PLAYTIME_STACK,
			PLAYTIME_THREAD_PRIO) < 0) {
		pt_thread = LWP_THREAD_NULL;
		playtime_func(NULL);
	}
}

void playtime_wait(void) {
	if (pt_thread == LWP_THREAD_NULL)
		return;
	LWP_JoinThread(pt_thread, NULL);
	pt_thread = LWP_THREAD_NULL;
}

// ---- Leaving HBC ----------------------------------------------------------

// A six-character ASCII ID from the app's folder: the Message Board shows
// only the name, and HBC combines a day's sessions of the same name and ID.
static void folder_id(char *id, const char *dir) {
	int n = 0;

	memset(id, 0, 6);
	for (; dir && *dir && n < 6; ++dir) {
		char c = *dir;
		if (c >= 'a' && c <= 'z')
			c -= 32;
		if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
			id[n++] = c;
	}
	if (!n)
		memcpy(id, "HBAPP", 5);
}

void playtime_leave(const char *app_name, const char *app_dir) {
	mboard_session hbc;
	u64 now = gettime();
	u32 tid = (u32) (MY_TITLEID & 0xffffffff);
	state st;

	playtime_wait();
	if (!nand_ahbprot() || !title_get_path()[0])
		return;
	memset(&hbc, 0, sizeof(hbc));
	mboard_play_name(hbc.name, "Homebrew Channel");
	memcpy(hbc.id, &tid, 4);
	hbc.start = session_start;
	hbc.end = now;
	log_session(&hbc);

	if (app_name) {
		memset(&st, 0, sizeof(st));
		st.magic = STATE_MAGIC;
		st.pending = 1;
		mboard_play_name(st.app.name, app_name);
		folder_id(st.app.id, app_dir);
		st.wiiload = !app_dir || !app_dir[0];
		st.app.start = gettime();
		state_put(&st);
	}
}

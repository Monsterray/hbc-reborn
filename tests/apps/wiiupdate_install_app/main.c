// Install test for sdk/wiiupdate: the SAME verify and install steps as
// channel/channelapp/source/update.c's install_func, on blobs read from the SD
// card instead of downloaded (the download is tested by tests/apps/wiiupdate_app).
//
// Unlike tests/apps/wiiupdate_app this WRITES THE NAND (it installs a title). Run it
// only in a throwaway Dolphin profile (tests/dolphin/dolphin_wiiupdate_install.py) or,
// by hand, on the bench Wii (tests/wii/wii_wiiupdate.py --install, which backs the
// title up first and puts the installed version back after).
//
// The public key is the test key's (-DTEST_KEY_HEADER=..., see the Makefile),
// never the project's. sd:/wiiupdate_test/cases.txt:
//
//   mode dolphin|wii        dolphin: an install goes on when IOS can not be
//                           patched (Dolphin's ES does not check signatures);
//                           wii: it does not, as update.c
//   case NAME WAD SIG EXPECT   EXPECT is installed or refused
//
// Each case: signature, parse and version check, lift, install, restore, in update.c's order.
// It passes when the outcome is the expected one, a refused case left the
// title's version as it was, and an installed one made it the WAD's.
// Report: sd:/wiiupdate_test/install_result.txt, ending in "done".

#include <gccore.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "wiiupdate.h"
#include "nandperm.h"

extern void __exception_setreload(int t);

#include TEST_KEY_HEADER

#define OHBC_ID 0x000100014f484243ull
#define CASES "sd:/wiiupdate_test/cases.txt"

static const u8 test_key[WIIUPDATE_KEY_SIZE] = UPDATE_PUBLIC_KEY;
static FILE *report;

static void say(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	if (report) {
		va_start(ap, fmt);
		vfprintf(report, fmt, ap);
		va_end(ap);
		fflush(report);
	}
}

static u8 *slurp(const char *path, u32 *len)
{
	FILE *f = fopen(path, "rb");
	long n;
	u8 *p;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	p = n > 0 ? memalign(32, (size_t)n) : NULL;
	if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
		free(p);
		p = NULL;
	}
	fclose(f);
	*len = p ? (u32)n : 0;
	return p;
}

// What update.c's install_func does, with the SD card for the download.
// Returns 0 installed, else which step refused (text in why).
static int try_install(const u8 *wad, u32 wad_len, const u8 *sig, u32 sig_len, bool need_lift,
		       char *why, size_t why_len, int *lifted_out)
{
	char err[128] = "";
	int lifted;
	int r;

	*lifted_out = -1;
	if (wiiupdate_verify(test_key, sig, sig_len, wad, wad_len) < 0) {
		snprintf(why, why_len, "signature");
		return 1;
	}
	if (wiiupdate_wad_check(wad, wad_len, OHBC_ID, err, sizeof err) < 0) {
		snprintf(why, why_len, "precheck: %s", err);
		return 4;
	}
	lifted = nand_sigcheck_lift();
	*lifted_out = lifted;
	if (!lifted && need_lift) {
		snprintf(why, why_len, "ios_patch: %s", nand_sigcheck_refusal());
		return 2;
	}
	r = wiiupdate_wad_install(wad, wad_len, OHBC_ID, NULL, NULL, err, sizeof err);
	nand_sigcheck_restore();
	if (r < 0) {
		snprintf(why, why_len, "install: %s", err);
		return 3;
	}
	snprintf(why, why_len, "ok");
	return 0;
}

int main(void)
{
	void *xfb;
	GXRModeObj *rmode;
	FILE *cases;
	char line[600];
	bool need_lift = true;
	int n = 0, fails = 0;
	s32 v;

	__exception_setreload(5);
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	if (fatInitDefault()) {
		mkdir("sd:/wiiupdate_test", 0777);
		report = fopen("sd:/wiiupdate_test/install_result.txt", "w");
	}
	say("wiiupdate_install_app: IOS %d, AHBPROT %s, key set %d\n", IOS_GetVersion(),
	    nand_ahbprot() ? "open" : "closed", wiiupdate_key_is_set(test_key));
	v = wiiupdate_title_version(OHBC_ID);
	say("INFO OHBC version at start %d (0x%04x)\n", (int)v, (unsigned)v);
	v = wiiupdate_title_version(0x000100014c554c5aull);
	say("INFO LULZ version at start %d (0x%04x)\n", (int)v, (unsigned)v);

	cases = fopen(CASES, "r");
	if (!cases) {
		say("no %s\n", CASES);
		fails++;
	}
	while (cases && fgets(line, sizeof line, cases)) {
		char name[64], wadp[256], sigp[256], expect[16];
		char why[160];
		u8 *wad, *sig;
		u32 wad_len, sig_len;
		s32 before, after;
		bool want_install, ok;
		wiiupdate_wad info;
		int r, lifted;

		if (sscanf(line, "mode %15s", expect) == 1) {
			need_lift = strcmp(expect, "dolphin") != 0;
			say("INFO mode %s (an install %s IOS patched)\n", expect, need_lift ? "needs" : "does not need");
			continue;
		}
		if (sscanf(line, "case %63s %255s %255s %15s", name, wadp, sigp, expect) != 4)
			continue;
		n++;
		want_install = !strcmp(expect, "installed");
		wad = slurp(wadp, &wad_len);
		sig = slurp(sigp, &sig_len);
		before = wiiupdate_title_version(OHBC_ID);
		if (!wad || !sig) {
			say("RESULT %d %s FAIL could not read %s\n", n, name, !wad ? wadp : sigp);
			fails++;
			free(wad);
			free(sig);
			continue;
		}
		memset(&info, 0, sizeof info);
		wiiupdate_wad_parse(wad, wad_len, &info);
		r = try_install(wad, wad_len, sig, sig_len, need_lift, why, sizeof why, &lifted);
		after = wiiupdate_title_version(OHBC_ID);
		ok = want_install ? (r == 0 && after == info.version && after != before) : (r != 0 && after == before);
		say("RESULT %d %s %s expect=%s outcome=%d (%s) sites_lifted=%d wad_version=%u version %d -> %d\n", n, name,
		    ok ? "PASS" : "FAIL", expect, r, why, lifted, (unsigned)info.version, (int)before,
		    (int)after);
		if (!ok)
			fails++;
		free(wad);
		free(sig);
	}
	if (cases)
		fclose(cases);
	if (cases && need_lift) {
		// The scan only finds IOS's original bytes: a lift that was not put back
		// would show here as no site at all.
		int again = nand_sigcheck_lift();

		nand_sigcheck_restore();
		say("RESULT lift_restored %s sites_found_again=%d\n", again > 0 ? "PASS" : "FAIL", again);
		if (again <= 0)
			fails++;
	}
	v = wiiupdate_title_version(OHBC_ID);
	say("INFO OHBC version at end %d (0x%04x)\n", (int)v, (unsigned)v);
	say("fails: %d\n", fails);
	say("done\n");
	if (report) {
		fclose(report);
		fatUnmount("sd:");
	}
	return 0;
}

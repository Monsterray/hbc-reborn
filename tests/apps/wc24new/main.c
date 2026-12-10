// Test app for sdk/mboard's app messages: a channel's "New" on the Wii Menu
// (mboard_msg.icon_new, mboard_app_take; docs/mboard/README.md, "A
// channel's New").
//
// usage (argv from HBC: hbc.py send wc24new.dol ARGS..., or Wiiload):
//   wc24new.dol list                    read-only: every receive-box entry:
//                                       its id, flags, type, +0x78 (the
//                                       IconNew word) and app ID
//   wc24new.dol post CODE TEXT          an app message for CODE into this
//                                       Wii's receive box (mboard_post_msg)
//   wc24new.dol send WIINUMBER CODE TEXT the same to another Wii, by its
//                                       16-digit Wii number (mboard_send_msg)
//   wc24new.dol take CODE               mboard_app_take: prints each message
//                                       it took, and deletes them
// CODE: a title code as its four letters (LULZ, OHBC) or as hex with 0x
// (0x4c554c5a); for take, 0 is the running title's own. "\n" in TEXT is a
// new line. Each prints to the TV and to sd:/wc24new/result.txt, then the
// receive box as `list` shows it (send: the send box's count), ending with
// "done".

#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <fat.h>
#include <gccore.h>

#include "mboard.h"

extern void __exception_setreload(int t);

static FILE *report;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
	char t[1024];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(t, sizeof(t), fmt, ap);
	va_end(ap);
	printf("%s", t);
	if (report) {
		fputs(t, report);
		fflush(report);
	}
}

static u32 be32(const u8 *p) {
	return (u32) p[0] << 24 | (u32) p[1] << 16 | (u32) p[2] << 8 | p[3];
}

// A title code's four letters, or dots where they are not printable.
static const char *letters(u32 v, char out[5]) {
	int i;

	for (i = 0; i < 4; ++i) {
		char c = (char) (v >> (24 - 8 * i));
		out[i] = c >= 0x20 && c < 0x7f ? c : '.';
	}
	out[4] = 0;
	return out;
}

// "LULZ" or "0x4c554c5a"; -1 for anything else.
static int parse_code(const char *s, u32 *code) {
	char *end;

	if (!strncmp(s, "0x", 2) || !strncmp(s, "0X", 2) || !strcmp(s, "0")) {
		*code = (u32) strtoul(s, &end, 16);
		return *end ? -1 : 0;
	}
	if (strlen(s) != 4)
		return -1;
	*code = (u32) (u8) s[0] << 24 | (u32) (u8) s[1] << 16 | (u32) (u8) s[2] << 8 | (u8) s[3];
	return 0;
}

// NWC24GetMsgType() from the flags word.
static const char *msg_type(u32 flags) {
	static const char *const names[] = { "menu-shared", "app", "menu", "app-hidden" };

	if (!(flags & 1))
		return flags & 2 ? "public" : "?";
	return names[(flags & 4 ? 0 : 2) | (flags & 8 ? 0 : 1)];
}

static void list(const char *path, u32 size) {
	u8 *ctl = memalign(32, size);
	char a[5], b[5];
	s32 fd, n = -1;
	u32 off, used = 0;

	fd = ctl ? IOS_Open(path, IPC_OPEN_READ) : -1;
	if (fd >= 0) {
		n = IOS_Read(fd, ctl, size);
		IOS_Close(fd);
	}
	if (n != (s32) size) {
		say("%s: %d\n", path, (int) (fd < 0 ? fd : n));
		free(ctl);
		return;
	}
	say("%s: %u messages, %u bytes, next id %u, free entry 0x%x, oldest %u, free space %u\n", path,
		be32(ctl + 8), be32(ctl + 0x10), be32(ctl + 0x18), be32(ctl + 0x1c), be32(ctl + 0x20), be32(ctl + 0x24));
	for (off = 0x80; off < size; off += 0x80) {
		const u8 *e = ctl + off;
		if (!be32(e))
			continue;
		++used;
		say("  0x%04x: id %u, flags %08x (%s), IconNew %08x (%s), app %08x (%s), %u bytes\n", off, be32(e),
			be32(e + 4), msg_type(be32(e + 4)), be32(e + 0x78), letters(be32(e + 0x78), a), be32(e + 0xc),
			letters(be32(e + 0xc), b), be32(e + 8));
	}
	say("  %u entries in use\n", used);
	free(ctl);
}

static void unescape(char *s) {
	char *o = s;

	for (; *s; ++s) {
		if (s[0] == '\\' && s[1] == 'n') {
			*o++ = '\n';
			++s;
		} else {
			*o++ = *s;
		}
	}
	*o = 0;
}

static void take(u32 code) {
	static mboard_app_msg out[16];
	int res, i;

	res = mboard_app_take(code, out, 16);
	say("mboard_app_take(%08x): %d (%s)\n", code, res, res < 0 ? mboard_strerror(res) : "taken");
	for (i = 0; i < res && i < 16; ++i)
		say("  id %u, from ...%04u, utc %lld:\n%s\n", out[i].id, (unsigned) (out[i].from % 10000),
			(long long) out[i].utc, out[i].text);
}

int main(int argc, char **argv) {
	void *xfb;
	GXRModeObj *rmode;
	mboard_msg m;
	u32 code = 0;
	int res, i;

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
		mkdir("sd:/wc24new", 0777);
		report = fopen("sd:/wc24new/result.txt", "w");
	}
	ISFS_Initialize();
	say("wc24new (mboard %s):", MBOARD_VERSION);
	for (i = 1; i < argc; ++i)
		say(" [%s]", argv[i]);
	say("\n");

	memset(&m, 0, sizeof(m));
	m.title = "wc24new";
	if (argc == 4 && !strcmp(argv[1], "post") && !parse_code(argv[2], &code)) {
		unescape(argv[3]);
		m.body = argv[3];
		m.icon_new = code;
		res = mboard_post_msg(&m);
		say("mboard_post_msg(icon_new %08x): %d (%s)\n", code, res, mboard_strerror(res));
	} else if (argc == 5 && !strcmp(argv[1], "send") && !parse_code(argv[3], &code)) {
		unescape(argv[4]);
		m.body = argv[4];
		m.icon_new = code;
		res = mboard_send_msg(strtoull(argv[2], NULL, 10), &m);
		say("mboard_send_msg(icon_new %08x): %d (%s)\n", code, res, mboard_strerror(res));
		list("/shared2/wc24/mbox/wc24send.ctl", MBOARD_SEND_CTL_SIZE);
	} else if (argc == 3 && !strcmp(argv[1], "take") && !parse_code(argv[2], &code)) {
		take(code);
	} else if (!(argc == 2 && !strcmp(argv[1], "list"))) {
		say("usage: list | post CODE TEXT | send WIINUMBER CODE TEXT | take CODE\n"
			"CODE: four letters (LULZ) or 0x and hex; take 0: this title's own\n");
	}
	list("/shared2/wc24/mbox/wc24recv.ctl", MBOARD_RECV_CTL_SIZE);
	say("done\n");
	if (report) {
		fclose(report);
		fatUnmount("sd:");
	}
	ISFS_Deinitialize();
	return 0;
}

// sdk/mboard/mboard.c's Wii half on a PC (tests/host/test_mboard.py), built
// against ogc_stub/gccore.h. IOS's files are a folder's: NAND/shared2/... is
// /shared2/..., and a missing file is ISFS's -106. KD answers 0 to every
// request and has no time difference.
//   wii NAND AHBPROT MAC NOW CMD ...
//     NAND: that folder, or - for none. AHBPROT: 1 open, 0 closed (0x0d800064).
//     MAC: net_get_mac_address's 12 hex digits, or - when it fails.
//     NOW: gettime(), in seconds since 2000.
//   CMD: log NAME ID SECONDS            mboard_log_play
//        post TITLE BODY [OPT...]       mboard_post; with OPT mboard_post_msg
//        send TO TITLE BODY [OPT...]    mboard_send_msg
//        exchange FACE-OPT SEED         mboard_send_exchange
//        take CODE-HEX                  mboard_app_take (0: the title's own)
//     TITLE and BODY ASCII. OPT: face=slot:N (mboard_mii), face=FILE (74
//     bytes), jpeg=FILE, icon=HEX (mboard_msg.icon_new).
// Prints the result and how many calls of each kind it made; every IOS call
// on a file or device goes to stderr, one line each:
//   open PATH FD | seek PATH OFFSET | read PATH LEN | write PATH LEN | ioctl PATH CMD

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mboard.h"
#include <gccore.h>

static int calls_read32, calls_read16, calls_write16, calls_ios, calls_isfs, calls_mac;
static const char *nand, *mac_hex;
static int ahbprot;
static u64 now;

#define FDS 16
#define KD 100        // /dev/net/kd/request
#define KD_TIME 101   // /dev/net/kd/time
static FILE *files[FDS];
static char names[FDS][128];

u32 read32(u32 addr) {
	++calls_read32;
	return addr == 0x0d800064 ? (ahbprot ? 0xffffffff : 0) : 0xdeadbeef;
}

u16 read16(u32 addr) {
	(void) addr;
	++calls_read16;
	return 0;
}

void write16(u32 addr, u16 val) {
	(void) addr;
	(void) val;
	++calls_write16;
}

static const char *name(s32 fd) {
	return fd == KD ? "/dev/net/kd/request" : fd == KD_TIME ? "/dev/net/kd/time"
		   : fd >= 0 && fd < FDS && files[fd] ? names[fd] : "?";
}

s32 IOS_Open(const char *path, u32 mode) {
	char full[512];
	s32 fd = -106;
	int i;

	++calls_ios;
	if (!strcmp(path, "/dev/net/kd/request")) {
		fd = KD;
	} else if (!strcmp(path, "/dev/net/kd/time")) {
		fd = KD_TIME;
	} else if (nand && strlen(path) < sizeof(names[0])) {
		snprintf(full, sizeof(full), "%s%s", nand, path);
		for (i = 3; i < FDS && files[i]; ++i)
			;
		if (i < FDS && (files[i] = fopen(full, mode == IPC_OPEN_READ ? "rb" : "r+b"))) {
			strcpy(names[i], path);
			fd = i;
		}
	}
	fprintf(stderr, "open %s %d\n", path, fd);
	return fd;
}

s32 IOS_Close(s32 fd) {
	++calls_ios;
	if (fd >= 0 && fd < FDS && files[fd]) {
		fclose(files[fd]);
		files[fd] = NULL;
	}
	return 0;
}

static FILE *file(s32 fd) {
	return fd >= 0 && fd < FDS ? files[fd] : NULL;
}

s32 IOS_Read(s32 fd, void *buf, s32 len) {
	++calls_ios;
	fprintf(stderr, "read %s %d\n", name(fd), len);
	return file(fd) ? (s32) fread(buf, 1, (size_t) len, file(fd)) : -101;
}

s32 IOS_Write(s32 fd, const void *buf, s32 len) {
	++calls_ios;
	fprintf(stderr, "write %s %d\n", name(fd), len);
	return file(fd) ? (s32) fwrite(buf, 1, (size_t) len, file(fd)) : -101;
}

s32 IOS_Seek(s32 fd, s32 where, s32 whence) {
	++calls_ios;
	fprintf(stderr, "seek %s %d\n", name(fd), where);
	if (!file(fd) || fseek(file(fd), where, whence))
		return -101;
	return (s32) ftell(file(fd));
}

s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 in_len, void *out, s32 out_len) {
	(void) in;
	(void) in_len;
	++calls_ios;
	fprintf(stderr, "ioctl %s %d\n", name(fd), cmd);
	if (fd != KD)
		return -1;
	memset(out, 0, (size_t) out_len);
	return 0;
}

s32 ISFS_Initialize(void) {
	++calls_isfs;
	return 0;
}

s32 ISFS_GetAttr(const char *path, u32 *owner, u16 *group, u8 *attr, u8 *own, u8 *grp, u8 *oth) {
	(void) path;
	++calls_isfs;
	*owner = 0;
	*group = 0x3031;   // "01"
	*attr = *own = *grp = *oth = 0;
	return 0;
}

s32 ES_GetTitleID(u64 *tid) {
	++calls_ios;
	*tid = 0x000100014f484243ull;   // 'OHBC'
	return 0;
}

s32 net_get_mac_address(void *mac_buf) {
	int i;

	++calls_mac;
	if (!mac_hex)
		return -1;
	for (i = 0; i < 6; ++i)
		sscanf(mac_hex + 2 * i, "%2hhx", (u8 *) mac_buf + i);
	return 0;
}

s32 CONF_GetCounterBias(u32 *bias) {
	(void) bias;
	return -1;
}

u64 gettime(void) {
	return now;
}

void DCFlushRange(void *p, u32 len) {
	(void) p;
	(void) len;
}

void ICInvalidateRange(void *p, u32 len) {
	(void) p;
	(void) len;
}

// MEM1's first 16 KiB, zeroed, for fs_permissions' read of 0x80003134: 0 is
// no IOS to patch.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static int map_low(void) {
	return VirtualAlloc((void *) 0x80000000u, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
		   (void *) 0x80000000u;
}
#else
#include <sys/mman.h>
static int map_low(void) {
	return mmap((void *) 0x80000000u, 0x4000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) ==
		   (void *) 0x80000000u;
}
#endif

// A message's parts: face=slot:N (mboard_mii), face=FILE (74 bytes), jpeg=FILE.
static int parts(mboard_msg *m, int n, char **opt) {
	static u8 face[MBOARD_FACE_SIZE], jpeg[MBOARD_ATTACH_TOTAL];
	size_t got = 0;
	FILE *f;
	int i, res, is_face;

	for (i = 0; i < n; ++i) {
		if (!strncmp(opt[i], "face=slot:", 10)) {
			if ((res = mboard_mii(atoi(opt[i] + 10), face)) < 0)
				return res;
			m->face = face;
			continue;
		}
		if (!strncmp(opt[i], "icon=", 5)) {
			m->icon_new = (uint32_t) strtoul(opt[i] + 5, NULL, 16);
			continue;
		}
		is_face = !strncmp(opt[i], "face=", 5);
		if (!is_face && strncmp(opt[i], "jpeg=", 5)) {
			fprintf(stderr, "unknown option %s\n", opt[i]);
			exit(2);
		}
		if ((f = fopen(opt[i] + 5, "rb"))) {
			got = fread(is_face ? face : jpeg, 1, is_face ? sizeof(face) : sizeof(jpeg), f);
			fclose(f);
		}
		if (is_face && got != sizeof(face))
			return MBOARD_E_ARG;
		if (is_face) {
			m->face = face;
		} else {
			m->jpeg = jpeg;
			m->jpeg_size = (uint32_t) got;
		}
	}
	return MBOARD_OK;
}

int main(int argc, char **argv) {
	mboard_msg m;
	int res;

	if (argc < 7) {
		fprintf(stderr, "usage: wii NAND AHBPROT MAC NOW log|post|send|exchange ...\n");
		return 2;
	}
	nand = strcmp(argv[1], "-") ? argv[1] : NULL;
	ahbprot = atoi(argv[2]);
	mac_hex = strcmp(argv[3], "-") ? argv[3] : NULL;
	now = strtoull(argv[4], NULL, 10) * MBOARD_TICKS_PER_SEC;
	if (ahbprot && !map_low()) {
		printf("skip: 0x80000000 is taken\n");
		return 77;
	}
	memset(&m, 0, sizeof(m));
	if (!strcmp(argv[5], "log") && argc == 9) {
		res = mboard_log_play(argv[6], argv[7], (uint32_t) strtoul(argv[8], NULL, 10));
	} else if (!strcmp(argv[5], "post") && argc == 8) {
		res = mboard_post(argv[6], argv[7]);
	} else if (!strcmp(argv[5], "post") && argc > 8) {
		m.title = argv[6];
		m.body = argv[7];
		if ((res = parts(&m, argc - 8, argv + 8)) == MBOARD_OK)
			res = mboard_post_msg(&m);
	} else if (!strcmp(argv[5], "send") && argc >= 9) {
		m.title = argv[7];
		m.body = argv[8];
		if ((res = parts(&m, argc - 9, argv + 9)) == MBOARD_OK)
			res = mboard_send_msg(strtoull(argv[6], NULL, 10), &m);
	} else if (!strcmp(argv[5], "take") && argc == 7) {
		static mboard_app_msg out[4];

		res = mboard_app_take((uint32_t) strtoul(argv[6], NULL, 16), out, 4);
	} else if (!strcmp(argv[5], "exchange") && argc == 8) {
		uint32_t seed = (uint32_t) strtoul(argv[7], NULL, 0);

		if ((res = parts(&m, 1, argv + 6)) == MBOARD_OK)
			res = mboard_send_exchange(m.face, &seed);
	} else {
		fprintf(stderr, "unknown command %s\n", argv[5]);
		return 2;
	}
	printf("%d read32 %d read16 %d write16 %d ios %d isfs %d mac %d\n", res, calls_read32, calls_read16,
		   calls_write16, calls_ios, calls_isfs, calls_mac);
	return 0;
}

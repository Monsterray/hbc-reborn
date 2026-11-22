// nandget: copy NAND files to the SD card, read-only, and record who may
// read each one. For backing up and studying the Wii's own data (the Message
// Board's cdb.vff, the Wii Menu's contents, SYSCONF) and for mapping what an
// app can reach without lifting IOS's NAND permission check.
//
// usage (argv from Wiiload):
//   nandget.dol [--unlock] [--depth N | --all] [--list] NAND-PATH [SD-DIR]
//   nandget.dol --probe SD-DIR
//
//   NAND-PATH  a folder or one file on the NAND, such as /shared1
//   SD-DIR     where the copy goes, default sd:/nandget; made with its parents
//   --unlock   lift IOS's NAND permission check for the walk and the copies,
//              as HBC's play log does (channel/channelapp/source/playtime.c),
//              and put it back after. Needs AHBPROT; checked on a real IOS.
//   --depth N  go N folder levels below NAND-PATH (default 0: its own files
//              only, which the tests and tests/apps/nandput expect)
//   --all      every level
//   --list     copy nothing: only the manifest
//   --probe    fill in the `app` column of SD-DIR/manifest.tsv (from an
//              --unlock run) by trying each path as an app; never lifts the
//              check. Its log is SD-DIR/probe.txt.
//
// Nothing on the NAND is opened for writing. SD-DIR gets:
//   the files, at the same paths below SD-DIR as below NAND-PATH
//   manifest.tsv  one line per file and folder (tab-separated, header first):
//     kind    f or d
//     path    the NAND path
//     size    bytes (files), entries (folders), or why it could not be read
//     owner   the owner's user ID, hex
//     group   the group ID, hex
//     perms   owner, group and everyone else: r or -, w or - ("rwr-r-")
//     app     what an app can do with the check in place: "read", or the
//             IOS error of its open (files) or listing (folders), as the app
//             HBC launched; "-" when not tried (an --unlock run: --probe)
//     copied  bytes written to the SD card, "-" (not copied), or an error
//   result.txt    the log: "PATH: N of M bytes" per file, "done" last
//
// How it stays exact:
//   - Each folder is listed with a name buffer sized from its own count: no
//     file limit (/shared1 holds 99 on the bench Wii).
//   - A copy is checked end to end: ISFS's stated size, every read, every
//     write and the close. A mismatch is an error in `copied` and the short
//     file is removed. The PC side (tests/apps/nandget/nandget_job.py) then
//     checks every size against the manifest, and /shared1's contents against
//     content.map's SHA-1s.
//   - The probe never runs in a launch that lifted the check. Putting the
//     check back is a write from the PowerPC into IOS's code in MEM2; the
//     ARM can go on running its cached copy of the lifted code for a while
//     (a /shared1 run probed every file "read" right after putting it back,
//     job 20261122-110250-7d5b24). So an --unlock run leaves `app` empty,
//     and --probe, a later launch, fills it in. First it opens one file
//     that must be refused (system-owned, no access for others): if that
//     opens, the check is not in effect and it says so instead of guessing.
//   - KD, IOS's WiiConnect24 service, is paused while anything under
//     /shared2/wc24 may be read: a read there while it worked once waited an
//     hour.

#include <errno.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>

extern void __exception_setreload(int t);

#define CHUNK (64 * 1024)   // bytes per ISFS read
#define NAND_NAME_MAX 12    // a NAND file or folder name: 12 characters at most
#define WC24 "/shared2/wc24"
#define SHORT_COPY (-1000)  // copy(): fewer bytes than ISFS stated

// IOS FS errors used here (IOS's own numbers, not errno).
#define FS_EINVAL (-101)    // ISFS_ReadDir on a file
#define FS_EACCESS (-102)   // the permission check said no

// ---- The log: the screen and SD-DIR/result.txt -----------------------------

static FILE *report;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
	char t[512];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(t, sizeof(t), fmt, ap);
	va_end(ap);
	printf("%s", t);
	if (report)
		fputs(t, report);
}

// ---- The SD card ------------------------------------------------------------

// mkdir -p: every missing folder of `path` ("sd:/a/b"). 0, or errno.
static int make_dirs(const char *path) {
	char p[256];
	size_t i, n = strlen(path);

	if (n >= sizeof(p))
		return ENAMETOOLONG;
	memcpy(p, path, n + 1);
	for (i = 1; i <= n; ++i) {
		if ((p[i] != '/' && p[i] != 0) || p[i - 1] == ':')   // not an end, or the root
			continue;
		p[i] = 0;
		if (mkdir(p, 0777) && errno != EEXIST)
			return errno;
		p[i] = path[i];
	}
	return 0;
}

// ---- IOS's NAND permission check --------------------------------------------

// The same patch as playtime.c's fs_permissions(): the FS module's
// permission test, found in IOS's memory (MEM2 from its heap start up) and
// turned off (lifted) or back on. The number of sites patched; -1 without
// AHBPROT, -2 when IOS's heap start is not where it should be.
static const u8 perm_check[] = { 0x42, 0x8B, 0xD0, 0x01, 0x25, 0x66 };

static int fs_permissions(bool lifted) {
	u8 *p = (u8 *) *(u32 *) 0x80003134, *end = (u8 *) 0x94000000;
	u8 from = lifted ? 0xD0 : 0xE0, to = lifted ? 0xE0 : 0xD0;
	int n = 0;

	if (read32(0x0d800064) != 0xffffffff)
		return -1;
	if ((u32) p < 0x93000000 || (u32) p >= 0x94000000)
		return -2;
	write16(0x0D8B420A, 2);
	for (; p < end - sizeof(perm_check); ++p) {
		if (p[0] == perm_check[0] && p[1] == perm_check[1] && p[2] == from &&
				!memcmp(p + 3, perm_check + 3, sizeof(perm_check) - 3)) {
			p[2] = to;
			DCFlushRange((void *) ((u32) p & ~31), 64);
			ICInvalidateRange((void *) ((u32) p & ~31), 64);
			++n;
		}
	}
	return n;
}

// ---- KD (WiiConnect24) --------------------------------------------------------

// KD owns /shared2/wc24: ask it to pause (NWC24OpenLib: /dev/net/kd/request
// ioctl 2) while we may read there, and let it go after (3), as sdk/mboard
// does.
static s32 kd_fd = -1;

static s32 kd_ioctl(s32 cmd) {
	static u8 in[32] ATTRIBUTE_ALIGN(32), out[32] ATTRIBUTE_ALIGN(32);
	s32 r;

	memset(in, 0, sizeof(in));
	memset(out, 0, sizeof(out));
	r = cmd == 2 ? IOS_Ioctl(kd_fd, cmd, in, sizeof(in), out, sizeof(out))
				 : IOS_Ioctl(kd_fd, cmd, NULL, 0, out, sizeof(out));
	return r < 0 ? r : (s32) (out[0] << 24 | out[1] << 16 | out[2] << 8 | out[3]);
}

// True when NAND `path` is the folder `dir` or inside it.
static bool inside(const char *path, const char *dir) {
	size_t n = strlen(dir);

	return !strcmp(dir, "/") || (!strncmp(path, dir, n) && (path[n] == 0 || path[n] == '/'));
}

// True when one NAND path is inside the other: a walk of either reaches both.
static bool nested(const char *a, const char *b) {
	return inside(a, b) || inside(b, a);
}

static void kd_pause(void) {
	static char path[] ATTRIBUTE_ALIGN(32) = "/dev/net/kd/request";

	kd_fd = IOS_Open(path, 0);
	if (kd_fd >= 0)
		say("WiiConnect24 paused: %d\n", (int) kd_ioctl(2));
	else
		say("WiiConnect24: no KD (%d)\n", (int) kd_fd);
}

static void kd_resume(void) {
	if (kd_fd < 0)
		return;
	say("WiiConnect24 resumed: %d\n", (int) kd_ioctl(3));
	IOS_Close(kd_fd);
	kd_fd = -1;
}

// ---- The entries ----------------------------------------------------------------

typedef struct {
	char path[ISFS_MAXPATH];
	bool dir;
	s32 size;          // bytes (files), entries (folders), or why it could not be read
	s32 attr_res;      // ISFS_GetAttr's result, and what it gave:
	u32 owner;         //   the owner's user ID
	u16 group;         //   the group ID
	u8 attr, perm[3];  //   the attribute byte; owner, group, other permissions
	bool probed;
	s32 app;           // when probed: 0 readable by this app alone, or the error
	bool copy_tried;
	s64 copied;        // when copy_tried: bytes written, or a negative error
} entry;

static entry *entries;
static u32 entry_count, entry_cap;

// A file's size from ISFS, or the error that kept it from us.
static s32 file_size(const char *path) {
	static fstats st ATTRIBUTE_ALIGN(32);
	s32 fd = ISFS_Open(path, ISFS_OPEN_READ), r;

	if (fd < 0)
		return fd;
	r = ISFS_GetFileStats(fd, &st);
	ISFS_Close(fd);
	return r < 0 ? r : (s32) st.file_length;
}

// A new entry for `path`, its attributes (and a file's size) read; NULL
// when memory runs out.
static entry *add_entry(const char *path, bool dir) {
	entry *e;

	if (entry_count == entry_cap) {
		u32 cap = entry_cap ? entry_cap * 2 : 256;
		entry *more = realloc(entries, cap * sizeof(*entries));

		if (!more) {
			say("out of memory at %u entries\n", (unsigned) entry_count);
			return NULL;
		}
		entries = more;
		entry_cap = cap;
	}
	e = &entries[entry_count++];
	memset(e, 0, sizeof(*e));
	snprintf(e->path, sizeof(e->path), "%s", path);
	e->dir = dir;
	e->attr_res = ISFS_GetAttr(path, &e->owner, &e->group, &e->attr, &e->perm[0], &e->perm[1],
							   &e->perm[2]);
	if (!dir)
		e->size = file_size(path);
	return e;
}

// ---- The walk -------------------------------------------------------------------

// Is `path` a folder? ISFS has no stat: it lists only folders, and answers
// FS_EINVAL for a file. A folder the check keeps us out of (FS_EACCESS) is
// still a folder; only --unlock sees in. Its entry count, or the error.
static s32 dir_count(const char *path, bool *is_dir) {
	u32 n = 0;
	s32 r = ISFS_ReadDir(path, NULL, &n);

	*is_dir = r != FS_EINVAL;
	return r < 0 ? r : (s32) n;
}

// A folder's names, NUL after each, in a buffer of the folder's own size
// (memalign'd: the caller frees it). NULL for an empty folder or an error,
// with *res 0 or the error.
static char *list_dir(const char *path, u32 *count, s32 *res) {
	char *names;
	u32 n = 0;

	*count = 0;
	if ((*res = ISFS_ReadDir(path, NULL, &n)) < 0 || n == 0)
		return NULL;
	if (!(names = memalign(32, (n * (NAND_NAME_MAX + 1) + 31) & ~31))) {
		*res = -ENOMEM;
		return NULL;
	}
	if ((*res = ISFS_ReadDir(path, names, &n)) < 0) {
		free(names);
		return NULL;
	}
	*count = n;
	return names;
}

// The folder `path` and everything below it, `depth` levels down (-1: all).
// A folder below the depth is listed (its entry count) but not entered.
static void walk(const char *path, int depth) {
	char child[ISFS_MAXPATH];
	char *names, *p;
	u32 count, i, self = entry_count;
	s32 res;

	if (!add_entry(path, true))
		return;
	names = list_dir(path, &count, &res);
	entries[self].size = res < 0 ? res : (s32) count;
	for (i = 0, p = names; i < count; ++i, p += strlen(p) + 1) {
		bool is_dir;
		s32 n;

		if (snprintf(child, sizeof(child), "%s/%s", strcmp(path, "/") ? path : "", p) >=
				(int) sizeof(child)) {
			say("%s/%s: path too long\n", path, p);
			continue;
		}
		n = dir_count(child, &is_dir);
		if (is_dir && depth != 0) {
			walk(child, depth < 0 ? -1 : depth - 1);
		} else {
			entry *e = add_entry(child, is_dir);

			if (!e)
				break;
			if (is_dir)
				e->size = n;
		}
	}
	free(names);
}

// ---- The probe and the copies -------------------------------------------------

// What this app can do with the check in place: open a file, list a folder.
static void probe(entry *e) {
	s32 r;

	if (e->dir) {
		u32 n = 0;

		r = ISFS_ReadDir(e->path, NULL, &n);
	} else if ((r = ISFS_Open(e->path, ISFS_OPEN_READ)) >= 0) {
		ISFS_Close(r);
	}
	e->app = r < 0 ? r : 0;
	e->probed = true;
}

// One file to the SD card, checked end to end. The bytes written, or a
// negative error: IOS's for the NAND side, -errno for the SD side,
// SHORT_COPY for fewer bytes than ISFS stated. A failed copy leaves no file.
static s64 copy(entry *e, const char *sd) {
	static u8 buf[CHUNK] ATTRIBUTE_ALIGN(32);
	static fstats st ATTRIBUTE_ALIGN(32);
	s64 done = 0;
	s32 fd, r = 0;
	FILE *out;
	bool ok = true;

	if ((fd = ISFS_Open(e->path, ISFS_OPEN_READ)) < 0) {
		say("%s: open %d\n", e->path, (int) fd);
		return fd;
	}
	if ((r = ISFS_GetFileStats(fd, &st)) < 0) {
		say("%s: stats %d\n", e->path, (int) r);
		ISFS_Close(fd);
		return r;
	}
	e->size = (s32) st.file_length;
	if (!(out = fopen(sd, "wb"))) {
		r = -errno;
		say("%s: cannot write %s (%d)\n", e->path, sd, (int) -r);
		ISFS_Close(fd);
		return r;
	}
	while (ok && done < st.file_length) {
		u32 n = st.file_length - done < CHUNK ? st.file_length - done : CHUNK;

		if ((r = ISFS_Read(fd, buf, n)) != (s32) n) {
			say("%s: read %d of %u at %lld\n", e->path, (int) r, (unsigned) n, done);
			ok = false;
		} else if (fwrite(buf, 1, n, out) != n) {
			r = -errno;
			say("%s: SD write failed at %lld (%d)\n", e->path, done, (int) -r);
			ok = false;
		} else {
			done += n;
		}
	}
	if (fclose(out) && ok) {
		r = -errno;
		say("%s: SD close failed (%d)\n", e->path, (int) -r);
		ok = false;
	}
	ISFS_Close(fd);
	say("%s: %lld of %u bytes\n", e->path, done, (unsigned) st.file_length);
	if (ok)
		return done;
	unlink(sd);
	return r < 0 ? r : SHORT_COPY;
}

// ---- The manifest -----------------------------------------------------------------

static void write_manifest(const char *file) {
	FILE *f = fopen(file, "w");
	u32 i;
	int k;

	if (!f) {
		say("cannot write %s (%d)\n", file, errno);
		return;
	}
	fputs("kind\tpath\tsize\towner\tgroup\tperms\tapp\tcopied\n", f);
	for (i = 0; i < entry_count; ++i) {
		const entry *e = &entries[i];
		char perms[12], app[16], copied[24];

		if (e->attr_res < 0) {
			snprintf(perms, sizeof(perms), "%d", (int) e->attr_res);
		} else {
			for (k = 0; k < 3; ++k) {
				perms[2 * k] = e->perm[k] & 1 ? 'r' : '-';
				perms[2 * k + 1] = e->perm[k] & 2 ? 'w' : '-';
			}
			perms[6] = 0;
		}
		if (!e->probed)
			snprintf(app, sizeof(app), "-");
		else if (e->app == 0)
			snprintf(app, sizeof(app), "read");
		else
			snprintf(app, sizeof(app), "%d", (int) e->app);
		if (!e->copy_tried)
			snprintf(copied, sizeof(copied), "-");
		else
			snprintf(copied, sizeof(copied), "%lld", e->copied);
		fprintf(f, "%c\t%s\t%d\t%08x\t%04x\t%s\t%s\t%s\n", e->dir ? 'd' : 'f', e->path, (int) e->size,
				(unsigned) e->owner, (unsigned) e->group, perms, app, copied);
	}
	if (fclose(f))
		say("cannot finish %s (%d)\n", file, errno);
}

// ---- --probe: the app column, from a launch that never lifted the check ------

enum { COL_KIND, COL_PATH, COL_SIZE, COL_OWNER, COL_GROUP, COL_PERMS, COL_APP, COL_COPIED, COLS };

// A whole file in memory, NUL-terminated (free it). NULL when it cannot be read.
static char *read_text(const char *file) {
	FILE *f = fopen(file, "rb");
	char *text = NULL;
	long n;

	if (f && !fseek(f, 0, SEEK_END) && (n = ftell(f)) >= 0 && !fseek(f, 0, SEEK_SET) &&
			(text = malloc(n + 1))) {
		if (fread(text, 1, n, f) == (size_t) n) {
			text[n] = 0;
		} else {
			free(text);
			text = NULL;
		}
	}
	if (f)
		fclose(f);
	return text;
}

// One manifest row split at its tabs, in place. False when it has not COLS fields.
static bool split_row(char *row, char *col[COLS]) {
	int k;

	for (k = 0; k < COLS - 1; ++k) {
		col[k] = row;
		if (!(row = strchr(row, '\t')))
			return false;
		*row++ = 0;
	}
	col[COLS - 1] = row;
	return !strchr(row, '\t');
}

// Files every Wii has that an app must be refused: owned by the system, no
// access for anyone else (rwrw--, on the bench Wii's map). The first that is
// there shows whether the check is in effect: refused, it is; opened, it is
// not. True when it is.
static bool check_in_effect(void) {
	static const char *const canaries[] = { "/sys/uid.sys", "/shared1/content.map",
											"/ticket/00000001/00000002.tik" };
	entry e;
	u32 k;

	for (k = 0; k < sizeof(canaries) / sizeof(*canaries); ++k) {
		memset(&e, 0, sizeof(e));
		snprintf(e.path, sizeof(e.path), "%s", canaries[k]);
		probe(&e);
		say("check: %s -> %d\n", e.path, (int) e.app);
		if (e.app == FS_EACCESS)
			return true;
		if (e.app == 0)
			return false;
	}
	say("check: none of the files that must be refused was found\n");
	return false;
}

// The rows of a manifest in memory: split into lines, in place. The number
// of rows after the header (rows[0] is the header).
static u32 split_lines(char *text, char ***rows) {
	u32 n = 0, cap = 1;
	char *p;

	for (p = text; *p; ++p)
		cap += *p == '\n';
	if (!(*rows = malloc(cap * sizeof(**rows))))
		return 0;
	for (p = text; *p && n < cap;) {
		(*rows)[n++] = p;
		p += strcspn(p, "\n");
		if (*p)
			*p++ = 0;
	}
	return n ? n - 1 : 0;
}

// Fills the app column of SD-DIR/manifest.tsv. 0, or 1 when it could not.
static int probe_manifest(const char *sd_dir) {
	char file[256], part[264];
	char *text, **rows, *col[COLS];
	FILE *out;
	entry e;
	u32 count, i, readable = 0;

	snprintf(file, sizeof(file), "%s/manifest.tsv", sd_dir);
	snprintf(part, sizeof(part), "%s.part", file);
	if (!(text = read_text(file))) {
		say("cannot read %s\n", file);
		return 1;
	}
	count = split_lines(text, &rows);
	if (!count) {
		say("%s has no rows\n", file);
		free(text);
		return 1;
	}

	// First the canary: the check must be in effect, or every answer is wrong.
	if (!check_in_effect()) {
		say("the NAND permission check is not in effect: nothing probed\n");
		goto fail;
	}

	if (!(out = fopen(part, "w"))) {
		say("cannot write %s (%d)\n", part, errno);
		goto fail;
	}
	fprintf(out, "%s\n", rows[0]);
	for (i = 1; i <= count; ++i) {
		if (!split_row(rows[i], col)) {
			say("not a manifest row: %s\n", rows[i]);
			continue;
		}
		memset(&e, 0, sizeof(e));
		snprintf(e.path, sizeof(e.path), "%s", col[COL_PATH]);
		e.dir = col[COL_KIND][0] == 'd';
		probe(&e);
		readable += e.app == 0;
		fprintf(out, "%s\t%s\t%s\t%s\t%s\t%s\t", col[COL_KIND], col[COL_PATH], col[COL_SIZE],
				col[COL_OWNER], col[COL_GROUP], col[COL_PERMS]);
		if (e.app == 0)
			fprintf(out, "read\t%s\n", col[COL_COPIED]);
		else
			fprintf(out, "%d\t%s\n", (int) e.app, col[COL_COPIED]);
	}
	free(rows);
	free(text);
	if (fclose(out)) {
		say("cannot finish %s (%d)\n", part, errno);
		unlink(part);
		return 1;
	}
	unlink(file);
	if (rename(part, file)) {
		say("cannot rename %s (%d)\n", part, errno);
		return 1;
	}
	say("probe: %u entries, %u readable by an app alone\n", (unsigned) count, (unsigned) readable);
	return 0;

fail:
	free(rows);
	free(text);
	return 1;
}

// ---- main ---------------------------------------------------------------------------

typedef struct {
	const char *nand, *sd_dir;
	bool unlock, list_only, probe;
	int depth;   // -1: every level
} options;

static bool parse_args(int argc, char **argv, options *o) {
	const char *positional[2] = { NULL, NULL };
	int i, n = 0;

	o->nand = "/title/00000001/00000002/data";
	o->sd_dir = "sd:/nandget";
	o->unlock = o->list_only = o->probe = false;
	o->depth = 0;
	for (i = 1; i < argc; ++i) {
		const char *a = argv[i];

		if (!strcmp(a, "--unlock")) {
			o->unlock = true;
		} else if (!strcmp(a, "--list")) {
			o->list_only = true;
		} else if (!strcmp(a, "--probe")) {
			o->probe = true;
		} else if (!strcmp(a, "--all")) {
			o->depth = -1;
		} else if (!strcmp(a, "--depth") && i + 1 < argc) {
			o->depth = atoi(argv[++i]);
		} else if (a[0] != '-' && n < 2) {
			positional[n++] = a;
		} else {
			printf("nandget: unknown argument %s\n", a);
			return false;
		}
	}
	if (o->probe) {   // nandget --probe SD-DIR
		if (n != 1 || o->unlock) {
			printf("nandget: --probe takes SD-DIR only, and never --unlock\n");
			return false;
		}
		o->sd_dir = positional[0];
		return true;
	}
	if (positional[0])
		o->nand = positional[0];
	if (positional[1])
		o->sd_dir = positional[1];
	if (o->nand[0] != '/' || strchr(o->nand, ':')) {
		printf("nandget: %s is not a NAND path (it starts with /)\n", o->nand);
		return false;
	}
	return true;
}

static void video_init(void) {
	GXRModeObj *rmode;
	void *xfb;

	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

// The copies, mirrored below SD-DIR. The number of files tried and failed,
// and the bytes written.
static void copy_all(const options *o, u32 *tried, u32 *failed, u64 *bytes) {
	char sd[256];
	size_t root = strlen(o->nand);
	u32 k;

	for (k = 0; k < entry_count; ++k) {
		entry *e = &entries[k];
		const char *rel = e->path + root;
		u64 t;

		if (*rel == '/')
			++rel;
		if (!e->dir && !*rel)   // NAND-PATH is itself a file
			rel = strrchr(e->path, '/') + 1;
		if (snprintf(sd, sizeof(sd), "%s/%s", o->sd_dir, rel) >= (int) sizeof(sd)) {
			say("%s: SD path too long\n", e->path);
			if (!e->dir) {
				e->copy_tried = true;
				e->copied = -ENAMETOOLONG;
				++*tried;
				++*failed;
			}
			continue;
		}
		if (e->dir) {
			make_dirs(sd);
			continue;
		}
		t = gettime();
		e->copy_tried = true;
		e->copied = copy(e, sd);
		++*tried;
		if (e->copied < 0)
			++*failed;
		else
			*bytes += e->copied;
		say("  (%llu ms)\n", ticks_to_millisecs(gettime() - t));
	}
}

int main(int argc, char **argv) {
	options o;
	char sd[256];
	int lifted = 0, err;
	u32 k, tried = 0, failed = 0;
	u64 bytes = 0, t0;
	bool is_dir;

	__exception_setreload(5);
	video_init();
	if (!parse_args(argc, argv, &o)) {
		sleep(5);
		return 1;
	}
	if (!fatInitDefault()) {
		printf("nandget: no SD card\n");
		sleep(5);
		return 1;
	}
	if ((err = make_dirs(o.sd_dir))) {
		printf("nandget: cannot make %s (%d)\n", o.sd_dir, err);
		sleep(5);
		return 1;
	}
	snprintf(sd, sizeof(sd), "%s/%s", o.sd_dir, o.probe ? "probe.txt" : "result.txt");
	report = fopen(sd, "w");
	ISFS_Initialize();

	if (o.probe) {
		say("nandget --probe %s\n", o.sd_dir);
		err = probe_manifest(o.sd_dir);
		say("done\n");
		if (report)
			fclose(report);
		ISFS_Deinitialize();
		fatUnmount("sd:");
		return err;
	}

	say("nandget %s -> %s (depth %d%s%s)\n", o.nand, o.sd_dir, o.depth, o.unlock ? ", unlock" : "",
		o.list_only ? ", list only" : "");
	if (nested(o.nand, WC24))
		kd_pause();

	// 1. The walk, with the check lifted when asked: everything is visible.
	if (o.unlock) {
		lifted = fs_permissions(true);
		say("permission check lifted at %d site(s) (heap start %08x)\n", lifted,
			(unsigned) *(u32 *) 0x80003134);
	}
	t0 = gettime();
	dir_count(o.nand, &is_dir);
	if (is_dir)
		walk(o.nand, o.depth);
	else
		add_entry(o.nand, false);
	say("walk: %u entries in %llu ms\n", (unsigned) entry_count, ticks_to_millisecs(gettime() - t0));

	// 2. The probe, only in a launch that never lifted the check (see the top).
	for (k = 0; k < entry_count && !o.unlock; ++k)
		probe(&entries[k]);

	// 3. The copies.
	if (!o.list_only)
		copy_all(&o, &tried, &failed, &bytes);

	if (lifted > 0) {
		int back = fs_permissions(false);

		say("permission check restored at %d site(s)%s\n", back, back == lifted ? "" : " (MISMATCH)");
	}
	kd_resume();

	snprintf(sd, sizeof(sd), "%s/manifest.tsv", o.sd_dir);
	write_manifest(sd);
	say("%u entries, %u of %u files copied (%llu bytes), %u failed, in %llu ms\n", (unsigned) entry_count,
		(unsigned) (tried - failed), (unsigned) tried, bytes, (unsigned) failed,
		ticks_to_millisecs(gettime() - t0));
	say("done\n");
	if (report)
		fclose(report);
	free(entries);
	ISFS_Deinitialize();
	fatUnmount("sd:");
	return 0;
}

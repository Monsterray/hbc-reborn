// File requests of the developer protocol (HBCF, docs/devnet.md), shared by
// HBC's loader thread and the in-app agent (sdk/hbc_agent). Framed transfers
// run in devstream.c; this file validates paths and runs the other ops.

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>
#include <network.h>
#include <zlib.h>

#include "../config.h"
#include "devfile.h"
#include "devstream.h"
#include "tcp.h"

#define DEVFILE_PUT_MAX (512 * 1024 * 1024)
#define DEVFILE_LIST_MAX (256 * 1024)
#define DEVFILE_CHUNK (32 * 1024)

static const char *device_names[] = { "sd", "usb", "carda", "cardb", "usb2" };
#define DEVICES (sizeof(device_names) / sizeof(device_names[0]))

// The raw ops' buffer, allocated per request so an idle agent holds none.
static u8 *chunk;

devfile_transfer devfile_last;

// Request state, for aborting before an app launch unmounts the card.
static volatile bool busy, abort_requested;
// The file a transfer moves, for devfile_progress(). The network thread
// writes the idle one of two buffers and then swaps, so the menu thread
// never reads a name half way through changing.
static char moving[2][DEVFILE_PATH_MAX];
static volatile int moving_now;
static volatile s32 active_socket = -1;
static s32 request_prio;

static u16 get_u16(const u8 *p) {
	return (p[0] << 8) | p[1];
}

static u32 get_u32(const u8 *p) {
	return (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

static void put_u32(u8 *p, u32 v) {
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

// On a non-blocking socket whose send buffer fills, IOS can report a whole
// block as sent after queueing only part of it (seen on a Wii at the 4 KiB
// mark; Dolphin uses host sockets and does not). Send blocking instead.
bool devfile_send_all(s32 s, const void *data, u32 len) {
	s32 flags = TCP_CALL("write", net_fcntl(s, F_GETFL, 0));
	bool ok;

	if (flags >= 0)
		TCP_CALL("write", net_fcntl(s, F_SETFL, flags & ~4));
	ok = tcp_write(s, data, len, NULL, NULL);
	if (flags >= 0)
		TCP_CALL("write", net_fcntl(s, F_SETFL, flags));
	return ok;
}

// Reply header: s32 status (0 or -errno), u32 payload length.
bool devfile_reply(s32 s, s32 status, const void *data, u32 len) {
	u8 hdr[8];

	put_u32(hdr, status);
	put_u32(hdr + 4, len);
	if (!devfile_send_all(s, hdr, sizeof(hdr)))
		return false;
	return !len || devfile_send_all(s, data, len);
}

// Accept only "<device>:/<path>" on a known device, without "..", "//",
// backslashes, or control characters.
void (*devfile_mount_hook)(const char *path);
const char *(*devfile_why_hook)(const char *path);
s32 (*devfile_card_open)(const char *path, char *out, size_t size);
void (*devfile_card_close)(void);

static bool valid_path(const char *path) {
	const char *p = strchr(path, ':');
	size_t len;
	u32 i;

	if (!p || p[1] != '/')
		return false;

	len = p - path;
	for (i = 0; i < DEVICES; ++i)
		if (strlen(device_names[i]) == len && !strncmp(path, device_names[i], len))
			break;
	if (i == DEVICES)
		return false;

	if (strstr(path, "..") || strstr(path, "//") || strchr(path, '\\') ||
			strchr(p + 1, ':'))
		return false;

	for (p = path; *p; ++p)
		if ((unsigned char) *p < 0x20)
			return false;

	// FAT drops a name's trailing dots and spaces, so "sd:/x." and "sd:/x "
	// would name "sd:/x" (and "." the folder itself): refused, as Windows
	// refuses them.
	for (p = strchr(path, '/'); p; p = strchr(p + 1, '/')) {
		const char *end = strchr(p + 1, '/');
		size_t n = end ? (size_t) (end - p - 1) : strlen(p + 1);

		if (n && (p[n] == '.' || p[n] == ' '))
			return false;
	}

	return true;
}

// ---- FAT attributes --------------------------------------------------------
// Read-only, hidden, system and archive, as a FAT volume keeps them, for the
// listing and op A. libfat's FAT_getAttr reads them on every libogc.
//
// FAT_setAttr does not work alike. libogc2's and libogc 1.x's libfat write
// the attribute byte whole (so the directory bit must go back unchanged).
// libogc 3's calls FatFs as f_chmod(fs, path, 0xff, attr): attr is taken as
// the mask, so it can set bits but never clear one (FAT_setAttr(path, 0)
// changes nothing; disassembled from libogc 3.1.0's libfat). There op A
// calls f_chmod itself, with the volume FAT_setAttr would use: the FatFs
// object at a fixed offset in the device's data, read from FAT_setAttr's
// own code (lwz rX,deviceData(r3); addi rY,rX,OFF) and used only when that
// code also calls f_chmod. Without it, setting bits still goes through
// FAT_setAttr, and clearing one is ENOTSUP.
//
// f_chmod is weak: an app on libogc 3 that links a FAT library of its own
// (USB Loader GX's libcustomfat, libfat 1.1.5) has no FatFs, and its
// FAT_setAttr writes the byte whole, as libogc2's does: that way, then.

#define FA_RO 0x01
#define FA_HID 0x02
#define FA_SYS 0x04
#define FA_DIR 0x10
#define FA_ARC 0x20
#define FA_SETTABLE (FA_RO | FA_HID | FA_SYS | FA_ARC)

int FAT_getAttr(const char *path);
int FAT_setAttr(const char *path, unsigned attr);   // libfat's takes a uint8_t: the same register

#if __has_include(<tuxedo/ppc/exception.h>)
int f_chmod(void *fs, const char *path, unsigned char attr, unsigned char mask) __attribute__((weak));

// The offset of the FatFs object in a FAT device's data, or -1.
static int fatfs_offset(void) {
	static int found = -2;
	const u32 *op = (const u32 *) FAT_setAttr;
	u32 want_lwz = (u32) offsetof(devoptab_t, deviceData);
	int i, j, off = -1, calls = 0;

	if (found != -2)
		return found;
	if (!f_chmod)
		return found = -1;
	for (i = 0; i < 64 && op[i] != 0x4e800020; ++i) {   // to its blr
		u32 in = op[i];
		// lwz rX,deviceData(r3)
		if ((in >> 26) == 32 && ((in >> 16) & 31) == 3 && (in & 0xffff) == want_lwz && off < 0) {
			u32 rx = (in >> 21) & 31;
			for (j = i + 1; j < i + 6; ++j)
				if ((op[j] >> 26) == 14 && ((op[j] >> 16) & 31) == rx) {   // addi rY,rX,OFF
					off = (s16) (op[j] & 0xffff);
					break;
				}
		}
		// bl f_chmod
		if ((in >> 26) == 18 && (in & 3) == 1) {
			s32 li = (s32) (in << 6) >> 6 & ~3;
			if ((const u8 *) &op[i] + li == (const u8 *) f_chmod)
				++calls;
		}
	}
	found = off >= 0 && off < 4096 && calls == 1 ? off : -1;
	return found;
}
#endif

// The attributes as letters, in the order r h s a; "-" for none.
static void attr_letters(int a, char out[5]) {
	char *p = out;

	if (a & FA_RO)
		*p++ = 'r';
	if (a & FA_HID)
		*p++ = 'h';
	if (a & FA_SYS)
		*p++ = 's';
	if (a & FA_ARC)
		*p++ = 'a';
	if (p == out)
		*p++ = '-';
	*p = 0;
}

// A path's attributes: FAT's own, or (on a volume that has none, or a
// device root) read-only from stat.
static int path_attr(const char *path, const struct stat *st) {
	int a = FAT_getAttr(path);

	if (a < 0)
		a = (st->st_mode & S_IWUSR ? 0 : FA_RO) | (S_ISDIR(st->st_mode) ? FA_DIR : 0);
	return a;
}

// Set the bits of mask (FA_SETTABLE only) to those of value. 0, or -errno.
static s32 set_attr(const char *path, int value, int mask) {
	int cur = FAT_getAttr(path), want;

	if (cur < 0)
		return -ENOTSUP;           // not FAT, or a device root
	want = (cur & ~mask) | (value & mask);
	if (want == cur)
		return 0;
#if __has_include(<tuxedo/ppc/exception.h>)
	if (f_chmod) {
		const devoptab_t *d = GetDeviceOpTab(path);
		const char *rel = strchr(path, ':');
		int off = fatfs_offset();

		if (off < 0 && !(cur & ~want & FA_SETTABLE)) {
			// Only setting bits: FAT_setAttr does that (its argument is the
			// mask of bits it sets), so only clearing needs f_chmod.
			if (FAT_setAttr(path, (unsigned) (want & ~cur & FA_SETTABLE)) < 0)
				return -EIO;
		} else if (!d || !d->deviceData || !rel || off < 0) {
			return -ENOTSUP;
		} else if (f_chmod((u8 *) d->deviceData + off, rel + 1, (unsigned char) want,
						   FA_SETTABLE)) {
			return -EIO;
		}
		return FAT_getAttr(path) == want ? 0 : -EIO;
	}
#endif
	errno = 0;
	if (FAT_setAttr(path, (unsigned) want) < 0)   // the whole byte: the directory bit too
		return errno ? -errno : -EIO;
	return FAT_getAttr(path) == want ? 0 : -EIO;
}

// ---- Free space ------------------------------------------------------------
// A FAT32 volume keeps its free-cluster count in a note, the FSINFO sector,
// because counting reads the whole FAT. Both FAT libraries trust the note,
// and either can be handed a wrong one:
//
// libogc2's and libogc 1.x's libfat keep a running count from the mount on,
// but write it to the note only at the unmount, and their statvfs reads the
// note again: it answers what was free at the mount, drops the running count,
// and the unmount then saves that old number, for every later reader of the
// drive to believe. So the count is written to the note first, under the
// volume's own lock. The functions are libfat's own (weak: libogc 3's FatFs
// has none of them); the lock's offset is read from statvfs's code, the first
// lwz r3,OFF(rX) after it looked the volume up and just before a call.
//
// libogc 3's FatFs keeps the count right while mounted, but starts from the
// note. Marking its count unknown makes the next statvfs count, and FatFs
// then mends the note at its next write. The two words are checked against
// what statvfs just said before anything is written.

void *_FAT_partition_getPartitionFromPath(const char *path) __attribute__((weak));
void _FAT_partition_writeFSinfo(void *partition) __attribute__((weak));
void _FAT_partition_createFSinfo(void *partition) __attribute__((weak));
int _FAT_statvfs_r(struct _reent *r, const char *path, struct statvfs *buf) __attribute__((weak));

// The offset of the lock in libfat's volume, or -1.
static int fat_lock_offset(void) {
	static int found = -2;
	const u32 *op = (const u32 *) _FAT_statvfs_r;
	bool looked_up = false;
	int i;

	if (found != -2)
		return found;
	found = -1;
	for (i = 0; op && i < 40 && op[i] != 0x4e800020; ++i) {   // to its blr
		if (looked_up && (op[i] >> 21) == ((32 << 5) | 3) &&      // lwz r3,OFF(rX)
				(op[i + 1] & 0xfc000003) == 0x48000001) {         // bl
			u32 off = op[i] & 0xffff;

			if (off < 512 && !(off & 3))
				found = off;
			break;
		}
		if ((op[i] & 0xfc000003) == 0x48000001) {
			s32 li = (s32) (op[i] << 6) >> 6 & ~3;

			if (looked_up)
				break;   // some other call first: not the code this knows
			if ((const u8 *) &op[i] + li == (const u8 *) _FAT_partition_getPartitionFromPath)
				looked_up = true;
		}
	}
	return found;
}

// libfat: put the running count (or, with count, a fresh one) in the note
// statvfs is about to read. Whether it was counted.
static bool fat_note(const char *dev, bool count) {
	int off;
	void *vol;
	mutex_t lock;

	if (!_FAT_partition_getPartitionFromPath || !_FAT_partition_writeFSinfo ||
			!_FAT_partition_createFSinfo || (off = fat_lock_offset()) < 0)
		return false;
	vol = _FAT_partition_getPartitionFromPath(dev);
	if (!vol)
		return false;
	lock = *(mutex_t *) ((u8 *) vol + off);
	if (LWP_MutexLock(lock))
		return false;
	if (count)
		_FAT_partition_createFSinfo(vol);
	else
		_FAT_partition_writeFSinfo(vol);
	LWP_MutexUnlock(lock);
	return count;
}

#if __has_include(<tuxedo/ppc/exception.h>)
#define FATFS_FREE 6      // free_clst and n_fatent, as words of the FatFs object
#define FATFS_ENTRIES 8   // (libogc 3.1.0's f_getfree: lwz 24(fs), lwz 32(fs))

// FatFs: forget the count v came from, so that the next statvfs counts.
static bool fatfs_forget(const char *dev, const struct statvfs *v) {
	const devoptab_t *d = GetDeviceOpTab(dev);
	int off = fatfs_offset();
	vu32 *fs;

	if (off < 0 || !d || !d->deviceData)
		return false;
	fs = (vu32 *) ((u8 *) d->deviceData + off);
	if (fs[FATFS_FREE] != (u32) v->f_bfree || fs[FATFS_ENTRIES] - 2 != (u32) v->f_blocks)
		return false;
	fs[FATFS_FREE] = 0xffffffff;
	return true;
}
#else
static bool fatfs_forget(const char *dev, const struct statvfs *v) {
	(void) dev;
	(void) v;
	return false;
}
#endif

s32 devfile_get_space(const char *path, bool count, devfile_space *out) {
	char dev[16];
	const char *colon = strchr(path, ':');
	struct statvfs v;
	bool counted;

	memset(out, 0, sizeof(*out));
	if (!colon || colon - path + 3 > (int) sizeof(dev))
		return -EINVAL;
	memcpy(dev, path, colon - path + 1);
	strcpy(dev + (colon - path + 1), "/");
	if (FindDevice(dev) < 0)
		return -ENODEV;
	counted = fat_note(dev, count);
	errno = 0;
	if (statvfs(dev, &v))
		return errno ? -errno : -EIO;
	if (count && !counted && fatfs_forget(dev, &v)) {
		counted = true;
		if (statvfs(dev, &v))
			return errno ? -errno : -EIO;
	}
	if (!v.f_frsize || !v.f_blocks)
		return -EIO;
	out->cluster = v.f_frsize;
	out->total = (u64) v.f_blocks * v.f_frsize;
	out->free = (u64) v.f_bavail * v.f_frsize;
	out->counted = counted;
	return 0;
}

// Op F: the device's size as JSON; count (the header's size, 1) counts.
static void file_space(s32 s, const char *path, bool count) {
	char buf[160];
	devfile_space sp;
	u64 start = gettime();
	s32 err = devfile_get_space(path, count, &sp);
	int n = snprintf(buf, sizeof(buf), "{\"total\":%llu,\"free\":%llu,\"cluster\":%u,"
					 "\"counted\":%s,\"ms\":%u}", (unsigned long long) sp.total,
					 (unsigned long long) sp.free, (unsigned) sp.cluster,
					 sp.counted ? "true" : "false",
					 (unsigned) ticks_to_millisecs(diff_ticks(start, gettime())));

	devfile_reply(s, err, err ? NULL : buf, err ? 0 : n);
}

// Has libfat's statvfs keep the running count, for an app that calls it
// itself: its one call of _FAT_partition_readFSinfo becomes a nop. Nothing is
// changed unless exactly that call is found (never with FatFs).
void devfile_keep_free_count(void) {
	extern void _FAT_partition_readFSinfo(void *partition) __attribute__((weak));
	u32 *op = (u32 *) _FAT_statvfs_r;
	int i;

	if (!op || !_FAT_partition_readFSinfo)
		return;
	for (i = 0; i < 40 && op[i] != 0x4e800020; ++i)   // to its blr
		if ((op[i] & 0xfc000003) == 0x48000001 &&
				(const u8 *) &op[i] + ((s32) (op[i] << 6) >> 6 & ~3) ==
				(const u8 *) _FAT_partition_readFSinfo) {
			op[i] = 0x60000000;
			DCFlushRange(&op[i], 4);
			ICInvalidateRange(&op[i], 4);
			return;
		}
}

// Whether the card has room for size bytes: the upload is written beside
// the file it replaces, so all of it, and one cluster for the rounding.
// Refused before any data arrives, so a big upload to a full card fails at
// once instead of after the whole transfer. 0, or -ENOSPC.
static s32 room_for(const char *path, u32 size) {
	devfile_space sp;

	if (devfile_get_space(path, false, &sp))
		return 0;   // unknown: the write itself says
	return (u64) size + sp.cluster > sp.free ? -ENOSPC : 0;
}

// Create each parent directory of path.
static void make_parents(char *path) {
	char *p = strchr(path, '/');

	while (p && (p = strchr(p + 1, '/'))) {
		*p = 0;
		mkdir(path, 0777);
		*p = '/';
	}
}

// Protocol 1 upload: raw bytes, no checksum. Kept for older clients.
static s32 file_put_raw(s32 s, const char *path, const char *part, u32 size) {
	devstream_stats *st = &devfile_last.st;
	FILE *f;
	u32 left = size;
	s32 err = 0;

	f = fopen(part, "wb");
	if (!f)
		err = -errno;

	// Read the whole upload even after an error, so the reply stays in sync.
	while (left) {
		u32 block = left > DEVFILE_CHUNK ? DEVFILE_CHUNK : left;
		u64 t0 = gettime();

		if (abort_requested) {
			err = -EINTR;
			break;
		}
		if (!tcp_read(s, chunk, block, NULL, NULL)) {
			err = -ECONNRESET;
			break;
		}
		u64 t1 = gettime();
		if (f && !err && fwrite(chunk, 1, block, f) != block)
			err = errno ? -errno : -ENOSPC;
		// as devstream_put: a failed upload's file must own what it took
		if (f && !err && left == size && block < size && (fflush(f) || fsync(fileno(f))))
			err = errno ? -errno : -EIO;
		st->net += diff_ticks(t0, t1);
		st->disk += diff_ticks(t1, gettime());
		st->wire += block;
		st->raw += block;
		left -= block;
	}

	if (f && fclose(f) && !err)
		err = -errno;

	if (!err) {
		unlink(path);
		if (rename(part, path))
			err = -errno;
	} else if (f) {
		unlink(part);
	}

	return err;
}

// Protocol 1 download: reply header, then raw bytes.
static void file_get_raw(s32 s, const char *path) {
	devstream_stats *st = &devfile_last.st;
	struct stat sb;
	u8 hdr[8];
	FILE *f;
	u32 left;

	if (stat(path, &sb) || !S_ISREG(sb.st_mode)) {
		devfile_reply(s, -ENOENT, NULL, 0);
		return;
	}

	f = fopen(path, "rb");
	if (!f) {
		devfile_reply(s, -errno, NULL, 0);
		return;
	}

	left = sb.st_size;
	st->size = left;
	put_u32(hdr, 0);
	put_u32(hdr + 4, left);
	if (devfile_send_all(s, hdr, sizeof(hdr))) {
		while (left) {
			u32 block = left > DEVFILE_CHUNK ? DEVFILE_CHUNK : left;
			u64 t0 = gettime();

			// A short read means the file changed; pad so the length holds.
			size_t got = fread(chunk, 1, block, f);
			if (got < block)
				memset(chunk + got, 0, block - got);
			u64 t1 = gettime();
			bool ok = !abort_requested && devfile_send_all(s, chunk, block);
			st->disk += diff_ticks(t0, t1);
			st->net += diff_ticks(t1, gettime());
			st->wire += block;
			st->raw += block;
			if (!ok)
				break;
			left -= block;
		}
	}
	fclose(f);
}

// One entry of a listing or a stat: "<d|f> <size> <mtime> <attrs> <name>".
// mtime is seconds since 1970 by the Wii's clock (FAT keeps local time
// without a zone; HBCS "time" reads the same clock, so a client can line
// them up); attrs are the FAT attributes as letters, r (read-only), h
// (hidden), s (system) and a (archive), in that order, or "-" for none. A
// directory's size is 0.
static int entry_line(char *out, size_t size, const struct stat *st, const char *path,
					  const char *name) {
	bool dir = S_ISDIR(st->st_mode);
	char attrs[5];

	attr_letters(path_attr(path, st), attrs);
	return snprintf(out, size, "%c %lld %lld %s %s\n", dir ? 'd' : 'f',
					dir ? 0LL : (long long) st->st_size, (long long) st->st_mtime, attrs, name);
}

// Op S: the entry line for one path.
static void file_stat(s32 s, const char *path) {
	char line[DEVFILE_PATH_MAX + 64];
	const char *base = strrchr(path, '/');
	struct stat st;

	if (stat(path, &st)) {
		devfile_reply(s, -errno, NULL, 0);
		return;
	}
	devfile_reply(s, 0, line, entry_line(line, sizeof(line), &st, path, base ? base + 1 : path));
}

static void file_list(s32 s, const char *path) {
	char full[DEVFILE_PATH_MAX * 2];
	struct dirent *de;
	struct stat st;
	char *buf;
	size_t n = 0;
	DIR *d;

	d = opendir(path);
	if (!d) {
		devfile_reply(s, -errno, NULL, 0);
		return;
	}

	buf = malloc(DEVFILE_LIST_MAX);
	if (!buf) {
		closedir(d);
		devfile_reply(s, -ENOMEM, NULL, 0);
		return;
	}

	// "#list 2", then one entry_line() per entry. A listing that reaches the
	// buffer limit ends with "! truncated".
	n = snprintf(buf, DEVFILE_LIST_MAX, "#list 2\n");
	while ((de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		if (n >= DEVFILE_LIST_MAX - DEVFILE_PATH_MAX - 64) {
			n += snprintf(buf + n, DEVFILE_LIST_MAX - n, "! truncated\n");
			break;
		}
		// A name too long for the path buffer cannot be stat'ed: skip it.
		if (snprintf(full, sizeof(full), "%s/%s", path, de->d_name) >= (int) sizeof(full) ||
				stat(full, &st))
			continue;
		n += entry_line(buf + n, DEVFILE_LIST_MAX - n, &st, full, de->d_name);
	}
	closedir(d);

	devfile_reply(s, 0, buf, n);
	free(buf);
}

// Reply with the file's size and CRC-32, so clients can skip unchanged files.
static void file_checksum(s32 s, const char *path) {
	struct stat st;
	u8 out[8];
	uLong crc = crc32(0, Z_NULL, 0);
	size_t got;
	FILE *f;

	if (stat(path, &st)) {
		devfile_reply(s, -ENOENT, NULL, 0);
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		devfile_reply(s, -EISDIR, NULL, 0);
		return;
	}

	f = fopen(path, "rb");
	if (!f) {
		devfile_reply(s, -errno, NULL, 0);
		return;
	}
	while ((got = fread(chunk, 1, DEVFILE_CHUNK, f)) > 0 && !abort_requested)
		crc = crc32(crc, chunk, got);
	fclose(f);

	put_u32(out, st.st_size);
	put_u32(out + 4, crc);
	devfile_reply(s, abort_requested ? -EINTR : 0, out, sizeof(out));
}

static bool dir_empty(const char *path) {
	DIR *d = opendir(path);
	struct dirent *de;
	bool empty = true;

	if (!d)
		return true;            // the delete itself says
	while (empty && (de = readdir(d)))
		empty = !strcmp(de->d_name, ".") || !strcmp(de->d_name, "..");
	closedir(d);
	return empty;
}

// Op A: change attributes. size's low byte holds the values, its next byte
// the mask of those to change: r 0x01, h 0x02, s 0x04, a 0x20 (FAT's own
// bits; no others). The reply is the attributes after, as letters.
static void file_attr(s32 s, const char *path, u32 size) {
	int value = size & 0xff, mask = (size >> 8) & 0xff;
	struct stat st;
	char attrs[5];
	s32 err;

	if ((mask & ~FA_SETTABLE) || (size >> 16)) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	if (stat(path, &st)) {
		devfile_reply(s, -ENOENT, NULL, 0);
		return;
	}
	err = mask ? set_attr(path, value, mask) : 0;
	if (err) {
		devfile_reply(s, err, NULL, 0);
		return;
	}
	attr_letters(path_attr(path, &st), attrs);
	devfile_reply(s, 0, attrs, strlen(attrs));
}

// Op R: rename or move. The request's path is the source; size is the length
// of the destination path, which follows it. A destination ending in "/", or
// one that is a folder already, means "into that folder", keeping the name.
// Missing folders above the destination are made. Both must be on the same
// device (EXDEV: a move between devices is a copy and a delete, which the
// client does). An existing destination is EEXIST unless flags bit 1 asks to
// replace it, and only a file is replaced. A folder cannot move into itself.
// The reply's payload is the destination as it ended up.
// Whether two stats are the same file or folder. FAT names it more ways than
// a byte compare sees: in any case (non-ASCII too), so "Ete" and "ETE" or
// "Été" and "été" are one entry. Same type, size and time (and inode, where
// the FS gives one) is taken as the same: a false match only turns a replace
// into a refused rename, never into a lost file.
static bool same_entry(const struct stat *a, const struct stat *b) {
	if (a->st_ino && b->st_ino && a->st_ino != b->st_ino)
		return false;
	return S_ISDIR(a->st_mode) == S_ISDIR(b->st_mode) && a->st_size == b->st_size &&
		   a->st_mtime == b->st_mtime;
}

// Whether two paths could name one entry on FAT: the same length, ASCII
// equal but for case, and only non-ASCII bytes free to differ (their case
// too). With same_entry, this tells "Été" from "été" (one entry) apart from
// two folders made in the same second (two entries, the same stat).
static bool may_alias(const char *a, const char *b) {
	if (strlen(a) != strlen(b))
		return false;
	for (; *a; ++a, ++b) {
		unsigned char x = *a, y = *b;
		if (x < 0x80 && y < 0x80 ? tolower(x) != tolower(y) : (x < 0x80) != (y < 0x80))
			return false;
	}
	return true;
}

// Whether a folder (from) is dst or one of the folders above it.
static bool inside_itself(const char *src, const struct stat *from, const char *dst) {
	char up[DEVFILE_PATH_MAX];
	struct stat st;
	char *p;

	strcpy(up, dst);
	for (p = strrchr(up, '/'); p && p > strchr(up, '/'); p = strrchr(up, '/')) {
		*p = 0;
		if (may_alias(src, up) && !stat(up, &st) && same_entry(from, &st))
			return true;
	}
	return false;
}

// Op R: rename or move. The request's path is the source; size is the length
// of the destination path, which follows it. A destination ending in "/", or
// one that is a folder already, means "into that folder", keeping the name.
// Missing folders above the destination are made. Both must be on the same
// device (EXDEV: a move between devices is a copy and a delete, which the
// client does). An existing destination is EEXIST unless flags bit 1 asks to
// replace it, and only a file that is not read-only is replaced. A folder
// cannot move into itself, and neither a device root nor <device>:/apps
// moves. The reply's payload is the destination as it ended up.
static void file_move(s32 s, const char *src, u32 size, u8 flags, devfile_change_fn changed) {
	char dst[DEVFILE_PATH_MAX];
	const char *colon = strchr(src, ':');
	const char *base = strrchr(src, '/');
	struct stat from, to;
	size_t n;
	bool into, there, alias;
	s32 err = 0;

	if (!size || size >= sizeof(dst) || !tcp_read(s, (u8 *) dst, size, NULL, NULL)) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	dst[size] = 0;

	// A device root ("sd:/") or the apps folder itself is not a thing to move.
	if (!colon || !colon[2] || !strcasecmp(colon + 1, "/apps")) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	if (stat(src, &from)) {
		devfile_reply(s, -ENOENT, NULL, 0);
		return;
	}

	n = strlen(dst);
	into = n > 0 && dst[n - 1] == '/';
	if (into && n > 1 && dst[n - 2] != ':')
		dst[--n] = 0;               // "sd:/apps/x/" -> "sd:/apps/x", then the name
	if (valid_path(dst) && devfile_mount_hook)
		devfile_mount_hook(dst);
	if (!valid_path(dst)) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	there = !stat(dst, &to);
	alias = there && may_alias(src, dst) && same_entry(&from, &to);   // the source, by another name
	// Into a folder: an explicit "/", or a folder that is there (and is not
	// the source itself: that is a rename).
	if (into || (there && S_ISDIR(to.st_mode) && !alias)) {
		if (n + 1 + strlen(base + 1) >= sizeof(dst)) {
			devfile_reply(s, -ENAMETOOLONG, NULL, 0);
			return;
		}
		if (dst[n - 1] != '/')
			dst[n++] = '/';
		strcpy(dst + n, base + 1);
		if (!valid_path(dst)) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return;
		}
		there = !stat(dst, &to);
		alias = there && may_alias(src, dst) && same_entry(&from, &to);
	}

	if (strncmp(src, dst, colon - src + 1))
		err = -EXDEV;
	else if (S_ISDIR(from.st_mode) && inside_itself(src, &from, dst))
		err = -EINVAL;              // a folder into itself, however it is spelt
	else if (!strcmp(src, dst))
		err = 0;                    // nothing to do
	else if (there && !alias) {
		// Something else is there.
		if (!(flags & DEVNET_FLAG_REPLACE))
			err = -EEXIST;
		else if (S_ISDIR(to.st_mode))
			err = -EISDIR;
		else if (S_ISDIR(from.st_mode))
			err = -ENOTDIR;
		else if (path_attr(dst, &to) & FA_RO)
			err = -EACCES;          // read-only is kept, on every libogc
		else if (unlink(dst))
			err = -errno;
	}
	if (!err && strcmp(src, dst)) {
		make_parents(dst);
		if (rename(src, dst))
			err = -errno;
	}
	if (!err && changed) {
		changed(src);
		changed(dst);
	}
	gprintf("devnet: R %s -> %s: %d\n", src, dst, err);
	devfile_reply(s, err, err ? NULL : dst, err ? 0 : strlen(dst));
}

// Show path's display name as the file in progress.
static void set_moving(const char *path) {
	const char *name = devfile_display_name(path);
	size_t len = strlen(name);
	int next = !moving_now;

	if (len >= sizeof(moving[0]))   // a long name is cut short
		len = sizeof(moving[0]) - 1;
	memcpy(moving[next], name, len);
	moving[next][len] = 0;
	__asm__ volatile ("" ::: "memory");   // the name is whole before the swap
	moving_now = next;
}

// Op E: delete a file, or a tree, or every entry of a folder that matches a
// pattern. The Wii walks the tree itself, so one request replaces a round
// trip per entry; a first pass counts the entries so the menu can show a
// progress circle, a second deletes them. The walk is recursive but one
// path buffer serves every level and RM_DEPTH bounds it, so it cannot
// overrun the thread's stack; a deeper tree is refused with ELOOP before
// anything is deleted, and hbc.py then falls back to one request per entry.
#define RM_DEPTH 16

enum { RM_GUARD, RM_COUNT, RM_DELETE };

static char rm_path[DEVFILE_PATH_MAX];
static u32 rm_done, rm_total;

// Count or delete the entry named by rm_path (left as it was found).
static s32 rm_walk(int mode, bool recursive, u32 depth) {
	struct dirent *de;
	struct stat st;
	size_t len, nlen;
	bool found;
	s32 err = 0;
	DIR *d;

	if (abort_requested)
		return -EINTR;
	if (stat(rm_path, &st))
		return -errno;

	if (S_ISDIR(st.st_mode) && recursive) {
		if (depth >= RM_DEPTH)
			return -ELOOP;
		len = strlen(rm_path);
		// Deleting takes the first entry and reopens the folder each time:
		// on a real SD card, removing entries while libfat still iterates
		// the folder left later file creation hanging.
		for (found = true; !err && found; ) {
			d = opendir(rm_path);
			if (!d)
				return -errno;
			found = false;
			while (!err && (de = readdir(d))) {
				if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
					continue;
				nlen = strlen(de->d_name);
				if (len + 1 + nlen >= sizeof(rm_path)) {
					err = -ENAMETOOLONG;
					break;
				}
				rm_path[len] = '/';
				memcpy(rm_path + len + 1, de->d_name, nlen + 1);
				if (mode == RM_DELETE) {
					found = true;
					break;
				}
				err = rm_walk(mode, recursive, depth + 1);
				rm_path[len] = 0;
			}
			closedir(d);
			if (found) {
				err = rm_walk(mode, recursive, depth + 1);
				rm_path[len] = 0;
			}
		}
		if (err)
			return err;
	} else if (S_ISDIR(st.st_mode) && mode == RM_COUNT && !dir_empty(rm_path)) {
		return -ENOTEMPTY;   // refused before anything is deleted
	}

	if (mode == RM_COUNT) {
		// A read-only entry is kept, as op D keeps it; found while
		// counting, so nothing is deleted.
		if (path_attr(rm_path, &st) & FA_RO)
			return -EACCES;
		++rm_total;
		return 0;
	}
	// The screen keeps the requested name; only the circle advances.
	if (S_ISDIR(st.st_mode) ? rmdir(rm_path) : unlink(rm_path))
		return -errno;
	devfile_last.st.raw = ++rm_done;
	return 0;
}

// Run one pass over the target: the path itself, or each entry of its
// folder that matches pattern. A protected path ends the pass with EPERM.
// RM_GUARD only checks the matches, so "sd:/*" is refused before the count
// walks the rest of the card.
static s32 rm_pass(int mode, const char *parent, const char *pattern, const char *target,
				   bool recursive, devfile_change_fn changed, u32 *matches) {
	struct dirent *de;
	size_t len = parent ? strlen(parent) : 0, nlen;
	s32 err = 0;
	bool sep, found;
	DIR *d;

	if (!pattern) {
		strcpy(rm_path, target);
		if (devfile_protected(rm_path))
			return -EPERM;
		err = rm_walk(mode, recursive, 0);
		if (!err && mode == RM_DELETE && changed)
			changed(target);
		return err;
	}

	// As in rm_walk, deleting reopens the folder for each match.
	for (found = true; !err && found; ) {
		d = opendir(parent);
		if (!d)
			return -errno;
		found = false;
		while (!err && (de = readdir(d))) {
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") ||
					!devfile_glob_match(pattern, de->d_name))
				continue;
			nlen = strlen(de->d_name);
			sep = len && parent[len - 1] != '/';
			if (len + sep + nlen >= sizeof(rm_path)) {
				err = -ENAMETOOLONG;
				break;
			}
			memcpy(rm_path, parent, len);
			if (sep)
				rm_path[len] = '/';
			memcpy(rm_path + len + sep, de->d_name, nlen + 1);
			if (devfile_protected(rm_path))
				err = -EPERM;
			else if (mode == RM_DELETE) {
				found = true;
				break;
			} else if (mode == RM_COUNT)
				err = rm_walk(mode, recursive, 0);
			if (!err && mode == RM_COUNT)
				++*matches;
		}
		closedir(d);
		if (found) {
			err = rm_walk(mode, recursive, 0);
			if (!err && changed)
				changed(rm_path);
		}
	}
	return err;
}

// Reply payload on success: u32 entries deleted.
static void file_remove(s32 s, const char *path, u8 flags, devfile_change_fn changed) {
	char parent[DEVFILE_PATH_MAX];
	const char *pattern = NULL;
	bool recursive = flags & DEVNET_FLAG_RECURSIVE;
	u32 matches = 0;
	u8 out[8];
	bool deleting = false;
	s32 err;

	parent[0] = 0;

	if (flags & DEVNET_FLAG_GLOB) {
		const char *slash = strrchr(path, '/');
		size_t plen;

		if (!slash) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return;
		}
		plen = slash - path;
		// Wildcards only in the last component.
		memcpy(parent, path, plen);
		parent[plen] = 0;
		if (devfile_has_wildcard(parent)) {
			devfile_reply(s, -EINVAL, NULL, 0);
			return;
		}
		if (devfile_has_wildcard(slash + 1)) {
			pattern = slash + 1;
			if (plen && parent[plen - 1] == ':') {   // "sd:/*.log": the root
				parent[plen++] = '/';
				parent[plen] = 0;
			}
			if (devfile_glob_refused(parent, recursive)) {
				devfile_reply(s, -EPERM, NULL, 0);
				return;
			}
		}
	}

	rm_done = rm_total = 0;
	err = pattern ? rm_pass(RM_GUARD, parent, pattern, path, recursive, NULL, NULL) : 0;
	if (!err)
		err = rm_pass(RM_COUNT, parent, pattern, path, recursive, NULL, &matches);
	if (!err && pattern && !matches)
		err = -ENOENT;
	if (!err) {
		devfile_last.st.size = rm_total;   // the circle fills from here
		deleting = true;
		err = rm_pass(RM_DELETE, parent, pattern, path, recursive, changed, NULL);
	}
	gprintf("devnet: E %s: %d, %u deleted\n", path, err, (unsigned) rm_done);
	put_u32(out, rm_done);
	put_u32(out + 4, rm_total);
	// Success: u32 deleted (a client reads 4 bytes, or 8 with the total). A
	// failure after deleting began also carries both, so the client can say how
	// far it got; a failure before that (nothing deleted) has no payload.
	if (!err)
		devfile_reply(s, 0, out, 4);
	else
		devfile_reply(s, err, deleting ? out : NULL, deleting ? sizeof(out) : 0);
}

// Read and drop n bytes the client sent after the request (op R's
// destination), so a reply made before reading them is not lost to a reset
// when the socket closes on unread data.
static void drain(s32 s, u32 n) {
	u8 junk[64];

	while (n) {
		u32 k = n < sizeof(junk) ? n : sizeof(junk);
		if (!tcp_read(s, junk, k, NULL, NULL))
			return;
		n -= k;
	}
}

// Op H: the size and CRC-32 of a file, or of every file in a folder's tree,
// read from the card itself: through a second volume with no cache
// (devfile_card_open), so no sector comes from what an earlier read left
// in the FAT cache. A client that downloaded the files checks its copies
// against the card without the data crossing the network again (hbc.py
// move). One request walks the whole tree, as op E does, with one path
// buffer and HASH_DEPTH bounding the recursion. The reply is text:
// "#hash 1", then "f <size> <crc32, 8 hex digits> <rel>" for each file and
// "d <rel>" for each folder under the requested one, rel relative to it (a
// requested file is listed by its own name), and "! truncated" when the
// lines reached DEVFILE_LIST_MAX (the client asks again for what is
// missing). Hosts without a hook (the agent) answer ENOSYS.
#define HASH_DEPTH 16

static char hash_path[DEVFILE_PATH_MAX + 16];
static size_t hash_top;   // the requested path's length in hash_path
static char *hash_buf;
static size_t hash_len;
static bool hash_full;

static s32 hash_file(u32 *size, u32 *crc) {
	uLong c = crc32(0, Z_NULL, 0);
	u32 n = 0;
	ssize_t got;
	s32 err;
	int fd;

	fd = open(hash_path, O_RDONLY);
	if (fd < 0)
		return -errno;
	while ((got = read(fd, chunk, DEVFILE_CHUNK)) > 0 && !abort_requested) {
		c = crc32(c, chunk, got);
		n += got;
		devfile_last.st.raw += got;
	}
	err = abort_requested ? -EINTR : got < 0 ? -errno : 0;
	close(fd);
	*size = n;
	*crc = c;
	return err;
}

static void hash_add(const char *kind, u32 size, u32 crc, const char *rel) {
	if (hash_full)
		return;
	if (hash_len >= DEVFILE_LIST_MAX - DEVFILE_PATH_MAX - 64) {
		hash_full = true;
		return;
	}
	if (*kind == 'f')
		hash_len += snprintf(hash_buf + hash_len, DEVFILE_LIST_MAX - hash_len,
							 "f %u %08x %s\n", (unsigned) size, (unsigned) crc, rel);
	else
		hash_len += snprintf(hash_buf + hash_len, DEVFILE_LIST_MAX - hash_len, "d %s\n", rel);
}

static s32 hash_walk(u32 depth) {
	const char *rel = depth ? hash_path + hash_top + 1 : strrchr(hash_path, '/') + 1;
	struct dirent *de;
	struct stat st;
	size_t len, nlen;
	s32 err = 0;
	DIR *d;

	if (abort_requested)
		return -EINTR;
	if (stat(hash_path, &st))
		return -errno;
	if (!S_ISDIR(st.st_mode)) {
		u32 size = 0, crc = 0;

		err = hash_file(&size, &crc);
		if (!err)
			hash_add("f", size, crc, rel);
		return err;
	}
	if (depth)
		hash_add("d", 0, 0, rel);
	if (depth >= HASH_DEPTH)
		return -ELOOP;
	len = strlen(hash_path);
	d = opendir(hash_path);
	if (!d)
		return -errno;
	while (!err && !hash_full && (de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
			continue;
		nlen = strlen(de->d_name);
		if (len + 1 + nlen >= sizeof(hash_path)) {
			err = -ENAMETOOLONG;
			break;
		}
		hash_path[len] = '/';
		memcpy(hash_path + len + 1, de->d_name, nlen + 1);
		err = hash_walk(depth + 1);
		hash_path[len] = 0;
	}
	closedir(d);
	return err;
}

static void file_hash(s32 s, const char *path) {
	const char *colon = strchr(path, ':');
	s32 err;

	if (!devfile_card_open || !devfile_card_close) {
		devfile_reply(s, -ENOSYS, NULL, 0);
		return;
	}
	// A device root has no name to list it by; nothing asks for one.
	if (!colon || !colon[1] || !colon[2]) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	hash_buf = malloc(DEVFILE_LIST_MAX);
	if (!hash_buf) {
		devfile_reply(s, -ENOMEM, NULL, 0);
		return;
	}
	err = devfile_card_open(path, hash_path, sizeof(hash_path));
	if (err) {
		free(hash_buf);
		hash_buf = NULL;
		devfile_reply(s, err, NULL, 0);
		return;
	}
	hash_top = strlen(hash_path);
	hash_full = false;
	hash_len = snprintf(hash_buf, DEVFILE_LIST_MAX, "#hash 1\n");
	err = hash_walk(0);
	devfile_card_close();
	if (!err && hash_full)
		hash_len += snprintf(hash_buf + hash_len, DEVFILE_LIST_MAX - hash_len, "! truncated\n");
	devfile_reply(s, err, err ? NULL : hash_buf, err ? 0 : hash_len);
	free(hash_buf);
	hash_buf = NULL;
}

static void file_request(s32 s, const u8 *hdr, devfile_change_fn changed) {
	char path[DEVFILE_PATH_MAX];
	char part[DEVFILE_PATH_MAX + 8];
	u8 op = hdr[4];
	u16 path_len = get_u16(hdr + 6);
	u32 size = get_u32(hdr + 8);
	bool trailing_slash;
	struct stat st;
	s32 err;

	if (!path_len || path_len >= sizeof(path) ||
			!tcp_read(s, (u8 *) path, path_len, NULL, NULL)) {
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}
	path[path_len] = 0;
	trailing_slash = path[path_len - 1] == '/';

	// Strip one trailing slash so "sd:/apps/" lists like "sd:/apps".
	if (path_len > 4 && path[path_len - 1] == '/' && path[path_len - 2] != ':')
		path[path_len - 1] = 0;

	if (valid_path(path) && devfile_mount_hook)
		devfile_mount_hook(path);
	if (!valid_path(path)) {
		if (op == 'R' && size < DEVFILE_PATH_MAX)
			drain(s, size);
		devfile_reply(s, -EINVAL, NULL, 0);
		return;
	}

	gprintf("devnet: %c %s (%u)\n", op, path, size);
	if (strchr("pPgGDE", op)) {
		set_moving(path);
		devfile_last.st.size = op == 'p' || op == 'P' ? size : 0;
	}

	switch (op) {
	case 'P':
	case 'p':
		// An oversized upload cannot be drained sensibly; the reply closes it.
		if (size > DEVFILE_PUT_MAX) {
			devfile_reply(s, -EFBIG, NULL, 0);
			break;
		}
		// "sd:/apps/new/" names a directory, not a file to create.
		if (trailing_slash) {
			devfile_reply(s, -EISDIR, NULL, 0);
			break;
		}
		// Over a read-only file: refused before any data, as a normal FS does.
		err = !stat(path, &st) && (path_attr(path, &st) & FA_RO) ? -EACCES : room_for(path, size);
		if (err) {
			devfile_reply(s, err, NULL, 0);
			break;
		}
		make_parents(path);
		snprintf(part, sizeof(part), "%s.part", path);
		err = op == 'p' ? devstream_put(s, path, part, size, &devfile_last.st)
						: file_put_raw(s, path, part, size);
		if (!err && changed)
			changed(path);
		devfile_reply(s, err, NULL, 0);
		break;
	case 'C':
		file_checksum(s, path);
		break;
	case 'H':
		file_hash(s, path);
		break;
	case 'G':
		file_get_raw(s, path);
		break;
	case 'g':
		devstream_get(s, path, hdr[5] & DEVNET_FLAG_COMPRESS, &devfile_last.st);
		break;
	case 'L':
		file_list(s, path);
		break;
	case 'S':
		file_stat(s, path);
		break;
	case 'F':
		file_space(s, path, size & 1);
		break;
	case 'D':
		// FatFs answers a folder that is not empty and a read-only entry
		// alike (FR_DENIED, EACCES): say which, as a normal FS does.
		if (stat(path, &st))
			err = -ENOENT;
		else if (S_ISDIR(st.st_mode) && !dir_empty(path))
			err = -ENOTEMPTY;
		else if (path_attr(path, &st) & FA_RO)
			err = -EACCES;
		else if (S_ISDIR(st.st_mode))
			err = rmdir(path) ? -errno : 0;
		else
			err = unlink(path) ? -errno : 0;
		if (!err && changed)
			changed(path);
		devfile_reply(s, err, NULL, 0);
		break;
	case 'M':
		make_parents(path);
		err = mkdir(path, 0777) && errno != EEXIST ? -errno : 0;
		devfile_reply(s, err, NULL, 0);
		break;
	case 'R':
		file_move(s, path, size, hdr[5], changed);
		break;
	case 'A':
		file_attr(s, path, size);
		break;
	case 'E':
		file_remove(s, path, hdr[5], changed);
		break;
	default:
		devfile_reply(s, -ENOSYS, NULL, 0);
		break;
	}
}

void devfile_handle(s32 s, const u8 *hdr, s32 prio, s32 restore_prio,
					devfile_change_fn changed) {
	u64 start = gettime();

	memset(&devfile_last, 0, sizeof(devfile_last));
	devfile_last.op = hdr[4];
	devfile_last.bytes = get_u32(hdr + 8);

	chunk = memalign(32, DEVFILE_CHUNK);
	if (!chunk) {
		if (hdr[4] == 'R' && get_u16(hdr + 6) < DEVFILE_PATH_MAX && get_u32(hdr + 8) < DEVFILE_PATH_MAX)
			drain(s, get_u16(hdr + 6) + get_u32(hdr + 8));
		devfile_reply(s, -ENOMEM, NULL, 0);
		return;
	}

	abort_requested = false;
	active_socket = s;
	request_prio = prio;
	busy = true;
	LWP_SetThreadPriority(LWP_GetSelf(), prio);
	file_request(s, hdr, changed);
	LWP_SetThreadPriority(LWP_GetSelf(), restore_prio);
	active_socket = -1;
	busy = false;

	free(chunk);
	chunk = NULL;
	devfile_last.total = diff_ticks(start, gettime());
}

char devfile_progress(const char **name, u32 *done, u32 *total) {
	char op = devfile_last.op;

	if (!busy || !op || !strchr("pPgGDE", op))
		return 0;
	*name = moving[moving_now];
	*done = devfile_last.st.raw;
	*total = devfile_last.st.size;
	return op == 'p' || op == 'P' ? 'p' : op == 'D' || op == 'E' ? 'd' : 'g';
}

bool devfile_aborted(void) {
	return abort_requested;
}

s32 devfile_prio(void) {
	return request_prio;
}

void devfile_abort(void) {
	s32 sock = active_socket;
	int i;

	if (!busy)
		return;

	gprintf("devnet: aborting the active transfer\n");
	abort_requested = true;
	// Unblock a read or write that is waiting on the PC.
	if (sock >= 0)
		net_shutdown(sock, 2);

	for (i = 0; i < 150 && busy; ++i)
		usleep(20 * 1000);
	if (busy)
		gprintf("devnet: transfer did not stop\n");
}

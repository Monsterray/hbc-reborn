/*
 * mboard.c - the Wii Message Board from homebrew; see mboard.h and
 * docs/mboard/README.md. Public domain.
 *
 * In order: bytes, the VFF (FAT16 and FAT12 volumes in NAND files), the play
 * history (cdb.vff), the mailboxes (posts and sends), the Address Book,
 * text, and the libogc half (IOS, KD, the settings), which MBOARD_NO_OGC
 * leaves out.
 *
 * A post writes what the Revolution SDK's NWC24CommitMsg() writes for a
 * message a game addresses to its own Wii (its loop-back delivery), and a
 * send what it writes for one to another Wii, field for field. The
 * Address Book is written as NWC24WriteFriendInfo(), UpdateFriendInfo() and
 * DeleteFriendInfo() write it. The play-history writer is the one the
 * Homebrew Channel logs with (its Makefile builds this file's cores for
 * playtime.c), checked byte for byte against the reference writer the Wii
 * Menu accepted (tools/msgboard/cdb_log.py, in tests/host/test_mboard.py).
 */

#include <stdlib.h>
#include <string.h>

#include "mboard.h"

/* ---- Bytes ------------------------------------------------------------- */

static uint32_t get32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t v) {
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static uint64_t get64(const uint8_t *p) {
	return (uint64_t) get32(p) << 32 | get32(p + 4);
}

static void put64(uint8_t *p, uint64_t v) {
	put32(p, v >> 32);
	put32(p + 4, (uint32_t) v);
}

static void put16(uint8_t *p, uint16_t v) {
	p[0] = v >> 8;
	p[1] = (uint8_t) v;
}

static uint16_t le16(const uint8_t *p) {
	return p[0] | p[1] << 8;
}

static void put_le16(uint8_t *p, uint16_t v) {
	p[0] = v;
	p[1] = v >> 8;
}

static void put_le32(uint8_t *p, uint32_t v) {
	put_le16(p, v);
	put_le16(p + 2, v >> 16);
}

/* A Mii's creation ID (8 bytes, RFLCharData 0x18) is never all zero: an
 * empty database slot, or no Mii, which the Wii Menu drops. */
static int creation_id(const uint8_t *id) {
	int i;

	for (i = 0; i < 8 && !id[i]; ++i)
		;
	return i < 8;
}

/* zlib's CRC-32, bitwise: it runs over 0x140 bytes once per write. */
static uint32_t crc32(const uint8_t *p, uint32_t n) {
	uint32_t c = 0xffffffff;
	int k;

	while (n--) {
		c ^= *p++;
		for (k = 0; k < 8; ++k)
			c = c & 1 ? (c >> 1) ^ 0xedb88320 : c >> 1;
	}
	return ~c;
}

static uint32_t rol(uint32_t x, int n) {
	return x << n | x >> (32 - n);
}

/* SHA-1 of fewer than 56 bytes: one block. */
static void sha1_short(const uint8_t *msg, uint32_t n, uint8_t out[20]) {
	uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
	uint32_t w[80], a, b, c, d, e, f, k, t;
	uint8_t block[64];
	int i;

	memset(block, 0, sizeof(block));
	memcpy(block, msg, n);
	block[n] = 0x80;
	put32(block + 60, n * 8);
	for (i = 0; i < 80; ++i)
		w[i] = i < 16 ? get32(block + 4 * i) : rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
	for (i = 0; i < 80; ++i) {
		if (i < 20)
			f = (b & c) | (~b & d), k = 0x5a827999;
		else if (i < 40)
			f = b ^ c ^ d, k = 0x6ed9eba1;
		else if (i < 60)
			f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
		else
			f = b ^ c ^ d, k = 0xca62c1d6;
		t = rol(a, 5) + f + e + k + w[i];
		e = d, d = c, c = rol(b, 30), b = a, a = t;
	}
	h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
	for (i = 0; i < 5; ++i)
		put32(out + 4 * i, h[i]);
}

/* The Wii Menu's CDBInitHashedMacAddr(): cdbwiiid.dat is the SHA-1 of the
 * wireless MAC and "uyy", then 20 zero bytes; its first 8 are the ID. */
void mboard_wiiid(const uint8_t mac[6], uint8_t wiiid[8]) {
	uint8_t in[9], digest[20];

	memcpy(in, mac, 6);
	memcpy(in + 6, "uyy", 3);
	sha1_short(in, sizeof(in), digest);
	memcpy(wiiid, digest, 8);
}

/* ---- VFF: the Wii's FAT volume in a NAND file --------------------------
 * A 0x20-byte header, two FATs, a 0x1000-byte root directory, then 512-byte
 * clusters from cluster 2. FAT16 for the big volumes (cdb.vff,
 * wc24recv.mbx), FAT12 below 4085 clusters (wc24send.mbx, 2 MiB). Either
 * way each FAT is as long as a FAT16 one would be (two bytes a cluster):
 * the bench Wii's send box has its second FAT at 0x2020 and its root at
 * 0x4020, with FAT12 entries packed at the start. */

#define CL 0x200u
#define ROOT_LEN 0x1000u
#define FAT_MAX 0x14000u
#define DIR_MAX 1024 /* entries a folder may have, 64 clusters: a full receive box's /mb
                        is 255 messages of 2 entries, and "." and "..", 512; the
                        Wii's VF library leaves a deleted message's entries
                        (0xe5) behind, so a live one can sit past 512 */

typedef struct {
	const mboard_io *io;
	uint8_t *fat;
	uint32_t fat_len, fat1, fat2, root, data, nclusters;
	int fat12;
	uint16_t eoc;     /* the end of a chain: 0xfff, or 0xffff */
	uint8_t dirty[FAT_MAX / 512];
	int err;
} vff;

typedef struct {
	uint16_t t, d;
} stamp;

static int rd(vff *v, uint32_t off, void *buf, uint32_t len) {
	if (!v->err && v->io->read(v->io->ctx, off, buf, len))
		v->err = MBOARD_E_IO;
	return v->err;
}

static int wr(vff *v, uint32_t off, const void *buf, uint32_t len) {
	if (!v->err && v->io->write(v->io->ctx, off, buf, len))
		v->err = MBOARD_E_IO;
	return v->err;
}

static int vff_open(vff *v, const mboard_io *io, uint32_t size) {
	static const uint8_t fat_head[4] = { 0xf0, 0xff, 0xff, 0xff };
	uint8_t head[16];
	uint32_t clusters;

	memset(v, 0, sizeof(*v));
	v->io = io;
	if (rd(v, 0, head, sizeof(head)))
		return v->err;
	if (memcmp(head, "VFF ", 4) || head[4] != 0xfe || head[5] != 0xff || get32(head + 8) != size ||
			(uint32_t) (head[12] << 8 | head[13]) * 16 != CL)
		return v->err = MBOARD_E_FORMAT;
	clusters = size / CL;
	v->fat_len = (clusters * 2 + 511) & ~511u;
	if (clusters < 64 || v->fat_len > FAT_MAX)
		return v->err = MBOARD_E_FORMAT;
	v->fat1 = 0x20;
	v->fat2 = v->fat1 + v->fat_len;
	v->root = v->fat2 + v->fat_len;
	v->data = v->root + ROOT_LEN;
	v->nclusters = (size - v->data) / CL + 2;
	/* FAT12 by the data clusters' count, as FAT itself decides it. */
	v->fat12 = v->nclusters - 2 < 4085;
	v->eoc = v->fat12 ? 0xfff : 0xffff;
	v->fat = malloc(v->fat_len);
	if (!v->fat)
		return v->err = MBOARD_E_MEM;
	/* The media byte and the reserved entry: f0 ff ff ff, or f0 ff ff for FAT12. */
	if (!rd(v, v->fat1, v->fat, v->fat_len) && memcmp(v->fat, fat_head, v->fat12 ? 3 : 4))
		v->err = MBOARD_E_FORMAT;
	return v->err;
}

static void vff_close(vff *v) {
	free(v->fat);
	v->fat = NULL;
}

/* Both FAT copies, only the sectors that changed: a run of changed sectors
 * in one write per copy (each write is an IOS call or more, issue #43). */
static int vff_flush(vff *v) {
	uint32_t i, j;

	for (i = 0; i < v->fat_len / 512; i = j) {
		if (!v->dirty[i]) {
			j = i + 1;
			continue;
		}
		for (j = i; j < v->fat_len / 512 && v->dirty[j]; ++j)
			v->dirty[j] = 0;
		wr(v, v->fat1 + 512 * i, v->fat + 512 * i, 512 * (j - i));
		wr(v, v->fat2 + 512 * i, v->fat + 512 * i, 512 * (j - i));
	}
	return v->err;
}

static uint32_t at(vff *v, uint16_t c) {
	return v->data + (uint32_t) (c - 2) * CL;
}

static const uint8_t zeros[CL];

/* A file's len bytes into its chain's n clusters (n = len / CL rounded up,
 * at least 1), the last cluster's tail zeroed. Each run of consecutive
 * clusters goes in one write: on the Wii each write is an IOS call with its
 * seek, and a letter's 811 seeks and 512-byte writes took 177 ms, about
 * 0.22 ms a call (README.md's Speed; issue #43). */
static int write_chain(vff *v, const uint16_t *chain, uint32_t n, const uint8_t *data, uint32_t len) {
	uint32_t i, j, start, end;

	for (i = 0; i < n && !v->err; i = j) {
		for (j = i + 1; j < n && chain[j] == chain[j - 1] + 1; ++j)
			;
		start = i * CL;
		end = j * CL < len ? j * CL : len;
		if (end > start)
			wr(v, at(v, chain[i]), data + start, end - start);
		else
			end = start;
		if (j * CL > end)
			wr(v, at(v, chain[i]) + (end - start), zeros, j * CL - end);
	}
	return v->err;
}

/* FAT12 packs two entries in three bytes: an even cluster's in the low 12
 * bits of its two bytes, an odd one's in the high 12. */
static uint16_t fat_get(vff *v, uint16_t c) {
	uint16_t w;

	if (!v->fat12)
		return le16(v->fat + 2 * c);
	w = le16(v->fat + c + c / 2);
	return c & 1 ? w >> 4 : w & 0xfff;
}

static void fat_set(vff *v, uint16_t c, uint16_t val) {
	uint32_t off;
	uint16_t w;

	if (!v->fat12) {
		put_le16(v->fat + 2 * c, val);
		v->dirty[2 * c / 512] = 1;
		return;
	}
	off = c + c / 2u;
	w = le16(v->fat + off);
	w = c & 1 ? (uint16_t) ((w & 0x000f) | val << 4) : (uint16_t) ((w & 0xf000) | (val & 0xfff));
	put_le16(v->fat + off, w);
	v->dirty[off / 512] = 1;
	v->dirty[(off + 1) / 512] = 1;
}

static int is_cluster(vff *v, uint16_t c) {
	return c >= 2 && c < (v->fat12 ? 0xff8 : 0xfff8) && c < v->nclusters;
}

static uint32_t free_clusters(vff *v) {
	uint32_t c, n = 0;

	for (c = 2; c < v->nclusters; ++c)
		n += !fat_get(v, (uint16_t) c);
	return n;
}

/* A free cluster, linked after `after` (0: a new chain). Directory clusters
 * are zeroed; file clusters are written whole by the caller. */
static uint16_t alloc(vff *v, uint16_t after, int zero) {
	uint16_t c;

	for (c = 2; c < v->nclusters; ++c)
		if (!fat_get(v, c))
			break;
	if (c >= v->nclusters) {
		v->err = MBOARD_E_FULL;
		return 0;
	}
	fat_set(v, c, v->eoc);
	if (after)
		fat_set(v, after, c);
	if (zero)
		wr(v, at(v, c), zeros, CL);
	return c;
}

/* Entry i of a directory as a byte offset, or 0 past its end: the root is a
 * fixed area, a folder its cluster chain up to DIR_MAX entries. */
static uint32_t dir_at(vff *v, uint16_t dir, int i) {
	int k;

	if (!dir)
		return i < (int) (ROOT_LEN / 32) ? v->root + 32 * (uint32_t) i : 0;
	if (i >= DIR_MAX)
		return 0;
	for (k = i / (CL / 32); k && is_cluster(v, dir); --k)
		dir = fat_get(v, dir);
	return is_cluster(v, dir) ? at(v, dir) + 32 * (uint32_t) (i % (CL / 32)) : 0;
}

static uint32_t find(vff *v, uint16_t dir, const char *name11) {
	uint8_t e[32];
	uint32_t off;
	int i;

	for (i = 0; (off = dir_at(v, dir, i)) && !rd(v, off, e, 32) && e[0]; ++i)
		if (e[0] != 0xe5 && e[11] != 0x0f && !memcmp(e, name11, 11))
			return off;
	return 0;
}

static uint16_t entry_cluster(vff *v, uint32_t off) {
	uint8_t e[32];

	if (rd(v, off, e, 32))
		return 0;
	return le16(e + 26);
}

/* need (1 or 2) consecutive free entries, growing a folder by one cluster
 * (16 entries) when it has none and is not at DIR_MAX. */
static int free_slots(vff *v, uint16_t dir, int need, uint32_t *out) {
	uint8_t e[32];
	uint32_t off;
	uint16_t last;
	int i, run, grown;

	for (grown = 0; !v->err; grown = 1) {
		for (i = 0, run = 0; (off = dir_at(v, dir, i)) && !rd(v, off, e, 32); ++i) {
			if (e[0] == 0 || e[0] == 0xe5) {
				out[run++] = off;
				if (run == need)
					return 0;
			} else {
				run = 0;
			}
		}
		if (!dir || grown || v->err || dir_at(v, dir, DIR_MAX - 1))
			break;
		for (last = dir; is_cluster(v, fat_get(v, last));)
			last = fat_get(v, last);
		if (!alloc(v, last, 1))
			break;
	}
	if (!v->err)
		v->err = MBOARD_E_FULL;
	return v->err;
}

static void put_entry(vff *v, uint32_t off, const char *name11, uint8_t attr, uint16_t cluster,
					  uint32_t size, stamp s) {
	uint8_t e[32];

	memset(e, 0, sizeof(e));
	memcpy(e, name11, 11);
	e[11] = attr;
	e[13] = 1;
	put_le16(e + 14, s.t);
	put_le16(e + 16, s.d);
	put_le16(e + 18, s.d);
	put_le16(e + 22, s.t);
	put_le16(e + 24, s.d);
	put_le16(e + 26, cluster);
	put_le32(e + 28, size);
	wr(v, off, e, 32);
}

/* The one long-name entry the Wii's VF library writes for a lower-case
 * name of up to 13 characters (the Wii Menu's "log", the mailboxes' "mb"). */
static void put_lfn(vff *v, uint32_t off, const char *name11, const char *lfn) {
	uint8_t e[32], sum = 0, units[26];
	size_t k, len = strlen(lfn);
	int i;

	for (i = 0; i < 11; ++i)
		sum = (uint8_t) ((((sum & 1) << 7) | (sum >> 1)) + (uint8_t) name11[i]);
	memset(units, 0xff, sizeof(units));
	for (k = 0; k <= len && k < 13; ++k)
		put_le16(units + 2 * k, k < len ? (uint8_t) lfn[k] : 0);
	memset(e, 0, 32);
	e[0] = 0x41;
	e[11] = 0x0f;
	e[13] = sum;
	memcpy(e + 1, units, 10);
	memcpy(e + 14, units + 10, 12);
	memcpy(e + 28, units + 22, 4);
	wr(v, off, e, 32);
}

static uint16_t mkdir_in(vff *v, uint16_t parent, const char *name11, stamp s, const char *lfn) {
	uint32_t where[2];
	uint16_t c = alloc(v, 0, 1);

	if (!c || free_slots(v, parent, lfn ? 2 : 1, where))
		return 0;
	if (lfn)
		put_lfn(v, where[0], name11, lfn);
	put_entry(v, where[lfn ? 1 : 0], name11, 0x10, c, 0, s);
	put_entry(v, at(v, c), ".          ", 0x10, c, 0, s);
	put_entry(v, at(v, c) + 32, "..         ", 0x10, parent, 0, s);
	return v->err ? 0 : c;
}

/* The folder name11 in dir: its cluster, or 0. */
static uint16_t cd(vff *v, uint16_t dir, const char *name11) {
	uint32_t off = find(v, dir, name11);

	return off ? entry_cluster(v, off) : 0;
}

static uint16_t subdir(vff *v, uint16_t parent, const char *name11, stamp s, const char *lfn) {
	uint32_t off = find(v, parent, name11);

	if (v->err)
		return 0;
	if (off)
		return entry_cluster(v, off);
	return mkdir_in(v, parent, name11, s, lfn);
}

#define MSG_MAX 8192u
#define CHAIN_MAX (0x40000u / CL)   /* clusters a file written whole may have */

/* A file's contents, up to MSG_MAX bytes. */
static int read_file(vff *v, uint32_t off, uint8_t *buf, uint32_t *size) {
	uint8_t e[32];
	uint32_t got = 0, len;
	uint16_t c;

	if (rd(v, off, e, 32))
		return v->err;
	len = e[28] | e[29] << 8 | e[30] << 16 | (uint32_t) e[31] << 24;
	if (len > MSG_MAX)
		return v->err = MBOARD_E_FORMAT;
	for (c = le16(e + 26); got < len && is_cluster(v, c); c = fat_get(v, c), got += CL)
		if (rd(v, at(v, c), buf + got, len - got < CL ? len - got : CL))
			return v->err;
	if (got < len)
		return v->err = MBOARD_E_FORMAT;
	*size = len;
	return 0;
}

/* Rewrite a file in place: its chain grows or shrinks to fit. With
 * entry_last, its directory entry is written only after the FAT: then a
 * failure part way leaves at most clusters no entry points to, never an
 * entry pointing at clusters the FAT calls free. */
static int write_file(vff *v, uint32_t off, const uint8_t *data, uint32_t len, stamp s,
					  int entry_last) {
	uint16_t chain[CHAIN_MAX], c, next;
	uint8_t e[32];
	uint32_t need = len ? (len + CL - 1) / CL : 1, n = 0, guard;

	if (need > sizeof(chain) / sizeof(chain[0]))
		return v->err = MBOARD_E_FULL;
	if (rd(v, off, e, 32))
		return v->err;
	/* The chain's first `need` clusters are kept, the rest freed: all of
	 * it, or what lies past is taken with nothing pointing to it. */
	for (c = le16(e + 26), guard = 0; is_cluster(v, c) && guard < v->nclusters; c = next, ++guard) {
		next = fat_get(v, c);
		if (n < need)
			chain[n++] = c;
		else
			fat_set(v, c, 0);
	}
	while (n < need) {
		c = alloc(v, n ? chain[n - 1] : 0, 0);
		if (!c)
			return v->err;
		chain[n++] = c;
	}
	/* The first cluster always: an entry's own may be no cluster at all. */
	put_le16(e + 26, chain[0]);
	fat_set(v, chain[need - 1], v->eoc);
	write_chain(v, chain, need, data, len);
	put_le16(e + 22, s.t);
	put_le16(e + 24, s.d);
	put_le32(e + 28, len);
	if (entry_last)
		vff_flush(v);
	return wr(v, off, e, 32);
}

/* ---- Dates --------------------------------------------------------------- */

typedef struct {
	int y, mo, d, h, mi, s;  /* month 1-12 */
} civil;

static civil civil_from_secs(uint64_t secs) {  /* since 2000-01-01 */
	int64_t z = (int64_t) (secs / 86400) + 10957 + 719468;  /* days since 0000-03-01 */
	int64_t era = z / 146097, doe = z - era * 146097;
	int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
	civil c;

	c.d = (int) (doy - (153 * mp + 2) / 5 + 1);
	c.mo = (int) (mp < 10 ? mp + 3 : mp - 9);
	c.y = (int) (yoe + era * 400 + (c.mo <= 2));
	c.h = (int) (secs % 86400 / 3600);
	c.mi = (int) (secs % 3600 / 60);
	c.s = (int) (secs % 60);
	return c;
}

static civil to_civil(uint64_t ticks) {
	return civil_from_secs(ticks / MBOARD_TICKS_PER_SEC);
}

static stamp fat_stamp(uint64_t ticks) {
	civil c = to_civil(ticks);
	stamp s;

	s.t = (uint16_t) (c.h << 11 | c.mi << 5 | c.s / 2);
	s.d = (uint16_t) ((c.y - 1980) << 9 | c.mo << 5 | c.d);
	return s;
}

/* "NN" or "NNNN", space-padded to an 8.3 name. */
static void name83(char *out, const char *base, const char *ext) {
	size_t i;

	memset(out, ' ', 11);
	for (i = 0; base[i] && i < 8; ++i)
		out[i] = base[i];
	for (i = 0; ext && ext[i] && i < 3; ++i)
		out[8 + i] = ext[i];
}

static void num83(char *out, int v, int digits) {
	char b[8];
	int i;

	for (i = digits - 1; i >= 0; --i, v /= 10)
		b[i] = (char) ('0' + v % 10);
	b[digits] = 0;
	name83(out, b, NULL);
}

/* ---- Today's Play History (cdb.vff) ---------------------------------------
 * docs/mboard/play-log.md has the format. */

#define CDB_SIZE 0x01400000u
#define TEXT_AT 0x548u
#define LIST_SIZE 0x668u
#define TAIL 0x18u
#define ENTRY 0x88u
#define MAX_TITLES 10    /* entries at list +8; then the others' time, and the
                            Wii Menu's sent-letter log (docs/mboard/play-log.md) */
#define OTHER 0x558u     /* in the list: u64 ticks of every title past the 10th */

static void record(uint8_t *r, const uint8_t *name84, const char *id, uint64_t start,
				   uint64_t end) {
	uint32_t sum = 0;
	int i;

	memset(r, 0, 128);
	memcpy(r + 4, name84, 84);
	put64(r + 0x58, start);
	put64(r + 0x60, end);
	memcpy(r + 0x68, id, 6);
	for (i = 1; i < 32; ++i)
		sum += get32(r + 4 * i);
	put32(r, sum);
}

typedef struct {
	uint8_t *p;
	uint32_t n, max;
} text;

static void put_unit(text *t, uint16_t u) {
	if (t->n + 2 <= t->max) {
		t->p[t->n++] = u >> 8;
		t->p[t->n++] = (uint8_t) u;
	}
}

static void put_ascii(text *t, const char *s) {
	while (*s)
		put_unit(t, (uint8_t) *s++);
}

/* Minutes as the Wii Menu shows a line (create_playlog_text): at least 1;
 * a title's at most 23:59, the others' line unbounded. */
static uint64_t minutes(uint64_t ticks, int title) {
	uint64_t m = ticks / MBOARD_TICKS_PER_SEC / 60;

	return !m ? 1 : title && m / 60 > 23 ? 1439 : m;
}

static void put_hhmm(text *t, uint64_t m) {
	char b[12];
	int i = 0;
	uint64_t h = m / 60;

	if (h >= 100)
		b[i++] = (char) ('0' + h / 100 % 10);
	b[i++] = (char) ('0' + h / 10 % 10);
	b[i++] = (char) ('0' + h % 10);
	b[i++] = ':';
	b[i++] = (char) ('0' + m % 60 / 10);
	b[i++] = (char) ('0' + m % 10);
	b[i] = 0;
	put_ascii(t, b);
}

/* Rebuild the message from its header and its whole list (English, as the
 * Wii Menu writes it; the Wii Menu regenerates the text in its own language
 * when it next adds a record). The list is kept as it is, with what only
 * the Wii Menu writes: the word at +4 and the sent-letter log. */
static uint32_t build(uint8_t *out, const uint8_t *header, const uint8_t *list, int count,
					  uint64_t now) {
	text t;
	uint64_t total = 0, newest = 0, other = get64(list + OTHER);
	uint32_t list_at, i;
	int k, line;

	memset(out, 0, MSG_MAX);
	memcpy(out, header, TEXT_AT);
	t.p = out + TEXT_AT;
	t.n = 0;
	t.max = MSG_MAX - TEXT_AT - LIST_SIZE - TAIL - 32;
	put_ascii(&t, "Today's Accomplishments");
	put_unit(&t, 0);
	put_ascii(&t, "Today's Play History\n\n");
	for (k = 0; k < count; ++k) {
		const uint8_t *r = list + 8 + k * ENTRY + 8;
		uint64_t b = get64(r + 0x58), l = get64(r + 0x60);

		if (k)
			put_ascii(&t, "\n\n");
		/* The name's two lines; the second only when it has text. */
		for (line = 0; line < 2; ++line) {
			const uint8_t *n = r + 4 + 2 * MBOARD_PLAY_LINE * line;
			if (line && !(n[0] | n[1]))
				break;
			if (line)
				put_ascii(&t, "\n");
			for (i = 0; i < MBOARD_PLAY_LINE && (n[2 * i] | n[2 * i + 1]); ++i)
				put_unit(&t, (uint16_t) (n[2 * i] << 8 | n[2 * i + 1]));
		}
		put_ascii(&t, "\n     ");
		put_hhmm(&t, minutes(l - b, 1));
		total += minutes(l - b, 1);
		if (l > newest)
			newest = l;
	}
	/* The titles past MAX_TITLES, as one line (the Wii Menu's message
	 * 0x89; its English text is not checked). */
	if (other) {
		put_ascii(&t, "\n\nOther\n     ");
		put_hhmm(&t, minutes(other, 0));
		total += minutes(other, 0);
	}
	put_ascii(&t, "\n\nTotal Play Time\n     ");
	put_hhmm(&t, total);
	put_unit(&t, 0);

	list_at = (TEXT_AT + t.n + 0x1f) & ~0x1fu;
	memcpy(out + list_at, list, LIST_SIZE);
	put32(out + 0x74, (uint32_t) count);
	put32(out + 0x7c, (uint32_t) (newest / MBOARD_TICKS_PER_SEC));
	put64(out + 0x410, now);
	put32(out + 0x52c, list_at - 0x400);
	put32(out + 0x540, crc32(out + 0x400, 0x140));
	return list_at + LIST_SIZE + TAIL;
}

static void new_header(uint8_t *h, const uint8_t *wiiid, uint32_t number) {
	memset(h, 0, TEXT_AT);
	memcpy(h, "CDBFILE\x02", 8);
	memcpy(h + 8, wiiid, 8);
	put_le32(h + 0x10, 12);  /* little-endian, unlike the rest */
	memcpy(h + 0x14, "playtimelog", 12);
	put32(h + 0x70, number);
	memcpy(h + 0x400, "RI_5", 4);
	put32(h + 0x40c, 2);
	put32(h + 0x518, 1);
	put32(h + 0x51c, 0x148);
	put32(h + 0x520, 0x178);
	put32(h + 0x528, 3);
	put32(h + 0x530, LIST_SIZE);
}

/* Entry k of the list: a little-endian 1 (the Wii Menu reads its first
 * byte as "in use"), a zero word, the record. */
static void put_title(uint8_t *lst, int k, const uint8_t *rec) {
	uint8_t *e = lst + 8 + k * ENTRY;

	put_le32(e, 1);
	put_le32(e + 4, 0);
	memcpy(e + 8, rec, 128);
}

static int is_dir_entry(const uint8_t *e) {
	return e[0] && e[0] != 0xe5 && e[0] != '.' && e[11] == 0x10;
}

/* The last playtimelog message under the day's folder, or 0. */
static uint32_t find_day(vff *v, const civil *c) {
	uint32_t off, found = 0;
	uint8_t e[32], head[0x20];
	char n11[11];
	uint16_t dir, hour, cur;
	int i, j, k;

	num83(n11, c->y, 4);
	dir = cd(v, 0, n11);
	num83(n11, c->mo - 1, 2);
	dir = dir ? cd(v, dir, n11) : 0;
	num83(n11, c->d, 2);
	if (!(dir = dir ? cd(v, dir, n11) : 0))
		return 0;
	for (i = 0; (off = dir_at(v, dir, i)) && !rd(v, off, e, 32) && e[0]; ++i) {
		if (!is_dir_entry(e))
			continue;
		hour = le16(e + 26);
		for (j = 0; (off = dir_at(v, hour, j)) && !rd(v, off, e, 32) && e[0]; ++j) {
			if (!is_dir_entry(e))
				continue;
			cur = cd(v, le16(e + 26), "HAEA_#1    ");
			cur = cur ? cd(v, cur, "LOG        ") : 0;
			for (k = 0; cur && (off = dir_at(v, cur, k)) && !rd(v, off, e, 32) && e[0]; ++k) {
				if (e[0] == 0xe5 || e[11] & 0x18 || !is_cluster(v, le16(e + 26)))
					continue;
				if (!rd(v, at(v, le16(e + 26)), head, sizeof(head)) &&
						!memcmp(head, "CDBFILE\x02", 8) && !memcmp(head + 0x14, "playtimelog", 12))
					found = off;
			}
		}
	}
	return found;
}

static int play_add(vff *v, const mboard_session *s, uint64_t now, const uint8_t *wiiid,
					uint8_t *msg, uint8_t *out) {
	uint8_t name84[84], lst[LIST_SIZE], rec[128];
	civil end = to_civil(s->end);
	stamp st = fat_stamp(now);
	uint32_t foff, size, list, len, conf, number, where;
	char n11[11], hex[9];
	uint16_t dir;
	int count, i, res;

	/* A clock past 2035 logs on 2035-12-31, as the Wii Menu's log() does. */
	if (end.y > 2035) {
		end.y = 2035;
		end.mo = 12;
		end.d = 31;
	}
	for (i = 0; i < MBOARD_PLAY_NAME; ++i)
		put16(name84 + 2 * i, s->name[i]);
	record(rec, name84, s->id, s->start, s->end);

	foff = find_day(v, &end);
	if (v->err)
		return v->err;
	if (foff) {
		if (read_file(v, foff, msg, &size))
			return v->err;
		count = (int) get32(msg + 0x74);
		list = get32(msg + 0x52c);
		/* The whole list inside the file, compared before any sum that
		 * could wrap; an older list size (0x558) is left alone. */
		if (count < 0 || count > MAX_TITLES || size < TEXT_AT || get32(msg + 0x530) != LIST_SIZE ||
				size - 0x400 < LIST_SIZE || list > size - 0x400 - LIST_SIZE ||
				memcmp(msg + 0x400 + list, "03_0", 4))
			return MBOARD_E_FORMAT;
		memcpy(lst, msg + 0x400 + list, LIST_SIZE);
		res = MBOARD_COMBINED;
		for (i = 0; i < count; ++i) {
			uint8_t *e = lst + 8 + i * ENTRY;
			if (!memcmp(e + 8 + 4, rec + 4, 84) && !memcmp(e + 8 + 0x68, rec + 0x68, 6)) {
				uint64_t b = get64(e + 8 + 0x58), l = get64(e + 8 + 0x60);
				char old_id[6];
				uint8_t old_name[84];

				/* record() clears its target first: copy what it reads. */
				memcpy(old_name, e + 8 + 4, 84);
				memcpy(old_id, e + 8 + 0x68, 6);
				record(e + 8, old_name, old_id, b, b + (l - b) + (s->end - s->start));
				break;
			}
		}
		/* A new title; past the 10th, its time goes to the others' line, as
		 * the Wii Menu adds it. */
		if (i == count && count < MAX_TITLES) {
			put_title(lst, count++, rec);
			res = MBOARD_OK;
		} else if (i == count) {
			put64(lst + OTHER, get64(lst + OTHER) + (s->end - s->start));
		}
		len = build(out, msg, lst, count, now);
		write_file(v, foff, out, len, st, 0);
		return v->err ? v->err : res;
	}

	/* A new message: the next number after cdb.conf's, folders from END. */
	conf = find(v, 0, "CDB~1   CON");
	if (!conf || read_file(v, conf, msg, &size) || size < 4)
		return v->err ? v->err : MBOARD_E_FORMAT;
	number = get32(msg) + 1;

	dir = 0;
	num83(n11, end.y, 4);
	dir = subdir(v, dir, n11, st, NULL);
	num83(n11, end.mo - 1, 2);
	if (dir)
		dir = subdir(v, dir, n11, st, NULL);
	num83(n11, end.d, 2);
	if (dir)
		dir = subdir(v, dir, n11, st, NULL);
	num83(n11, end.h, 2);
	if (dir)
		dir = subdir(v, dir, n11, st, NULL);
	num83(n11, end.mi, 2);
	if (dir)
		dir = subdir(v, dir, n11, st, NULL);
	if (dir)
		dir = subdir(v, dir, "HAEA_#1    ", st, NULL);
	if (dir)
		dir = subdir(v, dir, "LOG        ", st, "log");
	if (!dir)
		return v->err ? v->err : MBOARD_E_FULL;
	{
		static const char digits[] = "0123456789ABCDEF";
		uint32_t secs = (uint32_t) (s->end / MBOARD_TICKS_PER_SEC);
		for (i = 7; i >= 0; --i, secs >>= 4)
			hex[i] = digits[secs & 15];
		hex[8] = 0;
	}
	name83(n11, hex, "000");
	if (free_slots(v, dir, 1, &where))
		return v->err;
	put_entry(v, where, n11, 0x20, 0, 0, st);
	new_header(msg, wiiid, number);
	memset(lst, 0, LIST_SIZE);
	memcpy(lst, "03_0", 4);
	put_title(lst, 0, rec);
	len = build(out, msg, lst, 1, now);
	write_file(v, where, out, len, st, 0);
	put32(msg, number);
	write_file(v, conf, msg, 4, st, 0);
	return v->err ? v->err : MBOARD_CREATED;
}

int mboard_play_vff(const mboard_io *cdb, const mboard_session *s, uint64_t now,
					const uint8_t *wiiid) {
	uint8_t *msg, *out;
	vff v;
	int res;

	if (s->end < s->start || !wiiid)
		return MBOARD_E_ARG;
	if (vff_open(&v, cdb, CDB_SIZE)) {
		vff_close(&v);
		return v.err;
	}
	msg = malloc(MSG_MAX);
	out = malloc(MSG_MAX);
	if (!msg || !out)
		res = MBOARD_E_MEM;
	else
		res = play_add(&v, s, now, wiiid, msg, out);

	/* The FAT last: the message is rewritten in place first, so a failure
	 * part way can leave a half-written message, but never a FAT that
	 * points at unwritten clusters. */
	if (res >= 0)
		vff_flush(&v);
	if (v.err)
		res = v.err;
	free(msg);
	free(out);
	vff_close(&v);
	return res;
}

/* ---- The receive box: a game's message to its own Wii ---------------------
 * wc24recv.ctl: a 0x80-byte header, then 255 entries of 0x80 bytes; free
 * entries are chained through their app_id word. wc24recv.mbx: a 7 MiB
 * FAT16 VFF with the messages as /mb/rNNNNNNN.msg. */

/* The two mailboxes: wc24recv.* (a message to this Wii, and the SDK's
 * loop-back) and wc24send.* (what KD uploads to the mail server). */
typedef struct {
	uint32_t ctl_size, capacity, mbx_size;
	char letter;      /* the message files: /mb/r0000001.msg, /mb/s0000001.msg */
	uint32_t flag;    /* NWC24_MSGOBJ_TO_RECV or TO_SEND */
} box_kind;
#define BOX_ENTRY 0x80u
#define BOX_MAGIC 0x57635466u  /* 'WcTf' */
#define MSG_ID_MAX 1000000u
#define MSG_LIMIT 0x31c00u
#define STRING_WORK 1024u      /* NWC24i_STRING_WORK_SIZE */
#define B64_STEP 57            /* input bytes per 76-character line */

/* NWC24iMsgObj flags, as NWC24InitMsgObj(NWC24_MSGTYPE_WII_MENU) and
 * NWC24CommitMsg() leave them for a message delivered to the receive box. */
#define F_FOR_RECIPIENT 0x1u
#define F_PUBLIC 0x2u
#define F_FOR_APP 0x4u    /* with F_FOR_RECIPIENT, no F_FOR_MENU: an app message */
#define F_FOR_MENU 0x8u
#define F_TO_SEND 0x10u
#define F_TO_RECV 0x20u
#define F_INITIALIZED 0x100u
#define F_DELIVERING 0x200u
#define F_21 0x200000u
#define LED_DEFAULT 0x00040001u    /* NWC24SetMsgLedPattern(NWC24_LED_APP_DEFAULT) */
#define TXT_PLAIN 0x00010000u      /* an unused attachment's type */
#define ICON_NEW_NONE 0x80000000u

static const box_kind RECV_BOX = { MBOARD_RECV_CTL_SIZE, 255, 0x700000, 'r', F_TO_RECV };
static const box_kind SEND_BOX = { MBOARD_SEND_CTL_SIZE, 127, 0x200000, 's', F_TO_SEND };

typedef struct {
	uint8_t *p;
	uint32_t n, max;
	int over;
} buf;

static void put_bytes(buf *b, const void *data, uint32_t len) {
	if (b->n + len > b->max) {
		b->over = 1;
		return;
	}
	memcpy(b->p + b->n, data, len);
	b->n += len;
}

static void put_str(buf *b, const char *s) {
	put_bytes(b, s, (uint32_t) strlen(s));
}

static void put_hex(buf *b, uint32_t v, int digits) {
	static const char hex[] = "0123456789ABCDEF";
	char t[8];
	int i;

	for (i = digits - 1; i >= 0; --i, v >>= 4)
		t[i] = hex[v & 15];
	put_bytes(b, t, (uint32_t) digits);
}

static void put_dec(buf *b, uint32_t v, int width) {
	char t[12];
	int n = 0, i;

	do {
		t[n++] = (char) ('0' + v % 10);
		v /= 10;
	} while (v);
	while (n < width)
		t[n++] = '0';
	for (i = n - 1; i >= 0; --i)
		put_bytes(b, &t[i], 1);
}

static void put_base64(buf *b, const uint8_t *p, uint32_t n) {
	static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char q[4];

	for (; n; p += n >= 3 ? 3 : n, n -= n >= 3 ? 3 : n) {
		uint32_t v = (uint32_t) p[0] << 16 | (n > 1 ? p[1] << 8 : 0) | (n > 2 ? p[2] : 0);
		q[0] = tab[v >> 18];
		q[1] = tab[v >> 12 & 63];
		q[2] = n > 1 ? tab[v >> 6 & 63] : '=';
		q[3] = n > 2 ? tab[v & 63] : '=';
		put_bytes(b, q, 4);
	}
}

/* "w" + a Wii number's 16 digits + the account domain (the SDK's
 * SynthesizeAddrStr(): every Wii address takes this Wii's domain). */
static void put_addr(buf *b, const mboard_env *env, uint64_t id) {
	char t[17];
	int i;

	for (i = 15; i >= 0; --i, id /= 10)
		t[i] = (char) ('0' + id % 10);
	put_str(b, "w");
	put_bytes(b, t, 16);
	put_str(b, env->domain);
}

static uint32_t pack(uint32_t off, uint32_t size) {
	return (off & 0x000fffff) | (size << 20 & 0xfff00000);
}

static int compare_id(uint32_t a, uint32_t b) {  /* CompareMsgId(): ids wrap at 1000000 */
	if (a == b)
		return 0;
	if (a > 900000 && b < 100000)
		return -1;
	if (a < 100000 && b > 900000)
		return 1;
	return a > b ? 1 : -1;
}

#define F_MULTIPART 0x10000u       /* attachments follow the text */
#define F_DESIGNATED 0x1000000u    /* NWC24SetMsgDesignatedTime(): held until 0x2C */
#define T_JPEG 0x00020000u
#define T_MSGBOARD 0x00030001u
#define ATTACH_MAX 2

typedef struct {
	uint32_t from, to, ctype, txenc, start, body, body_len, body_raw;
	uint32_t att[ATTACH_MAX], att_len[ATTACH_MAX];
} offsets;

/* What one post writes: the text in UTF-16, the rest as given. */
typedef struct {
	const uint16_t *title, *body;
	int title_len, body_len;
	const uint8_t *face;
	int reply, delay_hours;
	int b64_text;                /* to another Wii: the text part in base64 */
	int exchange;                /* the daily Mii exchange: no text, alt name, LED or NoReply */
	uint32_t icon_new;           /* 0, or an app message for this title code */
	uint16_t reg_date;         /* the SDK's: (year - 2000) << 9 | month << 5 | day */
	int n_att;
	const uint8_t *att[ATTACH_MAX];
	uint32_t att_size[ATTACH_MAX], att_type[ATTACH_MAX];
} parts;

/* A header of base64 lines, 42 bytes to a line: the alt name, the face. */
static void put_b64_field(buf *b, const char *key, const uint8_t *p, uint32_t n) {
	uint32_t at;

	put_str(b, key);
	for (at = 0; at < n; at += 42) {
		put_str(b, " ");
		put_base64(b, p + at, n - at < 42 ? n - at : 42);
		put_str(b, "\r\n");
	}
}

static void put_boundary(buf *b, uint32_t minutes, uint32_t msg_id, int end) {
	put_str(b, "\r\n--Boundary-NWC24-");
	put_hex(b, minutes, 8);
	put_hex(b, msg_id, 5);
	put_str(b, end ? "--\r\n" : "\r\n");
}

/* "a0000007.jpg": the part's letter, the message id, its type's suffix. */
static void put_part_name(buf *b, int i, uint32_t msg_id, uint32_t type) {
	char letter = (char) ('a' + i);

	put_bytes(b, &letter, 1);
	put_dec(b, msg_id, 7);
	put_str(b, type == T_JPEG ? ".jpg" : ".wii");
}

/* An attachment's data, as WriteBase64Data() writes it: 57 bytes (76
 * characters) to a line, then the rest and an empty line, even when the
 * rest is nothing. */
static void put_b64_body(buf *b, const uint8_t *p, uint32_t n) {
	for (; n >= B64_STEP; p += B64_STEP, n -= B64_STEP) {
		put_base64(b, p, B64_STEP);
		put_str(b, "\r\n");
	}
	put_base64(b, p, n);
	put_str(b, "\r\n\r\n");
}

/* The message, byte for byte as NWC24CommitMsg() writes a game's
 * NWC24_MSGTYPE_WII_MENU message: an alt name, its text and an LED pattern
 * (Super Mario Galaxy's letters), and what else the game set: a face, the
 * board's Reply, filing date and delay, and attachments. To this Wii (the
 * receive box) the text is UTF-16 in 8 bits and there is no SMTP envelope;
 * to another Wii (the send box) the envelope comes first and the text is
 * base64. to: n_to recipients (the SDK takes up to 8; only the exchange
 * sends to more than one). */
static uint32_t compose(buf *b, offsets *o, const mboard_env *env, const uint64_t *to, int n_to,
						uint32_t msg_id, uint32_t minutes, const parts *p) {
	static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
										  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	civil c = civil_from_secs((uint64_t) (env->utc - 946684800));
	uint8_t alt[2 * (MBOARD_TITLE_MAX + 1)];
	int i;

	/* For the send box, the SMTP envelope KD hands the server (the SDK's
	 * WriteSMTP_MAILFROM, _RCPTTO: a line per recipient, _DATA); the
	 * offsets below count it. */
	if (to[0] != env->wii_number) {
		put_str(b, "MAIL FROM: ");
		put_addr(b, env, env->wii_number);
		put_str(b, "\r\n");
		for (i = 0; i < n_to; ++i) {
			put_str(b, "RCPT TO: ");
			put_addr(b, env, to[i]);
			put_str(b, "\r\n");
		}
		put_str(b, "DATA\r\n");
	}
	put_str(b, "Date: ");
	put_dec(b, (uint32_t) c.d, 2);
	put_str(b, " ");
	put_str(b, months[c.mo - 1]);
	put_str(b, " ");
	put_dec(b, (uint32_t) c.y, 1);
	put_str(b, " ");
	put_dec(b, (uint32_t) c.h, 2);
	put_str(b, ":");
	put_dec(b, (uint32_t) c.mi, 2);
	put_str(b, ":");
	put_dec(b, (uint32_t) c.s, 2);
	put_str(b, " -0000\r\n");

	put_str(b, "From: ");
	o->from = b->n;
	put_addr(b, env, env->wii_number);
	o->from = pack(o->from, b->n - o->from);
	/* WriteToField(): the addresses joined by ",\r\n " (a folded line). */
	put_str(b, "\r\nTo: ");
	o->to = b->n;
	for (i = 0; i < n_to; ++i) {
		if (i)
			put_str(b, ",\r\n ");
		put_addr(b, env, to[i]);
	}
	o->to = pack(o->to, b->n - o->to);
	put_str(b, "\r\n");

	put_str(b, "Message-Id: <");
	put_hex(b, msg_id, 5);
	put_hex(b, (uint32_t) (env->wii_number >> 32), 8);
	put_hex(b, (uint32_t) env->wii_number, 8);
	put_hex(b, minutes, 8);
	put_str(b, env->domain);
	put_str(b, ">\r\n");

	/* WriteXWiiAppIdField(): the digit is the type, (flags & 4 ? 1 : 0) |
	 * (flags & 8 ? 2 : 0): 2 a Wii Menu letter, 1 an app message. */
	put_str(b, p->icon_new ? "X-Wii-AppId: 1-" : "X-Wii-AppId: 2-");
	put_hex(b, env->app_id, 8);
	put_str(b, "-");
	put_hex(b, env->group_id, 4);
	put_str(b, "\r\n");
	/* The exchange has no LED pattern, alt name or board flags: the SDK
	 * writes those headers only when they are set. */
	if (!p->exchange) {
		put_str(b, "X-Wii-Cmd: ");
		put_hex(b, LED_DEFAULT, 8);
		put_str(b, "\r\n");
		/* The alt name with its terminating NUL, then the face. mboard_utf16
		 * kept the title and body within their limits. */
		for (i = 0; i < p->title_len; ++i)
			put16(alt + 2 * i, p->title[i]);
		put16(alt + 2 * i, 0);
		put_b64_field(b, "X-Wii-AltName:", alt, (uint32_t) (2 * (i + 1)));
	}
	if (p->face)
		put_b64_field(b, "X-WiiFace:", p->face, MBOARD_FACE_SIZE);
	/* NWC24CommitMsgInternal() writes it after the face, only when it is not
	 * 0 or 0x80000000 (the Wii Menu 4.3U at 0x814a6b60). */
	if (p->icon_new) {
		put_str(b, "X-Wii-IconNew: ");
		put_hex(b, p->icon_new, 8);
		put_str(b, "\r\n");
	}
	if (!p->reply && !p->exchange)
		put_str(b, "X-Wii-MB-NoReply: -\r\n");
	if (p->reg_date) {
		put_str(b, "X-Wii-MB-RegDate: ");
		put_hex(b, p->reg_date, 4);
		put_str(b, "\r\n");
	}
	if (p->delay_hours) {
		put_str(b, "X-Wii-MB-Delay: ");
		put_hex(b, (uint32_t) p->delay_hours, 2);
		put_str(b, "\r\n");
	}

	put_str(b, "MIME-Version: 1.0\r\n");
	if (p->n_att) {
		put_str(b, "Content-Type: multipart/mixed;\r\n boundary=\"Boundary-NWC24-");
		put_hex(b, minutes, 8);
		put_hex(b, msg_id, 5);
		put_str(b, "\"\r\n");
		o->start = b->n;
		put_boundary(b, minutes, msg_id, 0);
	}
	put_str(b, "Content-Type: text/plain; charset=");
	o->ctype = pack(b->n, 9);  /* "utf-16be" or "us-ascii", and the NUL */
	/* To another Wii the text goes base64, as the Wii Menu's own letters
	 * do: a mail server rewrites line ends, and in raw UTF-16 a line end is
	 * the bytes 00 0A (WiiLink's makes it 00 0D 0A, and every character
	 * after it lands a byte off). The loop-back never meets a server. The
	 * exchange has no text: NWC24InitMsgObj's us-ascii and 7bit, and
	 * nothing after them. */
	put_str(b, p->exchange ? "us-ascii" : "utf-16be");
	put_str(b, "\r\nContent-Transfer-Encoding: ");
	/* "7bit", "8bit" or "base64", and the NUL */
	o->txenc = pack(b->n, p->exchange ? 5 : p->b64_text ? 7 : 5);
	put_str(b, p->exchange ? "7bit\r\n\r\n" : p->b64_text ? "base64\r\n\r\n" : "8bit\r\n\r\n");
	if (!p->n_att)
		o->start = b->n;

	o->body = b->n;
	{
		uint8_t raw[2 * MBOARD_BODY_MAX];
		uint32_t n = 0;

		for (i = 0; i < p->body_len; ++i, n += 2)
			put16(raw + n, p->body[i]);
		if (p->b64_text)
			put_b64_body(b, raw, n);
		else
			put_bytes(b, raw, n);
		o->body_raw = n;
	}
	o->body_len = b->n - o->body;

	for (i = 0; i < p->n_att; ++i) {
		const char *type = p->att_type[i] == T_JPEG ? "image/jpeg" : "application/x-wii-msgboard";

		put_boundary(b, minutes, msg_id, 0);
		put_str(b, "Content-Type: ");
		put_str(b, type);
		put_str(b, ";\r\n name=");
		put_part_name(b, i, msg_id, p->att_type[i]);
		put_str(b, "\r\nContent-Transfer-Encoding: base64\r\n"
				   "Content-Disposition: attachment;\r\n filename=");
		put_part_name(b, i, msg_id, p->att_type[i]);
		put_str(b, "\r\n\r\n");
		o->att[i] = b->n;
		put_b64_body(b, p->att[i], p->att_size[i]);
		o->att_len[i] = b->n - o->att[i];
		if (i == p->n_att - 1)
			put_boundary(b, minutes, msg_id, 1);
	}
	return b->n;
}

/* A message's file names: "r0000001.msg" (the SDK's "@24:/mb/r%07d.msg")
 * and its 8.3 name. */
static void msg_names(char letter, uint32_t msg_id, char lfn[13], char n11[11]) {
	int i;

	lfn[0] = letter;
	for (i = 7; i >= 1; --i, msg_id /= 10)
		lfn[i] = (char) ('0' + msg_id % 10);
	memcpy(lfn + 8, ".msg", 5);
	memset(n11, ' ', 11);
	n11[0] = (char) (letter - 'a' + 'A');
	memcpy(n11 + 1, lfn + 1, 7);
	memcpy(n11 + 8, "MSG", 3);
}

/* A mailbox's message file, written as the VF library does: one long-name
 * entry ("r0000001.msg", or "s..." in the send box) and its 8.3 entry, in
 * /mb. */
static int box_file(vff *v, char letter, uint32_t msg_id, const uint8_t *data, uint32_t len,
					stamp st) {
	char lfn[13], n11[11];
	uint32_t where[2], off;
	uint16_t mb;

	mb = subdir(v, 0, "MB         ", st, "mb");
	if (!mb)
		return v->err ? v->err : MBOARD_E_FULL;
	msg_names(letter, msg_id, lfn, n11);

	/* A file left by a post that failed after writing it (its control
	 * entry never written) is reused. */
	off = find(v, mb, n11);
	if (v->err)
		return v->err;
	if (!off) {
		if (free_slots(v, mb, 2, where))
			return v->err;
		/* Data, then the FAT, then the long name and the entry: a failure
		 * part way leaves at most clusters nothing points to. */
		{
			uint16_t chain[CHAIN_MAX];
			uint32_t n, need = (len + CL - 1) / CL;

			if (!need || need > CHAIN_MAX)
				return v->err = MBOARD_E_ARG;
			for (n = 0; n < need; ++n)
				if (!(chain[n] = alloc(v, n ? chain[n - 1] : 0, 0)))
					return v->err;
			if (write_chain(v, chain, need, data, len) || vff_flush(v))
				return v->err;
			put_lfn(v, where[0], n11, lfn);
			put_entry(v, where[1], n11, 0x20, chain[0], len, st);
		}
		return v->err;
	}
	return write_file(v, off, data, len, st, 1);
}

static int leap(int y) {
	return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

/* The SDK's checks (NWC24SetMsg*), and the text in UTF-16. */
static int check_msg(const mboard_msg *m, parts *p, uint16_t *title, uint16_t *body) {
	static const uint8_t days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	uint32_t total = 0;
	int i;

	memset(p, 0, sizeof(*p));
	if (!m || !m->title || !m->body)
		return MBOARD_E_ARG;
	p->title = title;
	p->body = body;
	p->title_len = mboard_utf16(title, MBOARD_TITLE_MAX, m->title);
	p->body_len = mboard_utf16(body, MBOARD_BODY_MAX, m->body);
	if (!p->title_len || !p->body_len)
		return MBOARD_E_ARG;
	if (m->face && !creation_id(m->face + 0x18))
		return MBOARD_E_ARG;
	p->face = m->face;
	if (m->icon_new == ICON_NEW_NONE)
		return MBOARD_E_ARG;
	p->icon_new = m->icon_new;
	p->reply = m->reply != 0;
	if (m->delay_hours < 0 || m->delay_hours > MBOARD_DELAY_MAX)
		return MBOARD_E_ARG;
	p->delay_hours = m->delay_hours;
	if (m->file_year) {
		if (m->file_year < 2000 || m->file_year > 2035 || m->file_month < 1 ||
				m->file_month > 12 || m->file_day < 1 ||
				m->file_day > days[m->file_month - 1] + (m->file_month == 2 && leap(m->file_year)))
			return MBOARD_E_ARG;
		p->reg_date = (uint16_t) ((m->file_year - 2000) << 9 | m->file_month << 5 | m->file_day);
	}
	if (m->jpeg) {
		const uint8_t *j = m->jpeg;
		if (m->jpeg_size < 4 || j[0] != 0xff || j[1] != 0xd8 || j[2] != 0xff)
			return MBOARD_E_ARG;
		p->att[p->n_att] = j;
		p->att_size[p->n_att] = m->jpeg_size;
		p->att_type[p->n_att++] = T_JPEG;
	}
	if (m->board) {
		const uint8_t *a = m->board;
		if (m->board_size < 0x20 || get32(a) != 0x55aa382du)   /* a U8 archive */
			return MBOARD_E_ARG;
		if (m->board_size > MBOARD_BOARD_MAX)
			return MBOARD_E_TOO_BIG;
		p->att[p->n_att] = a;
		p->att_size[p->n_att] = m->board_size;
		p->att_type[p->n_att++] = T_MSGBOARD;
	}
	for (i = 0; i < p->n_att; ++i)
		total += p->att_size[i];
	if (total >= MBOARD_ATTACH_TOTAL)
		return MBOARD_E_TOO_BIG;
	return MBOARD_OK;
}

static int box_put(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env, const uint64_t *to,
				   int n_to, parts *p, const box_kind *k);

/* One message into a mailbox: to this Wii's own number, the receive box (as
 * the SDK's loop-back); to another's, the send box. */
static int box_commit(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env, uint64_t to,
					  const mboard_msg *m, const box_kind *k) {
	static uint16_t title[MBOARD_TITLE_MAX], body[MBOARD_BODY_MAX];
	uint8_t face[MBOARD_FACE_SIZE];
	parts p;
	int res;

	if ((res = check_msg(m, &p, title, body)) < 0)
		return res;
	/* RFLiSetOfficial2NWC24Msg(), as the Wii Menu sends a letter: the Mii
	 * goes as no one's favourite, and as "don't mingle" when this Wii's
	 * Miis do not mingle. */
	if (p.face && k == &SEND_BOX) {
		memcpy(face, p.face, MBOARD_FACE_SIZE);
		face[1] &= 0xfe;
		if (env->isolated)
			face[0x21] |= 4;
		p.face = face;
	}
	return box_put(ctl, mbx, env, &to, 1, &p, k);
}

/* The message in p, to n_to recipients (1-8), into a mailbox. */
static int box_put(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env, const uint64_t *to,
				   int n_to, parts *p, const box_kind *k) {
	uint32_t num, cap, next_id, free_at, next_free, free_space, msg_id, minutes, len, off, oldest;
	uint32_t room, flags;
	uint8_t *e, *msg;
	offsets o;
	buf b;
	vff v;
	int res, i;

	if (!env->wii_number || env->wii_number > 9999999999999999ull || !env->domain ||
			env->domain[0] != '@' || strlen(env->domain) > 63)
		return MBOARD_E_NO_ID;
	for (i = 0; i < n_to; ++i)
		if (!to[i] || to[i] > 9999999999999999ull)
			return MBOARD_E_ARG;
	p->b64_text = to[0] != env->wii_number && !p->exchange;

	/* The control file, as GetCachedMBCHeader() and AddMBCEntry() check it. */
	num = get32(ctl + 0x08);
	cap = get32(ctl + 0x0c);
	next_id = get32(ctl + 0x18);
	free_at = get32(ctl + 0x1c);
	free_space = get32(ctl + 0x24);
	if (get32(ctl) != BOX_MAGIC || get32(ctl + 4) != 4 || cap != k->capacity ||
			get32(ctl + 0x14) != k->ctl_size)
		return MBOARD_E_FORMAT;
	if (num >= cap || !free_at)
		return MBOARD_E_FULL;
	if (free_at < BOX_ENTRY || free_at >= k->ctl_size || (free_at - BOX_ENTRY) % BOX_ENTRY)
		return MBOARD_E_FORMAT;
	e = ctl + free_at;
	next_free = get32(e + 0x0c);
	if (get32(e) != 0 || (next_free && (next_free < BOX_ENTRY || next_free >= k->ctl_size ||
										(next_free - BOX_ENTRY) % BOX_ENTRY)))
		return MBOARD_E_FORMAT;
	msg_id = next_id >= 1 && next_id <= MSG_ID_MAX ? next_id : 1;
	for (off = BOX_ENTRY; off < k->ctl_size; off += BOX_ENTRY)
		if (get32(ctl + off) == msg_id)
			return MBOARD_E_FORMAT;  /* a message already has the next id */

	/* CheckMsgBoxSpace(): the encoded attachments and the text, under the
	 * box's largest message. */
	room = (uint32_t) (2 * p->body_len);
	if (p->b64_text)
		room = (room * 4 + 2) / 3 + room / B64_STEP * 2 + 4;
	for (i = 0; i < p->n_att; ++i)
		room += (p->att_size[i] * 4 + 2) / 3 + p->att_size[i] / B64_STEP * 2 + 4;
	if (room >= MSG_LIMIT)
		return MBOARD_E_TOO_BIG;

	minutes = (uint32_t) ((env->utc + 2208988800ll) / 60);
	b.max = room + 2048 + (uint32_t) n_to * 64 + (uint32_t) p->n_att * 512;   /* + the headers */
	msg = malloc(b.max + 32);                          /* + the padding */
	if (!msg)
		return MBOARD_E_MEM;
	b.p = msg;
	b.n = 0;
	b.over = 0;
	memset(&o, 0, sizeof(o));
	len = compose(&b, &o, env, to, n_to, msg_id, minutes, p);
	if (b.over) {
		free(msg);
		return MBOARD_E_TOO_BIG;
	}
	/* NWC24iMBoxCheck(): room for the message, the work area and 16 KiB.
	 * The SDK deletes the oldest messages to make room; this never does. */
	if (len >= MSG_LIMIT || free_space <= len + STRING_WORK + 0x4000) {
		free(msg);
		return len >= MSG_LIMIT ? MBOARD_E_TOO_BIG : MBOARD_E_FULL;
	}

	/* The file is zero-padded to 32 bytes, as the SDK's buffered VF writes
	 * leave it: the readers' streams read whole 32-byte blocks, and fail
	 * with NWC24_ERR_FILE_READ on a file that ends inside one. The control
	 * entry keeps the exact length. */
	memset(msg + len, 0, ((len + 31) & ~31u) - len);
	res = vff_open(&v, mbx, k->mbx_size);
	/* The VF library leaves the volume's last cluster unused: the free
	 * space it records is one cluster short of what the FAT shows free. */
	v.nclusters -= 1;
	if (!res)
		res = box_file(&v, k->letter, msg_id, msg, (len + 31) & ~31u, fat_stamp(env->local));
	if (!res && v.err)
		res = v.err;
	if (!res) {
		free_space = free_clusters(&v) * CL;

		/* CopyMsgObjToMBCFmt(), then AddMBCEntry()'s header update. */
		flags = F_FOR_RECIPIENT | (p->icon_new ? F_FOR_APP : F_FOR_MENU) | k->flag | F_INITIALIZED |
				F_DELIVERING | F_21;
		if (p->n_att)
			flags |= F_MULTIPART;
		if (p->delay_hours)
			flags |= F_DESIGNATED;
		memset(e, 0, BOX_ENTRY);
		put32(e + 0x00, msg_id);
		put32(e + 0x04, flags);
		put32(e + 0x08, len);
		put32(e + 0x0c, env->app_id);
		put32(e + 0x10, o.start);         /* the first boundary, or the text */
		if (!p->exchange)
			put32(e + 0x18, LED_DEFAULT);
		put64(e + 0x20, env->wii_number);  /* from */
		put32(e + 0x28, minutes);
		/* CorrectHeadersForMBDelay(): the time it may be shown, in minutes. */
		if (p->delay_hours)
			put32(e + 0x2c, minutes + (uint32_t) p->delay_hours * 60);
		e[0x30] = (uint8_t) n_to;           /* the recipients */
		e[0x31] = (uint8_t) p->n_att;
		put16(e + 0x32, env->group_id);
		put32(e + 0x34, o.from);
		put32(e + 0x38, o.to);
		put32(e + 0x40, o.ctype);
		put32(e + 0x44, o.txenc);
		put32(e + 0x48, o.body);
		put32(e + 0x4c, o.body_len);
		for (i = 0; i < ATTACH_MAX; ++i) {
			put32(e + 0x50 + 8 * i, i < p->n_att ? o.att[i] : 0);
			put32(e + 0x54 + 8 * i, i < p->n_att ? o.att_len[i] : 0);
			put32(e + 0x60 + 4 * i, i < p->n_att ? p->att_size[i] : 0);
			put32(e + 0x68 + 4 * i, i < p->n_att ? p->att_type[i] : TXT_PLAIN);
		}
		put32(e + 0x70, o.body_raw);        /* the text's size before encoding */
		/* The Wii Menu's "New" table reads this word (msgObj iconNew). */
		put32(e + 0x78, p->icon_new ? p->icon_new : ICON_NEW_NONE);

		/* DuplicationCheck() recomputes the oldest id. */
		oldest = 0;
		for (off = BOX_ENTRY; off < k->ctl_size; off += BOX_ENTRY) {
			uint32_t id = get32(ctl + off);
			if (id && (!oldest || compare_id(oldest, id) > 0))
				oldest = id;
		}
		put32(ctl + 0x08, num + 1);
		put32(ctl + 0x10, get32(ctl + 0x10) + len);
		put32(ctl + 0x18, msg_id + 1);
		put32(ctl + 0x1c, next_free);
		put32(ctl + 0x20, oldest);
		put32(ctl + 0x24, free_space);
	}
	vff_close(&v);
	free(msg);
	return res;
}

int mboard_post_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env,
					const mboard_msg *msg) {
	return box_commit(ctl, mbx, env, env->wii_number, msg, &RECV_BOX);
}

int mboard_send_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env, uint64_t to,
					const mboard_msg *msg) {
	/* To this Wii itself, the SDK would loop it back: use mboard_post_box. */
	if (to == env->wii_number || !mboard_wii_number_ok(to))
		return MBOARD_E_ARG;
	return box_commit(ctl, mbx, env, to, msg, &SEND_BOX);
}

/* ---- App messages: a channel's "New" ----------------------------------------
 * The Wii Menu 4.3U (ipl::nwc24::Manager::receive, every 60 s) collects the
 * icon_new word (+0x78) of every receive-box message of type app or
 * app-hidden that NWC24GetMsgObj() gives it, and a channel blinks "New"
 * while its title code is among them. It never deletes those messages: the
 * app takes them. */

#define F_NOT_READABLE 0xfe000000u    /* NWC24iIsMsgObjReadable(): none of these, */
#define LED_NOT_READABLE 0xfff80000u  /* and none of these in the LED word */
#define TAKE_READ 8192u               /* bytes of a message's text read at most */

/* An app or app-hidden message (NWC24GetMsgType() 1 or 3) for code, one the
 * Wii Menu can read. */
static int app_msg(const uint8_t *e, uint32_t code) {
	uint32_t f = get32(e + 4), id = get32(e);

	return id >= 1 && id <= MSG_ID_MAX && (f & (F_FOR_RECIPIENT | F_PUBLIC | F_FOR_MENU)) == F_FOR_RECIPIENT &&
		   (f & F_21) && !(f & F_NOT_READABLE) && !(get32(e + 0x18) & LED_NOT_READABLE) &&
		   get32(e + 0x78) == code;
}

/* len bytes at pos in the file whose 8.3 entry is at off. MBOARD_E_FORMAT
 * (v->err left alone) when they are not all there. */
static int file_at(vff *v, uint32_t off, uint32_t pos, uint8_t *out, uint32_t len) {
	uint8_t e[32];
	uint32_t size, k, n;
	uint16_t c;

	if (rd(v, off, e, 32))
		return v->err;
	size = e[28] | e[29] << 8 | e[30] << 16 | (uint32_t) e[31] << 24;
	if (pos > size || len > size - pos)
		return MBOARD_E_FORMAT;
	c = le16(e + 26);
	for (k = pos / CL; k && is_cluster(v, c); --k)
		c = fat_get(v, c);
	for (; len; c = fat_get(v, c)) {
		if (!is_cluster(v, c))
			return MBOARD_E_FORMAT;
		n = CL - pos % CL < len ? CL - pos % CL : len;
		if (rd(v, at(v, c) + pos % CL, out, n))
			return v->err;
		out += n;
		pos += n;
		len -= n;
	}
	return 0;
}

/* A header value the control entry points to (offset | length << 20, the
 * length with its NUL), lower case, cut at ';' or a space. */
static int field_at(vff *v, uint32_t off, uint32_t packed, char out[16]) {
	uint32_t len = packed >> 20, i;

	len = len > 15 ? 15 : len;
	memset(out, 0, 16);
	if (file_at(v, off, packed & 0xfffff, (uint8_t *) out, len))
		return -1;
	for (i = 0; i < len; ++i) {
		if (out[i] == ';' || out[i] == ' ' || out[i] == '\r')
			out[i] = 0;
		else if (out[i] >= 'A' && out[i] <= 'Z')
			out[i] = (char) (out[i] - 'A' + 'a');
	}
	return 0;
}

/* Base64 in place, skipping line ends; returns the bytes. */
static uint32_t unbase64(uint8_t *p, uint32_t n) {
	uint32_t i, o = 0, acc = 0;
	int bits = 0, c, v;

	for (i = 0; i < n; ++i) {
		c = p[i];
		if (c >= 'A' && c <= 'Z')
			v = c - 'A';
		else if (c >= 'a' && c <= 'z')
			v = c - 'a' + 26;
		else if (c >= '0' && c <= '9')
			v = c - '0' + 52;
		else if (c == '+' || c == '/')
			v = c == '+' ? 62 : 63;
		else if (c == '=')
			break;
		else
			continue;
		acc = acc << 6 | (uint32_t) v;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			p[o++] = (uint8_t) (acc >> bits);
		}
	}
	return o;
}

/* UTF-16 to UTF-8 into out (MBOARD_TEXT_MAX bytes and a NUL), up to a NUL;
 * "\r\n" becomes "\n", half a surrogate pair U+FFFD. */
static void put_utf8(char *out, const uint16_t *u, uint32_t n) {
	uint32_t i, o = 0, c, need;

	for (i = 0; i < n && u[i]; ++i) {
		c = u[i];
		if (c == '\r' && i + 1 < n && u[i + 1] == '\n')
			continue;
		if ((c & 0xfc00) == 0xd800 && i + 1 < n && (u[i + 1] & 0xfc00) == 0xdc00)
			c = 0x10000 + ((c & 0x3ff) << 10 | (u[++i] & 0x3ff));
		else if ((c & 0xf800) == 0xd800)
			c = 0xfffd;
		need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
		if (o + need > MBOARD_TEXT_MAX)
			break;
		if (need == 1) {
			out[o++] = (char) c;
			continue;
		}
		out[o++] = (char) (need == 2 ? 0xc0 | c >> 6 : need == 3 ? 0xe0 | c >> 12 : 0xf0 | c >> 18);
		if (need == 4)
			out[o++] = (char) (0x80 | (c >> 12 & 63));
		if (need >= 3)
			out[o++] = (char) (0x80 | (c >> 6 & 63));
		out[o++] = (char) (0x80 | (c & 63));
	}
	out[o] = 0;
}

/* A message's text as UTF-8, as NWC24ReadMsgText() finds it: the control
 * entry's charset (+0x40), transfer encoding (+0x44) and text (+0x48,
 * +0x4c) in its file at off. utf-16be (a post's, a letter's), utf-8, or
 * one byte a character (us-ascii; other bytes U+FFFD); 7bit, 8bit or
 * base64. "" when it cannot be read. work: TAKE_WORK bytes. */
#define TAKE_WORK (TAKE_READ + 2 + 2 * TAKE_READ)
static void take_text(vff *v, uint32_t off, const uint8_t *e, char *out, uint8_t *work) {
	uint8_t *raw = work;
	uint16_t *units = (uint16_t *) (work + TAKE_READ + 2);   /* past raw's NUL, aligned */
	uint32_t len = get32(e + 0x4c), n, i;
	char charset[16], te[16];

	out[0] = 0;
	if (!off || !work || field_at(v, off, get32(e + 0x40), charset) || field_at(v, off, get32(e + 0x44), te))
		return;
	len = len < TAKE_READ ? len : TAKE_READ;
	if (file_at(v, off, get32(e + 0x48), raw, len))
		return;
	if (!strcmp(te, "base64"))
		len = unbase64(raw, len);
	if (!strcmp(charset, "utf-16be")) {
		for (n = 0; 2 * n + 1 < len; ++n)
			units[n] = (uint16_t) (raw[2 * n] << 8 | raw[2 * n + 1]);
	} else if (!strcmp(charset, "utf-8")) {
		raw[len] = 0;
		n = (uint32_t) mboard_utf16(units, TAKE_READ, (const char *) raw);
	} else {
		for (n = 0, i = 0; i < len; ++i)
			units[n++] = raw[i] < 0x80 ? raw[i] : 0xfffd;
	}
	put_utf8(out, units, n);
}

/* Deletes the file whose 8.3 entry is at off in /mb (mb): its long-name
 * entries and the entry marked deleted (0xe5), as the VF library leaves
 * them, then its chain freed. A failure part way leaves at most clusters
 * nothing points to. */
static int unlink_msg(vff *v, uint16_t mb, uint32_t off) {
	static const uint8_t deleted = 0xe5;
	uint32_t lfn[20], at_, guard;
	uint8_t e[32];
	uint16_t c, next;
	int i, n = 0;

	for (i = 0; (at_ = dir_at(v, mb, i)) && at_ != off && !rd(v, at_, e, 32) && e[0]; ++i) {
		if (e[0] != 0xe5 && e[11] == 0x0f && n < 20)
			lfn[n++] = at_;
		else
			n = 0;
	}
	if (at_ != off || rd(v, off, e, 32))
		return v->err ? v->err : (v->err = MBOARD_E_FORMAT);
	c = le16(e + 26);
	for (i = 0; i < n; ++i)
		wr(v, lfn[i], &deleted, 1);
	wr(v, off, &deleted, 1);
	for (guard = 0; is_cluster(v, c) && guard < v->nclusters && !v->err; ++guard) {
		next = fat_get(v, c);
		fat_set(v, c, 0);
		c = next;
	}
	return vff_flush(v);
}

int mboard_take_box(uint8_t *ctl, const mboard_io *mbx, uint32_t code, mboard_app_msg *out, int max) {
	const box_kind *k = &RECV_BOX;
	uint32_t free_at = get32(ctl + 0x1c), off, best, oldest, id, len, fo;
	char lfn[13], n11[11];
	uint16_t mb;
	uint8_t *e, *work = NULL;
	int taken = 0, res;
	vff v;

	if (!code || code == ICON_NEW_NONE)
		return MBOARD_E_ARG;
	if (!out)
		max = 0;
	if (get32(ctl) != BOX_MAGIC || get32(ctl + 4) != 4 || get32(ctl + 0x0c) != k->capacity ||
			get32(ctl + 0x14) != k->ctl_size || get32(ctl + 0x08) > k->capacity ||
			(free_at && (free_at < BOX_ENTRY || free_at >= k->ctl_size || (free_at - BOX_ENTRY) % BOX_ENTRY)))
		return MBOARD_E_FORMAT;
	for (off = BOX_ENTRY; off < k->ctl_size && !app_msg(ctl + off, code); off += BOX_ENTRY)
		;
	if (off >= k->ctl_size)
		return 0;   /* nothing to take: the mailbox is not even opened */
	if (max > 0 && !(work = malloc(TAKE_WORK)))
		return MBOARD_E_MEM;
	res = vff_open(&v, mbx, k->mbx_size);
	mb = res ? 0 : cd(&v, 0, "MB         ");
	while (!res && !v.err) {
		/* The oldest left, as the SDK lists them. */
		for (best = 0, off = BOX_ENTRY; off < k->ctl_size; off += BOX_ENTRY)
			if (app_msg(ctl + off, code) && (!best || compare_id(get32(ctl + best), get32(ctl + off)) > 0))
				best = off;
		if (!best)
			break;
		e = ctl + best;
		id = get32(e);
		msg_names(k->letter, id, lfn, n11);
		/* A message whose file is gone is taken all the same: a failure
		 * between deleting the file and writing the control file back must
		 * not leave a "New" no one can clear. */
		fo = mb ? find(&v, mb, n11) : 0;
		if (taken < max) {
			out[taken].id = id;
			out[taken].from = get64(e + 0x20);
			out[taken].utc = (int64_t) get32(e + 0x28) * 60 - 2208988800ll;
			take_text(&v, fo, e, out[taken].text, work);
		}
		if (v.err || (fo && unlink_msg(&v, mb, fo)))
			break;
		/* ClearMBCEntry(): the entry zeroed and put first on the free list. */
		len = get32(e + 0x08);
		put32(ctl + 0x08, get32(ctl + 0x08) - 1);
		put32(ctl + 0x10, get32(ctl + 0x10) > len ? get32(ctl + 0x10) - len : 0);
		memset(e, 0, BOX_ENTRY);
		put32(e + 0x0c, get32(ctl + 0x1c));
		put32(ctl + 0x1c, best);
		++taken;
	}
	if (taken) {
		/* DeleteMsg(): the oldest id of those left, and the free space as
		 * the VF library counts it when it unmounts (its last cluster
		 * unused, as box_put counts it). */
		for (oldest = 0, off = BOX_ENTRY; off < k->ctl_size; off += BOX_ENTRY)
			if ((id = get32(ctl + off)) && (!oldest || compare_id(oldest, id) > 0))
				oldest = id;
		put32(ctl + 0x20, oldest);
		v.nclusters -= 1;
		put32(ctl + 0x24, free_clusters(&v) * CL);
	}
	vff_close(&v);
	free(work);
	return taken ? taken : res ? res : v.err;
}

/* ---- The address book ------------------------------------------------------ */

#define FL_HEAD 0x360u
#define FL_ENTRY 0x140u
#define FL_MAGIC 0x5763466cu  /* 'WcFl' */

static int fl_ok(const uint8_t *fl) {
	return get32(fl) == FL_MAGIC && get32(fl + 4) == 2 && get32(fl + 8) == MBOARD_FRIENDS;
}

static int fl_bit(const uint8_t *fl, int slot) {
	return get32(fl + 0x10 + 4 * (slot >> 5)) >> (slot & 31) & 1;
}

static void fl_set_bit(uint8_t *fl, int slot, int on) {
	uint32_t w = get32(fl + 0x10 + 4 * (slot >> 5));

	w = (w & ~(1u << (slot & 31))) | (uint32_t) on << (slot & 31);
	put32(fl + 0x10 + 4 * (slot >> 5), w);
}

int mboard_book_parse(const uint8_t *fl, mboard_friend *out, int max) {
	int slot, n = 0, i;

	if (!fl_ok(fl))
		return MBOARD_E_FORMAT;
	for (slot = 0; slot < MBOARD_FRIENDS && (!out || n < max); ++slot) {
		const uint8_t *e = fl + FL_HEAD + FL_ENTRY * slot;
		mboard_friend *f;

		if (!get64(fl + 0x40 + 8 * slot))
			continue;
		if (!out) {   /* only counting */
			++n;
			continue;
		}
		f = &out[n];
		memset(f, 0, sizeof(*f));
		f->slot = slot;
		f->type = (int) get32(e);
		/* KD's bit says confirmed; the entry's own status is not updated. */
		f->confirmed = fl_bit(fl, slot);
		for (i = 0; i < MBOARD_NICK_MAX; ++i)
			f->nick[i] = (uint16_t) (e[8 + 2 * i] << 8 | e[9 + 2 * i]);
		memcpy(f->mii_id, e + 0x20, 8);
		if (f->type == 1)
			f->wii_number = get64(e + 0x40);
		else
			memcpy(f->email, e + 0x40, sizeof(f->email) - 1);
		++n;
	}
	return n;
}

/* NWC24CheckUserId() (the Wii Menu 4.3U at 0x814adfac): undo the number's
 * scrambling (getUnScrambleId), and what is left is a multiple of the
 * polynomial 0x635. Its other rule, about a development console's own
 * number, does not apply to a retail Wii. */
int mboard_wii_number_ok(uint64_t number) {
	static const uint8_t inv[16] = { 13, 5, 9, 7, 0, 15, 10, 2, 12, 3, 14, 1, 8, 6, 11, 4 };
	static const uint8_t moved[6] = { 1, 5, 0, 4, 2, 3 };  /* where byte i went */
	const uint64_t m53 = (1ull << 53) - 1;
	uint64_t x, y;
	int i;

	if (!number || number > 9999999999999999ull)
		return 0;
	x = (number ^ 0x5e5e5e5e5e5eull) & m53;
	x = x >> 1 | (x & 1) << 52;                      /* a rotate left by 1, undone */
	y = x & ~0xffffffffffffull;
	for (i = 0; i < 6; ++i) {                        /* bytes moved, nibbles swapped */
		uint8_t b = (uint8_t) (x >> 8 * moved[i]);
		y |= (uint64_t) (inv[b >> 4] << 4 | inv[b & 15]) << 8 * i;
	}
	x = ((y << 10 | y >> 43) & m53) ^ 0xb3b3b3b3b3b3ull;  /* a rotate right by 10 */
	for (i = 0; i <= 42; ++i)
		if (x >> (52 - i) & 1)
			x ^= 0x635ull << (42 - i);
	return !x;
}

static int nick_ok(const uint16_t *nick, int len) {
	return nick && len >= 1 && len <= MBOARD_NICK_MAX;
}

static void put_nick(uint8_t *e, const uint16_t *nick, int len) {
	int i;

	memset(e + 8, 0, 24);
	for (i = 0; i < len; ++i)
		put16(e + 8 + 2 * i, nick[i]);
}

int mboard_book_add(uint8_t *fl, uint64_t number, const uint16_t *nick, int nick_len,
					   const uint8_t *mii_id) {
	int slot;
	uint8_t *e;

	if (!fl_ok(fl))
		return MBOARD_E_FORMAT;
	if (!mboard_wii_number_ok(number) || !nick_ok(nick, nick_len) ||
			(mii_id && !creation_id(mii_id)))
		return MBOARD_E_ARG;
	for (slot = 0; slot < MBOARD_FRIENDS; ++slot)
		if (get64(fl + 0x40 + 8 * slot) == number)
			return MBOARD_E_ARG;          /* already in the book */
	for (slot = 0; slot < MBOARD_FRIENDS && get64(fl + 0x40 + 8 * slot); ++slot)
		;
	if (slot == MBOARD_FRIENDS)
		return MBOARD_E_FULL;
	/* NWC24WriteFriendInfo(): a Wii, pending, the address; then the header's
	 * slot, count, its bit cleared and the changed flag set. */
	e = fl + FL_HEAD + FL_ENTRY * slot;
	memset(e, 0, FL_ENTRY);
	put32(e, 1);
	put32(e + 4, 1);
	put_nick(e, nick, nick_len);
	if (mii_id)
		memcpy(e + 0x20, mii_id, 8);
	put64(e + 0x40, number);
	put64(fl + 0x40 + 8 * slot, number);
	put32(fl + 0x0c, get32(fl + 0x0c) + 1);
	fl_set_bit(fl, slot, 0);
	put32(fl + 0x3c, get32(fl + 0x3c) | 1);
	return slot;
}

int mboard_book_set(uint8_t *fl, int slot, const uint16_t *nick, int nick_len,
					   const uint8_t *mii_id) {
	uint8_t *e;

	if (!fl_ok(fl))
		return MBOARD_E_FORMAT;
	if (slot < 0 || slot >= MBOARD_FRIENDS || !get64(fl + 0x40 + 8 * slot) ||
			(nick && !nick_ok(nick, nick_len)) || (mii_id && !creation_id(mii_id)))
		return MBOARD_E_ARG;
	/* NWC24UpdateFriendInfo() changes only these two. */
	e = fl + FL_HEAD + FL_ENTRY * slot;
	if (nick)
		put_nick(e, nick, nick_len);
	if (mii_id)
		memcpy(e + 0x20, mii_id, 8);
	return slot;
}

int mboard_book_remove(uint8_t *fl, int slot) {
	if (!fl_ok(fl))
		return MBOARD_E_FORMAT;
	if (slot < 0 || slot >= MBOARD_FRIENDS || !get64(fl + 0x40 + 8 * slot))
		return MBOARD_E_ARG;
	/* NWC24DeleteFriendInfo(). */
	memset(fl + FL_HEAD + FL_ENTRY * slot, 0, FL_ENTRY);
	put64(fl + 0x40 + 8 * slot, 0);
	put32(fl + 0x0c, get32(fl + 0x0c) - 1);
	fl_set_bit(fl, slot, 0);
	return MBOARD_OK;
}

/* ---- The daily Mii exchange -------------------------------------------------
 * makeNWC24MsgforExchange_ (the Wii Menu 4.3U at 0x814e9630). */

int mboard_exchange_to(const uint8_t *fl, uint32_t *seed, uint64_t to[MBOARD_EXCHANGE_TO]) {
	uint64_t all[MBOARD_FRIENDS], t;
	int slot, n = 0, k, j;

	if (!seed)
		return MBOARD_E_ARG;
	if (!fl_ok(fl))
		return MBOARD_E_FORMAT;
	/* NWC24ReadFriendInfo(): a Wii (type 1) whose status is confirmed (2),
	 * which KD's header bit also makes it. */
	for (slot = 0; slot < MBOARD_FRIENDS; ++slot) {
		const uint8_t *e = fl + FL_HEAD + FL_ENTRY * slot;

		if (get64(fl + 0x40 + 8 * slot) && get32(e) == 1 && (get32(e + 4) == 2 || fl_bit(fl, slot)))
			all[n++] = get64(e + 0x40);
	}
	/* More than 8: the Menu's shuffle on the same random chain as the Mii's
	 * pick, then the first 8. */
	if (n > MBOARD_EXCHANGE_TO) {
		for (k = 0; k < n; ++k) {
			*seed = (*seed + 0x02ED47B1u) * 0x032ED8B7u;
			j = (int) (*seed % (uint32_t) n);
			t = all[k];
			all[k] = all[j];
			all[j] = t;
		}
		n = MBOARD_EXCHANGE_TO;
	}
	memcpy(to, all, (size_t) n * sizeof(*to));
	return n;
}

int mboard_exchange_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env,
						const uint8_t *fl, const uint8_t face[MBOARD_FACE_SIZE], uint32_t *seed) {
	uint64_t to[MBOARD_EXCHANGE_TO];
	uint8_t f[MBOARD_FACE_SIZE];
	mboard_env e;
	parts p;
	int n;

	if (!face || !creation_id(face + 0x18))
		return MBOARD_E_ARG;
	if (env->isolated)
		return MBOARD_E_ISOLATED;   /* RFLiGetIsolation(): nothing is sent */
	if ((n = mboard_exchange_to(fl, seed, to)) < 0)
		return n;
	if (!n)
		return MBOARD_E_NO_FRIENDS;
	/* Sent as no one's favourite, and free to mingle. */
	memcpy(f, face, MBOARD_FACE_SIZE);
	f[1] &= 0xfe;
	f[0x21] &= ~4;
	memset(&p, 0, sizeof(p));
	p.face = f;
	p.exchange = 1;
	/* commitHiddenDB(): the Wii Menu's own application ID and group. */
	e = *env;
	e.app_id = MBOARD_EXCHANGE_APP_ID;
	e.group_id = 1;
	return box_put(ctl, mbx, &e, to, n, &p, &SEND_BOX);
}

/* ---- Text ------------------------------------------------------------------ */

/* At most max of the n units at s, never ending on half a surrogate pair. */
static int fit(const uint16_t *s, int n, int max) {
	if (n <= max)
		return n;
	return (s[max - 1] & 0xfc00) == 0xd800 ? max - 1 : max;
}

int mboard_play_name(uint16_t name[MBOARD_PLAY_NAME], const char *utf8) {
	uint16_t t[2 * MBOARD_PLAY_NAME + 2];
	int n = mboard_utf16(t, (int) (sizeof(t) / sizeof(t[0])), utf8), nl, one, two, rest;

	memset(name, 0, MBOARD_PLAY_NAME * sizeof(*name));
	for (nl = 0; nl < n && t[nl] != '\n'; ++nl)
		;
	one = fit(t, nl, MBOARD_PLAY_LINE);
	rest = nl < n ? nl + 1 : one;   /* after the '\n', or on from where line 1 stops */
	two = fit(t + rest, n - rest, MBOARD_PLAY_LINE);
	memcpy(name, t, (size_t) one * 2);
	memcpy(name + MBOARD_PLAY_LINE, t + rest, (size_t) two * 2);
	return one + two;
}

/* UTF-8 to UTF-16, at most max units; a bad sequence becomes U+FFFD, and a
 * pair that does not fit ends the text. */
int mboard_utf16(uint16_t *out, int max, const char *in) {
	const uint8_t *p = (const uint8_t *) in;
	int n = 0;

	while (*p && n < max) {
		uint32_t c = *p++, need = 0, min = 0;

		if (c >= 0xf0 && c < 0xf5) {
			c &= 7;
			need = 3;
			min = 0x10000;
		} else if (c >= 0xe0 && c < 0xf0) {
			c &= 15;
			need = 2;
			min = 0x800;
		} else if (c >= 0xc2 && c < 0xe0) {
			c &= 31;
			need = 1;
			min = 0x80;
		} else if (c >= 0x80) {
			c = 0xfffd;
		}
		for (; need && (*p & 0xc0) == 0x80; --need)
			c = c << 6 | (*p++ & 63);
		if (need || c < min || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
			c = 0xfffd;
		if (c >= 0x10000) {
			if (n + 2 > max)
				break;
			c -= 0x10000;
			out[n++] = (uint16_t) (0xd800 | c >> 10);
			out[n++] = (uint16_t) (0xdc00 | (c & 0x3ff));
		} else {
			out[n++] = (uint16_t) c;
		}
	}
	return n;
}

const char *mboard_strerror(int result) {
	switch (result) {
	case MBOARD_OK: return "done";
	case MBOARD_COMBINED: return "added to the title's line";
	case MBOARD_CREATED: return "today's first line";
	case MBOARD_QUEUED: return "queued; WiiConnect24 sends it on its next round";
	case MBOARD_E_IO: return "NAND error";
	case MBOARD_E_FORMAT: return "unexpected file format, nothing written";
	case MBOARD_E_FULL: return "full";
	case MBOARD_E_MEM: return "out of memory";
	case MBOARD_E_ARG: return "bad argument";
	case MBOARD_E_BUSY: return "WiiConnect24 busy, try again";
	case MBOARD_E_NO_ID: return "no Wii number";
	case MBOARD_E_DENIED: return "permission denied";
	case MBOARD_E_TOO_BIG: return "photo, board data or message too big";
	case MBOARD_E_NO_MII: return "no Mii in that slot";
	case MBOARD_E_NO_AHBPROT: return "needs AHBPROT (<ahb_access/> in meta.xml)";
	case MBOARD_E_ISOLATED: return "this Wii's Miis do not mingle";
	case MBOARD_E_NO_FRIENDS: return "no confirmed Wii in the Address Book";
	default: return "unknown error";
	}
}

#ifndef MBOARD_NO_OGC

/* ---- On the Wii ------------------------------------------------------------ */

#include <malloc.h>
#include <stdio.h>

#include <gccore.h>
#include <network.h>
#include <ogc/conf.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>

static char cfg_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/nwc24msg.cfg";
static char cbk_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/nwc24msg.cbk";
static char ctl_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/mbox/wc24recv.ctl";
static char mbx_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/mbox/wc24recv.mbx";
static char send_ctl_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/mbox/wc24send.ctl";
static char send_mbx_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/mbox/wc24send.mbx";
static char fl_path[] ATTRIBUTE_ALIGN(32) = "/shared2/wc24/nwc24fl.bin";
static char kd_path[] ATTRIBUTE_ALIGN(32) = "/dev/net/kd/request";
static char kd_time_path[] ATTRIBUTE_ALIGN(32) = "/dev/net/kd/time";
static char cdb_path[] ATTRIBUTE_ALIGN(32) = "/title/00000001/00000002/data/cdb.vff";
static char wiiid_path[] ATTRIBUTE_ALIGN(32) = "/title/00000001/00000002/data/nocopy/cdbwiiid.dat";

#define KD_TRY_SUSPEND 2
#define KD_RESUME 3
#define KD_SEND_MAIL_NOW 0x0b
#define KD_GET_TIME_DIFF 24

static int nand_error(s32 r) {
	return r == -102 || r == -1 ? MBOARD_E_DENIED : r == -106 ? MBOARD_E_FORMAT : MBOARD_E_IO;
}

#define BOUNCE (8 * 1024)
static u8 bounce[BOUNCE] ATTRIBUTE_ALIGN(32);

/* One seek, then BOUNCE-sized transfers: each read or write moves the
 * file's position on. */
static int ios_read(void *ctx, uint32_t off, void *out, uint32_t len) {
	s32 fd = (s32) ctx;
	u8 *p = out;

	if (IOS_Seek(fd, off, SEEK_SET) != (s32) off)
		return -1;
	while (len) {
		u32 n = len < BOUNCE ? len : BOUNCE;
		if (IOS_Read(fd, bounce, n) != (s32) n)
			return -1;
		memcpy(p, bounce, n);
		p += n;
		len -= n;
	}
	return 0;
}

static int ios_write(void *ctx, uint32_t off, const void *in, uint32_t len) {
	s32 fd = (s32) ctx;
	const u8 *p = in;

	if (IOS_Seek(fd, off, SEEK_SET) != (s32) off)
		return -1;
	while (len) {
		u32 n = len < BOUNCE ? len : BOUNCE;
		memcpy(bounce, p, n);
		if (IOS_Write(fd, bounce, n) != (s32) n)
			return -1;
		p += n;
		len -= n;
	}
	return 0;
}

/* nwc24msg.cfg (or its backup), as the SDK's CheckConfig() accepts it. */
static int read_config(u64 *id, char *domain) {
	static u8 cfg[0x400] ATTRIBUTE_ALIGN(32);
	char *paths[2] = { cfg_path, cbk_path };
	int i, k;

	for (i = 0; i < 2; ++i) {
		s32 fd = IOS_Open(paths[i], IPC_OPEN_READ), n;
		u32 sum = 0;

		if (fd < 0)
			continue;
		n = IOS_Read(fd, cfg, sizeof(cfg));
		IOS_Close(fd);
		if (n != (s32) sizeof(cfg))
			continue;
		for (k = 0; k < 0x3fc; k += 4)
			sum += get32(cfg + k);
		if (get32(cfg) != 0x57634366 || get32(cfg + 4) != 8 || get32(cfg + 0x3fc) != sum ||
				get32(cfg + 0x10) >= 32)
			continue;
		*id = get64(cfg + 8);
		memcpy(domain, cfg + 0x18, 63);
		domain[63] = 0;
		return *id && domain[0] == '@' ? 0 : MBOARD_E_NO_ID;
	}
	return MBOARD_E_NO_ID;
}

/* The whole Address Book, into a new buffer (*fl, the caller frees it). */
static int read_fl(u8 **fl) {
	s32 fd, n;

	if (!(*fl = memalign(32, MBOARD_FRIENDS_SIZE)))
		return MBOARD_E_MEM;
	fd = IOS_Open(fl_path, IPC_OPEN_READ);
	if (fd < 0)
		return nand_error(fd);
	n = IOS_Read(fd, *fl, MBOARD_FRIENDS_SIZE);
	IOS_Close(fd);
	return n == (s32) MBOARD_FRIENDS_SIZE ? MBOARD_OK : MBOARD_E_FORMAT;
}

static s32 kd_call(s32 fd, s32 cmd) {
	static u8 in[32] ATTRIBUTE_ALIGN(32);
	static u8 out[32] ATTRIBUTE_ALIGN(32);
	s32 r;

	memset(in, 0, sizeof(in));
	memset(out, 0, sizeof(out));
	r = cmd == KD_TRY_SUSPEND ? IOS_Ioctl(fd, cmd, in, sizeof(in), out, sizeof(out))
							  : IOS_Ioctl(fd, cmd, NULL, 0, out, sizeof(out));
	return r < 0 ? r : (s32) get32(out);
}

/* UTC as the SDK has it (KD's difference plus the RTC). When KD has none, or
 * one further from the local clock than any time zone is (UTC-12 to UTC+14;
 * the bench Wii's was a day behind), the local clock. */
static s64 utc_now(u64 local) {
	static u8 out[32] ATTRIBUTE_ALIGN(32);
	s64 local_secs = (s64) (local / MBOARD_TICKS_PER_SEC), utc = local_secs + 946684800;
	u32 bias = 0;
	s32 fd = IOS_Open(kd_time_path, 0);

	if (fd >= 0) {
		memset(out, 0, sizeof(out));
		if (IOS_Ioctl(fd, KD_GET_TIME_DIFF, NULL, 0, out, sizeof(out)) >= 0 && !get32(out) &&
				CONF_GetCounterBias(&bias) >= 0) {
			s64 kd = (s64) get64(out + 4) + (local_secs - (s64) bias);
			if (kd - utc <= 12 * 3600 && utc - kd <= 14 * 3600)
				utc = kd;
		}
		IOS_Close(fd);
	}
	return utc;
}

static void app_identity(u32 *app, u16 *group) {
	static char path[64] ATTRIBUTE_ALIGN(32);
	u64 tid = 0;
	u32 owner;
	u8 attr, own, grp, oth;

	*app = 0x48424c57;  /* 'HBLW' when ES cannot say */
	*group = 0x3031;
	if (ES_GetTitleID(&tid) < 0)
		return;
	*app = (u32) tid;
	snprintf(path, sizeof(path), "/title/%08x/%08x/data", (u32) (tid >> 32), (u32) tid);
	ISFS_GetAttr(path, &owner, group, &attr, &own, &grp, &oth);
}

/* The exchange letter's own arguments, for commit(). */
typedef struct {
	const uint8_t *face;
	uint32_t *seed;
} exchange_arg;

static int commit(uint64_t to, const mboard_msg *msg, const exchange_arg *x);
static int rfl_isolated(void);

int mboard_post(const char *title_utf8, const char *body_utf8) {
	mboard_msg m;

	memset(&m, 0, sizeof(m));
	m.title = title_utf8;
	m.body = body_utf8;
	return mboard_post_msg(&m);
}

int mboard_post_msg(const mboard_msg *msg) {
	return commit(0, msg, NULL);
}

int mboard_send_msg(uint64_t to, const mboard_msg *msg) {
	return to ? commit(to, msg, NULL) : MBOARD_E_ARG;
}

int mboard_send_exchange(const uint8_t face[MBOARD_FACE_SIZE], uint32_t *seed) {
	uint32_t own = (uint32_t) gettime();
	exchange_arg x;

	x.face = face;
	x.seed = seed ? seed : &own;
	return commit(0, NULL, &x);
}

/* to: 0 for the receive box (this Wii's board), else the send box; x: the
 * exchange letter instead of msg, into the send box. */
static int commit(uint64_t to, const mboard_msg *msg, const exchange_arg *x) {
	static char domain[64];
	int send = to || x;
	const box_kind *k = send ? &SEND_BOX : &RECV_BOX;
	char *ctl_file = send ? send_ctl_path : ctl_path, *mbx_file = send ? send_mbx_path : mbx_path;
	u8 *ctl = NULL, *fl = NULL;
	mboard_env env;
	mboard_io io;
	s32 kd, fd;
	int res;

	ISFS_Initialize();
	memset(&env, 0, sizeof(env));
	if ((res = read_config(&env.wii_number, domain)) < 0)
		return res;
	env.domain = domain;
	app_identity(&env.app_id, &env.group_id);
	env.isolated = x || (to && msg && msg->face) ? rfl_isolated() : 0;
	env.local = gettime();
	env.utc = utc_now(env.local);

	/* NWC24OpenLib(): KD must let go of the mailboxes first. */
	kd = IOS_Open(kd_path, 0);
	if (kd < 0)
		return MBOARD_E_BUSY;
	if (kd_call(kd, KD_TRY_SUSPEND) < 0) {
		IOS_Close(kd);
		return MBOARD_E_BUSY;
	}

	ctl = memalign(32, k->ctl_size);
	fd = IOS_Open(ctl_file, IPC_OPEN_RW);
	if (!ctl) {
		res = MBOARD_E_MEM;
	} else if (fd < 0) {
		res = nand_error(fd);
	} else if (IOS_Read(fd, ctl, k->ctl_size) != (s32) k->ctl_size) {
		res = MBOARD_E_FORMAT;
	} else if (x && (res = read_fl(&fl)) < 0) {
		/* res says why */
	} else {
		s32 box = IOS_Open(mbx_file, IPC_OPEN_RW);
		if (box < 0) {
			res = nand_error(box);
		} else {
			io.ctx = (void *) box;
			io.read = ios_read;
			io.write = ios_write;
			res = x ? mboard_exchange_box(ctl, &io, &env, fl, x->face, x->seed)
				: to ? mboard_send_box(ctl, &io, &env, to, msg) : mboard_post_box(ctl, &io, &env, msg);
			IOS_Close(box);
		}
		/* The control entry last: it is what makes the message exist. */
		if (res == MBOARD_OK && (IOS_Seek(fd, 0, SEEK_SET) != 0 ||
				IOS_Write(fd, ctl, k->ctl_size) != (s32) k->ctl_size))
			res = MBOARD_E_IO;
	}
	if (fd >= 0)
		IOS_Close(fd);
	free(ctl);
	free(fl);
	kd_call(kd, KD_RESUME);
	/* KD uploads the send box on its own rounds; ask for one now. If it
	 * will not, the message waits for the next (MBOARD_QUEUED). */
	if (send && res == MBOARD_OK && kd_call(kd, KD_SEND_MAIL_NOW) < 0)
		res = MBOARD_QUEUED;
	IOS_Close(kd);
	return res;
}

int mboard_app_take(uint32_t code, mboard_app_msg *out, int max) {
	u8 *ctl = NULL;
	mboard_io io;
	s32 kd, fd, box;
	u16 group;
	int res;

	ISFS_Initialize();   /* first: app_identity asks ISFS too */
	if (!code)
		app_identity(&code, &group);
	if (code == ICON_NEW_NONE)
		return MBOARD_E_ARG;
	/* KD lets go of the mailboxes first, as for a post. */
	kd = IOS_Open(kd_path, 0);
	if (kd < 0)
		return MBOARD_E_BUSY;
	if (kd_call(kd, KD_TRY_SUSPEND) < 0) {
		IOS_Close(kd);
		return MBOARD_E_BUSY;
	}
	ctl = memalign(32, MBOARD_RECV_CTL_SIZE);
	fd = IOS_Open(ctl_path, IPC_OPEN_RW);
	if (!ctl) {
		res = MBOARD_E_MEM;
	} else if (fd < 0) {
		res = nand_error(fd);
	} else if (IOS_Read(fd, ctl, MBOARD_RECV_CTL_SIZE) != (s32) MBOARD_RECV_CTL_SIZE) {
		res = MBOARD_E_FORMAT;
	} else if ((box = IOS_Open(mbx_path, IPC_OPEN_RW)) < 0) {
		res = nand_error(box);
	} else {
		io.ctx = (void *) box;
		io.read = ios_read;
		io.write = ios_write;
		res = mboard_take_box(ctl, &io, code, out, max);
		IOS_Close(box);
		/* The files are gone; the control file says so last. */
		if (res > 0 && (IOS_Seek(fd, 0, SEEK_SET) != 0 ||
				IOS_Write(fd, ctl, MBOARD_RECV_CTL_SIZE) != (s32) MBOARD_RECV_CTL_SIZE))
			res = MBOARD_E_IO;
	}
	if (fd >= 0)
		IOS_Close(fd);
	free(ctl);
	kd_call(kd, KD_RESUME);
	IOS_Close(kd);
	return res;
}

/* The Mii database: "RNOD", then 100 Miis of 74 bytes (RFLCharData). Games
 * read it through RFL; any title may. */
static char rfl_path[] ATTRIBUTE_ALIGN(32) = "/shared2/menu/FaceLib/RFL_DB.dat";

int mboard_mii(int slot, uint8_t face[MBOARD_FACE_SIZE]) {
	/* Whole cache lines: IOS_Read invalidates what it reads into, and a
	 * neighbour's writes to a shared line would be dropped. */
	static u8 head[32] ATTRIBUTE_ALIGN(32), mii[(MBOARD_FACE_SIZE + 31) & ~31] ATTRIBUTE_ALIGN(32);
	s32 fd, got;

	if (slot < 0 || slot >= 100 || !face)
		return MBOARD_E_ARG;
	ISFS_Initialize();
	fd = IOS_Open(rfl_path, IPC_OPEN_READ);
	if (fd < 0)
		return nand_error(fd);
	got = IOS_Read(fd, head, 4) == 4 && !memcmp(head, "RNOD", 4) &&
		  IOS_Seek(fd, 4 + slot * MBOARD_FACE_SIZE, SEEK_SET) == 4 + slot * MBOARD_FACE_SIZE &&
		  IOS_Read(fd, mii, MBOARD_FACE_SIZE) == MBOARD_FACE_SIZE;
	IOS_Close(fd);
	if (!got)
		return MBOARD_E_FORMAT;
	if (!creation_id(mii + 0x18))
		return MBOARD_E_NO_MII;
	memcpy(face, mii, MBOARD_FACE_SIZE);
	return MBOARD_OK;
}

/* RFLiGetIsolation(): bit 31 of the database's word at 0x1CEC, set when the
 * Mii Channel's mingling is off; a database it cannot read counts as set. */
static int rfl_isolated(void) {
	static u8 head[32] ATTRIBUTE_ALIGN(32), word[32] ATTRIBUTE_ALIGN(32);
	s32 fd = IOS_Open(rfl_path, IPC_OPEN_READ);
	int got;

	if (fd < 0)
		return 1;
	got = IOS_Read(fd, head, 4) == 4 && !memcmp(head, "RNOD", 4) &&
		  IOS_Seek(fd, 0x1CEC, SEEK_SET) == 0x1CEC && IOS_Read(fd, word, 4) == 4;
	IOS_Close(fd);
	return !got || get32(word) >> 31;
}

/* ---- IOS's NAND permission check -------------------------------------------
 * In IOS's FS module: `cmp r3, r1; beq allowed`. The patch makes the branch
 * unconditional (beq -> b) for the moment cdb.vff is written, then puts it
 * back: the Homebrew Channel's play log does the same (nandperm.c). */

static const u8 perm_check[] = { 0x42, 0x8B, 0xD0, 0x01, 0x25, 0x66 };

#define MEM2_PROT 0x0D8B420A
/* MEM2_PROT before the patch, put back with the check: left at 2 (the PPC may
 * write IOS's memory) it outlives the app until IOS reloads, and the Homebrew
 * Channel then hangs on its next run (see the channel's nandperm.c). */
static u16 mem2_prot;

/* The one check: MEM2_PROT is read or written only after it. */
static int ahbprot_open(void) {
	return read32(0x0d800064) == 0xffffffff;
}

/* Where the lift patched: the restore goes there instead of scanning MEM2
 * again. More sites than this are left as they are. */
#define PERM_SITES 8
static u8 *perm_site[PERM_SITES];
static int perm_sites;

static int perm_at(const u8 *p, u8 branch) {
	return p[0] == perm_check[0] && p[1] == perm_check[1] && p[2] == branch &&
		   !memcmp(p + 3, perm_check + 3, sizeof(perm_check) - 3);
}

static void perm_set(u8 *p, u8 branch) {
	p[2] = branch;
	DCFlushRange((void *) ((u32) p & ~31), 64);
	ICInvalidateRange((void *) ((u32) p & ~31), 64);
}

static int fs_permissions(int lifted) {
	u32 *w = (u32 *) (*(u32 *) 0x80003134 & ~3), *end = (u32 *) 0x94000000;
	int k, n = 0;

	if (!ahbprot_open() || (u32) w < 0x93000000 || (u32) w >= 0x94000000)
		return 0;
	if (lifted)
		mem2_prot = read16(MEM2_PROT);
	write16(MEM2_PROT, 2);
	if (lifted) {
		/* A word at a time: Thumb code starts on a halfword, so the check
		 * starts in either half of one. */
		perm_sites = 0;
		for (; w < end - 2 && perm_sites < PERM_SITES; ++w) {
			if (*w >> 16 != 0x428B && (*w & 0xFFFF) != 0x428B)
				continue;
			for (k = 0; k < 4; k += 2) {
				u8 *p = (u8 *) w + k;
				if (perm_at(p, 0xD0) && perm_sites < PERM_SITES) {
					perm_set(p, 0xE0);
					perm_site[perm_sites++] = p;
				}
			}
		}
		n = perm_sites;
	} else {
		for (k = 0; k < perm_sites; ++k) {
			if (perm_at(perm_site[k], 0xE0)) {
				perm_set(perm_site[k], 0xD0);
				++n;
			}
		}
		perm_sites = 0;
	}
	/* Put back with the check, or now if the lift found nothing to patch (no
	 * fs_permissions(0) follows a lift that changed nothing). */
	if (!lifted || !n)
		write16(MEM2_PROT, mem2_prot);
	return n;
}

int mboard_log_play(const char *name_utf8, const char *id, uint32_t seconds) {
	static u8 dat[0x40] ATTRIBUTE_ALIGN(32);
	u8 mac[6];
	mboard_session s;
	mboard_io io;
	size_t i, n;
	int patched, res;
	u64 now;
	s32 fd, got = 0;

	if (!name_utf8 || !id || !(n = strlen(id)) || n > 6)
		return MBOARD_E_ARG;
	memset(&s, 0, sizeof(s));
	for (i = 0; i < n; ++i) {
		char c = id[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
			return MBOARD_E_ARG;
		s.id[i] = c;
	}
	if (!mboard_play_name(s.name, name_utf8))
		return MBOARD_E_ARG;
	if (!ahbprot_open())
		return MBOARD_E_NO_AHBPROT;
	now = gettime();
	s.end = now;
	s.start = now - (u64) seconds * MBOARD_TICKS_PER_SEC;

	patched = fs_permissions(1);
	/* The console ID as the Wii Menu takes it: cdbwiiid.dat when it is its
	 * 0x28 bytes, else from the MAC (the Wii Menu then writes the file). */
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
		res = MBOARD_E_IO;   /* no ID: no file, and no MAC */
	} else if (fd < 0) {
		res = nand_error(fd);
	} else {
		io.ctx = (void *) fd;
		io.read = ios_read;
		io.write = ios_write;
		res = mboard_play_vff(&io, &s, now, dat);
		IOS_Close(fd);
	}
	if (patched)
		fs_permissions(0);
	return res;
}

/* ---- The address book, on the Wii ---------------------------------------- */

/* The whole file, changed by `change` (NULL: only read), with KD paused, as
 * NWC24OpenLib() would have it: KD reads and writes this file itself. */
static int fl_do(int (*change)(uint8_t *fl, void *arg), void *arg, mboard_friend *out, int max) {
	u8 *fl = memalign(32, MBOARD_FRIENDS_SIZE);
	s32 kd, fd;
	int res;

	if (!fl)
		return MBOARD_E_MEM;
	ISFS_Initialize();
	kd = IOS_Open(kd_path, 0);
	if (kd < 0 || kd_call(kd, KD_TRY_SUSPEND) < 0) {
		if (kd >= 0)
			IOS_Close(kd);
		free(fl);
		return MBOARD_E_BUSY;
	}
	fd = IOS_Open(fl_path, change ? IPC_OPEN_RW : IPC_OPEN_READ);
	if (fd < 0) {
		res = nand_error(fd);
	} else if (IOS_Read(fd, fl, MBOARD_FRIENDS_SIZE) != (s32) MBOARD_FRIENDS_SIZE) {
		res = MBOARD_E_FORMAT;
	} else {
		res = change ? change(fl, arg) : mboard_book_parse(fl, out, max);
		if (change && res >= 0 && (IOS_Seek(fd, 0, SEEK_SET) != 0 ||
				IOS_Write(fd, fl, MBOARD_FRIENDS_SIZE) != (s32) MBOARD_FRIENDS_SIZE))
			res = MBOARD_E_IO;
	}
	if (fd >= 0)
		IOS_Close(fd);
	kd_call(kd, KD_RESUME);
	IOS_Close(kd);
	free(fl);
	return res;
}

typedef struct {
	int op, slot;
	uint64_t number;
	uint16_t nick[MBOARD_NICK_MAX];
	int nick_len;            /* -1: keep it */
	const uint8_t *mii;
} fl_change;

static int fl_apply(uint8_t *fl, void *arg) {
	fl_change *c = arg;
	const uint8_t *id = c->mii ? c->mii + 0x18 : NULL;   /* its creation ID */

	if (c->op == 0)
		return mboard_book_add(fl, c->number, c->nick, c->nick_len, id);
	if (c->op == 1)
		return mboard_book_set(fl, c->slot, c->nick_len < 0 ? NULL : c->nick, c->nick_len, id);
	return mboard_book_remove(fl, c->slot);
}

int mboard_friends(mboard_friend *out, int max) {
	return fl_do(NULL, NULL, out, max);
}

static int nick_utf16(fl_change *c, const char *nick) {
	uint16_t big[MBOARD_NICK_MAX + 1];

	c->nick_len = -1;
	if (!nick)
		return 0;
	/* More than MBOARD_NICK_MAX units is refused, not cut. */
	if (mboard_utf16(big, MBOARD_NICK_MAX + 1, nick) > MBOARD_NICK_MAX)
		return MBOARD_E_ARG;
	c->nick_len = mboard_utf16(c->nick, MBOARD_NICK_MAX, nick);
	return c->nick_len ? 0 : MBOARD_E_ARG;
}

int mboard_friend_add(uint64_t number, const char *nick, const uint8_t *mii) {
	fl_change c;

	memset(&c, 0, sizeof(c));
	c.op = 0;
	c.number = number;
	c.mii = mii;
	if (!nick || nick_utf16(&c, nick) < 0)
		return MBOARD_E_ARG;
	return fl_do(fl_apply, &c, NULL, 0);
}

int mboard_friend_set(int slot, const char *nick, const uint8_t *mii) {
	fl_change c;

	memset(&c, 0, sizeof(c));
	c.op = 1;
	c.slot = slot;
	c.mii = mii;
	if (nick_utf16(&c, nick) < 0)
		return MBOARD_E_ARG;
	return fl_do(fl_apply, &c, NULL, 0);
}

int mboard_friend_remove(int slot) {
	fl_change c;

	memset(&c, 0, sizeof(c));
	c.op = 2;
	c.slot = slot;
	return fl_do(fl_apply, &c, NULL, 0);
}

#endif

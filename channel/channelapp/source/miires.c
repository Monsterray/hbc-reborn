// "Save Wii Menu art" (1.16.2; "Save Mii faces" before): copies the Wii's own
// art to sd:/wiimenu (sd:/mii before 1.16.2), one folder per kind:
//   mii/       the faces, RFL_Res.dat, from the Wii Menu, and the bodies,
//              maleBody.brres and femaleBody.brres, with their effects
//              (effect_nigaoe.breff and .breft), from the Mii Channel: for
//              apps that draw Miis (docs/mii/rendering.md, sdk/mii)
//   pointer/   the Wii Menu's pointer hands, layout/common/cursor.ash
//   keyboard/  its software keyboard, layout/common/sofkeybd.ash (sdk/kbd)
//   font/      the Wii's system fonts, wbf1.brfna (WiiBitmapFontType1, in a
//              shared content of the Menu): the keyboard's labels, and
//              wbf2.brfna (WiiBitmapFontType2, the same content): the
//              Message Board's letter text (sdk/kbdui's letter boxes)
//   keyboard/dict/  the keyboard's dictionaries, both regions' (eZTSystemNA,
//              eZTSystemEU, eZTNintendoNA, eZTNintendoEU .arc): sdk/kbd
//   home/      HomeButton.arc, the HOME Menu library's art, sounds and
//              layouts (HomeButton2 and 3): the overlay's Wii look
//   globe/     earth.brres.LZ, the News and Forecast Channels' globe
// The files are copied as they are: the Menu's archives ASH0-compressed U8
// of layouts and textures, the font a BRFNA (Huffman-packed glyph sheets),
// the dictionaries and HomeButton.arc U8, the globe LZ77 (sdk/wiifmt reads
// them all). They are Nintendo's and stay on the user's own SD card; they
// are never shipped with an app. A save also removes the copies an older
// HBC left in sd:/mii.
//
// Both titles keep them in U8 archives inside their content files, and an
// app cannot read any of them: ES_OpenTitleContent refuses another title's
// contents (-1026), and ISFS refuses /shared1 and the titles' content
// folders (-102), as tests/apps/mii_res_probe showed on the bench Wii. So HBC
// lifts IOS's NAND permission check for the reads (nandperm.c, as for the
// play log), reads only what it needs of each content (the U8 header and
// node table, then the one file) and puts the check back.

#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>

#include "../config.h"
#include "appentry.h"
#include "nandperm.h"
#include "miires.h"

#define MENU 0x0000000100000002ull
#define MII_CHANNEL 0x0001000248414300ull   // HAC + the region letter
#define U8_MAGIC 0x55AA382D
#define MAX_TABLE (256 * 1024)    // a U8 node and name table this big is not one
#define MAX_RES (4 * 1024 * 1024)
#define MAX_SZS (2 * 1024 * 1024)
#define MAX_ARC (2 * 1024 * 1024)       // a Menu archive, packed: 138,768 bytes at most in 4.3U
#define MAX_UNPACKED (16 * 1024 * 1024) // unpacked: 1,338,848 at most in 4.3U
#define MAX_FONT (4 * 1024 * 1024)      // wbf1.brfna: 1,839,732 bytes in 4.3U
#define MAX_DICT (2 * 1024 * 1024)      // eZTSystemEU.arc: 605,920 bytes
#define MAX_HOME (8 * 1024 * 1024)      // the HomeButton content: 2,156,800 bytes
#define MAX_GLOBE (16 * 1024 * 1024)    // earth.brres.LZ: 10,328,047 bytes
#define READ_CHUNK (256 * 1024)         // ISFS reads of a big file, in pieces
#define ART_DIR "sd:/wiimenu"
#define MII_DIR ART_DIR "/mii"
#define DEST MII_DIR "/RFL_Res.dat"
#define OLD_DIR "sd:/mii"                 // before 1.16.2
#define DEST_TMP_SUFFIX ".part"   // written whole, then renamed

static mutex_t lock = LWP_MUTEX_NULL;

static u32 be32(const u8 *p) {
	return (u32) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static bool read_at(s32 fd, u32 off, void *buf, u32 len) {
	return ISFS_Seek(fd, off, SEEK_SET) >= 0 && ISFS_Read(fd, buf, len) == (s32) len;
}

// RFL_Res.dat's own header: 18 archives, a version RFL accepts, each archive
// inside the file.
static bool res_ok(const u8 *d, u32 size) {
	u32 i;

	if (size < 4 + 18 * 4 || (d[0] << 8 | d[1]) != 18 || (d[2] << 8 | d[3]) < 0x39D)
		return false;
	for (i = 0; i < 18; ++i)
		if (be32(d + 4 + 4 * i) + 4 > size)
			return false;
	return true;
}

// A Menu archive (cursor.ash, sofkeybd.ash): ASH0 (its unpacked
// size in the low 24 bits; the second bit stream inside the file), or an
// uncompressed U8 archive in a Menu that keeps it so.
static bool arc_ok(const u8 *d, u32 size) {
	if (size >= 12 && !memcmp(d, "ASH0", 4)) {
		u32 unpacked = be32(d + 4) & 0xffffff;

		return unpacked > size && unpacked <= MAX_UNPACKED && be32(d + 8) >= 12 && be32(d + 8) < size;
	}
	return size >= 0x20 && be32(d) == U8_MAGIC;
}

// wbf1.brfna: an RFNA (a BRFNT with packed sheets), big-endian, its own
// size in the header.
static bool font_ok(const u8 *d, u32 size) {
	return size >= 0x40 && !memcmp(d, "RFNA\xfe\xff", 6) && be32(d + 8) == size;
}

// A file wanted from a title's U8 archives: found when res is 0, with its
// bytes in data (memalign'd) and where it came from.
typedef struct {
	const char *name;
	u32 max;
	bool (*ok)(const u8 *, u32);
	u8 *data;
	u32 size;
	s32 res;
	char where[48];
} want;

// The node and name table of the U8 archive open at fd, read in one piece:
// 0 with it in *table (memalign'd), its length and its node count; or
// -ENOMEM, or -EINVAL for a file that is not a U8 archive.
static s32 read_u8_table(s32 fd, u8 **table, u32 *table_len, u32 *count) {
	static u8 head[32] ATTRIBUTE_ALIGN(32);
	u32 root;

	*table = NULL;
	if (!read_at(fd, 0, head, sizeof(head)) || be32(head) != U8_MAGIC)
		return -EINVAL;
	root = be32(head + 4);
	*table_len = be32(head + 8);   // the nodes and their names
	if (root < 0x20 || *table_len < 12 || *table_len > MAX_TABLE)
		return -EINVAL;
	*table = memalign(32, (*table_len + 31) & ~31);
	if (!*table)
		return -ENOMEM;
	if (!read_at(fd, root, *table, *table_len) ||
			(*count = be32(*table + 8)) < 2 || *count > *table_len / 12) {   // no u32 wrap
		free(*table);
		*table = NULL;
		return -EINVAL;
	}
	return 0;
}

// Every still-missing wanted file in the U8 archive at NAND `path` (at any
// depth), reading the header and the node table once. A file `ok` refuses
// is passed over, so a later archive may still have a good one. 0, or
// -ENOMEM, or why the archive could not be read.
static s32 find_in_all(const char *path, want *w, int n) {
	u8 *table = NULL;
	u32 table_len, count, i;
	s32 fd = ISFS_Open(path, ISFS_OPEN_READ), res;
	int k;

	if (fd < 0)
		return fd;
	if ((res = read_u8_table(fd, &table, &table_len, &count)))
		goto done;
	for (i = 1; i < count && !res; ++i) {
		const u8 *node = table + i * 12;
		u32 at = (be32(node) & 0xffffff) + count * 12, off = be32(node + 4), len = be32(node + 8);

		if (node[0] != 0 || at >= table_len)
			continue;
		for (k = 0; k < n; ++k) {
			if (!w[k].res || strncasecmp((const char *) table + at, w[k].name, table_len - at))
				continue;
			if (len < 16 || len > w[k].max)
				break;
			w[k].data = memalign(32, (len + 31) & ~31);
			if (!w[k].data) {
				res = -ENOMEM;
				break;
			}
			if (!read_at(fd, off, w[k].data, len) || !w[k].ok(w[k].data, len)) {
				free(w[k].data);
				w[k].data = NULL;
				break;
			}
			w[k].size = len;
			w[k].res = 0;
			break;
		}
	}
done:
	free(table);
	ISFS_Close(fd);
	return res;
}

static bool any_ok(const u8 *d, u32 size) {
	(void) d;
	(void) size;
	return true;
}

// The file called `name` in the U8 archive at NAND `path`: 0 with its bytes
// in *out (memalign'd) and its size, or why not.
static s32 find_in(const char *path, const char *name, u32 max, u8 **out, u32 *size) {
	want w = { name, max, any_ok, NULL, 0, -ENOENT, "" };
	s32 r = find_in_all(path, &w, 1);

	if (r)
		return r;
	*out = w.data;
	*size = w.size;
	return w.res;
}

// The file called `name` in a U8 archive in memory: its offset and size.
static bool find_mem(const u8 *d, u32 size, const char *name, u32 *off, u32 *len) {
	u32 root, count, i, names;

	if (size < 0x20 || be32(d) != U8_MAGIC)
		return false;
	root = be32(d + 4);
	if (root >= size || size - root < 12)
		return false;
	count = be32(d + root + 8);
	if (count < 2 || count > (size - root) / 12)
		return false;
	names = root + count * 12;
	for (i = 1; i < count; ++i) {
		const u8 *n = d + root + i * 12;
		u32 at = names + (be32(n) & 0xffffff);

		if (n[0] != 0 || at >= size || strncasecmp((const char *) d + at, name, size - at))
			continue;
		*off = be32(n + 4);
		*len = be32(n + 8);
		return *off <= size && *len <= size - *off;
	}
	return false;
}

// Yaz0 (an SZS file): the decompressed bytes (memalign'd), or NULL.
static u8 *yaz0(const u8 *d, u32 size, u32 *out_size) {
	u32 n, at = 16, o = 0;
	u8 *out;

	if (size < 16 || memcmp(d, "Yaz0", 4))
		return NULL;
	n = be32(d + 4);
	if (!n || n > MAX_SZS)
		return NULL;
	out = memalign(32, (n + 31) & ~31);
	if (!out)
		return NULL;
	while (o < n) {
		u8 flags;
		int bit;

		if (at >= size)
			goto bad;
		flags = d[at++];
		for (bit = 0; bit < 8 && o < n; ++bit) {
			if (flags & (0x80 >> bit)) {
				if (at >= size)
					goto bad;
				out[o++] = d[at++];
			} else {
				u32 dist, len;

				if (at + 2 > size)
					goto bad;
				dist = ((d[at] & 15) << 8 | d[at + 1]) + 1;
				len = d[at] >> 4;
				at += 2;
				if (!len) {
					if (at >= size)
						goto bad;
					len = d[at++] + 0x12;
				} else {
					len += 2;
				}
				if (dist > o || len > n - o)
					goto bad;
				while (len--) {
					out[o] = out[o - dist];
					++o;
				}
			}
		}
	}
	*out_size = n;
	return out;
bad:
	free(out);
	return NULL;
}

// /shared1/content.map: 28 bytes a shared content, its 8-character name
// (the file /shared1/<name>.app) and its SHA-1, oldest first. The map
// (memalign'd) and its length, or NULL and 0.
#define MAP_ENTRY 28

static u8 *read_content_map(u32 *len) {
	static fstats st ATTRIBUTE_ALIGN(32);
	u8 *map = NULL;
	s32 fd = ISFS_Open("/shared1/content.map", ISFS_OPEN_READ);

	*len = 0;
	if (fd < 0)
		return NULL;
	if (ISFS_GetFileStats(fd, &st) >= 0 && st.file_length <= 64 * 1024 &&
			(map = memalign(32, (st.file_length + 31) & ~31))) {
		*len = st.file_length;
		if (ISFS_Read(fd, map, *len) != (s32) *len)
			*len = 0;
	}
	ISFS_Close(fd);
	return map;
}

// Each of the System Menu's contents, shared ones (TMD type 0x8000) by the
// name /shared1/content.map gives their SHA-1, until every wanted file is
// found: one walk, each archive's node table read once. By name, not by
// content, so other Menu versions and regions work. 0, or -ENOMEM, or why
// the Menu's TMD could not be read; each want says if it was found.
static s32 find_menu(want *w, int n) {
	static u8 tmd_buf[MAX_SIGNED_TMD_SIZE] ATTRIBUTE_ALIGN(32);
	char path[64];
	u8 *map;
	u32 tmd_size = 0, map_len, i, e;
	s32 r, res = 0;
	int k, missing = n;
	tmd *t;

	if ((r = ES_GetStoredTMDSize(MENU, &tmd_size)) < 0)
		return r;
	if (tmd_size > sizeof(tmd_buf))
		return -EINVAL;
	if ((r = ES_GetStoredTMD(MENU, (signed_blob *) tmd_buf, tmd_size)) < 0)
		return r;
	t = SIGNATURE_PAYLOAD((signed_blob *) tmd_buf);
	map = read_content_map(&map_len);

	for (i = 0; i < t->num_contents && missing && !res; ++i) {
		tmd_content *c = &t->contents[i];

		path[0] = 0;
		if (c->type & 0x8000) {
			for (e = 0; e + MAP_ENTRY <= map_len; e += MAP_ENTRY)
				if (!memcmp(map + e + 8, c->hash, 20)) {
					snprintf(path, sizeof(path), "/shared1/%.8s.app", (const char *) map + e);
					break;
				}
		} else {
			snprintf(path, sizeof(path), "/title/00000001/00000002/content/%08x.app",
					 (unsigned) c->cid);
		}
		if (!path[0])
			continue;
		if (find_in_all(path, w, n) == -ENOMEM)
			res = -ENOMEM;
		for (k = 0, missing = 0; k < n; ++k) {
			if (w[k].res)
				++missing;
			else if (!w[k].where[0])
				snprintf(w[k].where, sizeof(w[k].where), "System Menu v%u, content %u",
						 (unsigned) t->title_version, (unsigned) c->index);
		}
	}
	free(map);
	return res;
}

// dest (in a folder of ART_DIR) written whole, then renamed over the old
// copy. 0, or why not.
static s32 save(const char *dest, const u8 *data, u32 size) {
	char part[64], dir[64];
	FILE *f;
	size_t n;
	const char *slash;

	snprintf(part, sizeof(part), "%s" DEST_TMP_SUFFIX, dest);
	app_entry_mount_for(dest);
	// Every folder above dest, from sd:/wiimenu down (keyboard/dict is two).
	for (slash = dest + strlen(ART_DIR); (slash = strchr(slash, '/')); ++slash) {
		snprintf(dir, sizeof(dir), "%.*s", (int) (slash - dest), dest);
		mkdir(dir, 0777);
	}
	f = fopen(part, "wb");
	if (!f)
		return errno ? -errno : -EIO;
	n = fwrite(data, 1, size, f);
	if (fclose(f) || n != size) {
		unlink(part);
		return -EIO;
	}
	unlink(dest);
	if (rename(part, dest)) {
		unlink(part);
		return -EIO;
	}
	return 0;
}

// ---- Files the titles share (/shared1) ----
//
// The dictionaries, the HOME Menu library's art and the globe are shared
// contents that titles bring with them (the Menu brings its region's
// dictionaries, the News and Forecast Channels the globe), so each is looked
// for in every shared content, newest first: a later title's copy is the
// newer one (eZTNintendoNA.arc is in two). One walk finds where each is;
// then each is copied by itself, the NAND check lifted only while it is
// read, so only one file (the globe: 10 MB) is in memory at a time.

static bool u8_ok(const u8 *d, u32 size) {
	return size >= 0x20 && be32(d) == U8_MAGIC;
}

// LZ77 type 0x10 or 0x11, as sdk/wiifmt unpacks it.
static bool lz_ok(const u8 *d, u32 size) {
	return size >= 8 && (d[0] == 0x10 || d[0] == 0x11);
}

typedef struct {
	const char *name;       // a file in a shared content's U8 archive
	const char *dest;
	u32 max;
	bool whole;             // copy the whole content (an archive of many files)
	bool (*ok)(const u8 *, u32);
	char path[24];          // where it was found: /shared1/<name>.app
	u32 off, len;
	s32 res;                // 0 once found, then the copy's result
} shared_file;

// Where each file is: one walk of /shared1, newest content first, until all
// are found. Each file's res says if it was.
static void locate_shared(shared_file *f, int n) {
	static fstats st ATTRIBUTE_ALIGN(32);
	u32 map_len, e, table_len, count, i;
	u8 *map = read_content_map(&map_len), *table;
	int k, missing = n;

	for (e = map_len / MAP_ENTRY * MAP_ENTRY; e >= MAP_ENTRY && missing; e -= MAP_ENTRY) {
		char path[24];
		s32 fd;

		snprintf(path, sizeof(path), "/shared1/%.8s.app", (const char *) map + e - MAP_ENTRY);
		if ((fd = ISFS_Open(path, ISFS_OPEN_READ)) < 0)
			continue;
		if (!read_u8_table(fd, &table, &table_len, &count)) {
			for (i = 1; i < count; ++i) {
				const u8 *node = table + i * 12;
				u32 at = (be32(node) & 0xffffff) + count * 12;

				if (node[0] != 0 || at >= table_len)
					continue;
				for (k = 0; k < n; ++k) {
					shared_file *s = &f[k];

					if (!s->res || strncasecmp((const char *) table + at, s->name, table_len - at))
						continue;
					s->off = s->whole ? 0 : be32(node + 4);
					s->len = s->whole ? (ISFS_GetFileStats(fd, &st) >= 0 ? st.file_length : 0)
					                  : be32(node + 8);
					if (s->len >= 16 && s->len <= s->max) {
						strcpy(s->path, path);
						s->res = 0;
						--missing;
					}
				}
			}
			free(table);
		}
		ISFS_Close(fd);
	}
	free(map);
}

// Reads len bytes at off of NAND file fd into buf, in pieces.
static bool read_all(s32 fd, u32 off, u8 *buf, u32 len) {
	u32 done;

	for (done = 0; done < len; done += READ_CHUNK)
		if (!read_at(fd, off + done, buf + done, len - done < READ_CHUNK ? len - done : READ_CHUNK))
			return false;
	return true;
}

// Copies one located file to the SD card. 0, or why not.
static s32 copy_shared(const shared_file *f) {
	u8 *data;
	s32 fd, r;

	if (f->res)
		return f->res;
	if (!(data = memalign(32, (f->len + 31) & ~31)))
		return -ENOMEM;
	if (!nand_unlock()) {
		free(data);
		return -EACCES;
	}
	fd = ISFS_Open(f->path, ISFS_OPEN_READ);
	r = fd < 0 ? fd : read_all(fd, f->off, data, f->len) ? 0 : -EIO;
	if (fd >= 0)
		ISFS_Close(fd);
	nand_relock();
	if (!r && !f->ok(data, f->len))
		r = -EINVAL;
	if (!r)
		r = save(f->dest, data, f->len);
	free(data);
	return r;
}

// The Mii Channel's Character.szs (in a U8 archive in one of its contents),
// read under the lifted NAND check: 0 with its bytes in *szs (memalign'd),
// or why not.
static s32 find_bodies(u8 **szs, u32 *szs_size, char *where, size_t where_len) {
	static const char regions[] = "AEJPK";
	static u8 tmd_buf[MAX_SIGNED_TMD_SIZE] ATTRIBUTE_ALIGN(32);
	char path[64];
	u32 tmd_size = 0, i;
	u64 title = 0;
	s32 r = -ENOENT;
	tmd *t;
	int k;

	for (k = 0; regions[k]; ++k)
		if (ES_GetStoredTMDSize(MII_CHANNEL | (u8) regions[k], &tmd_size) >= 0) {
			title = MII_CHANNEL | (u8) regions[k];
			break;
		}
	if (!title || tmd_size > sizeof(tmd_buf) ||
			ES_GetStoredTMD(title, (signed_blob *) tmd_buf, tmd_size) < 0)
		return -ENOENT;
	t = SIGNATURE_PAYLOAD((signed_blob *) tmd_buf);
	for (i = 0; i < t->num_contents && r; ++i) {
		if (t->contents[i].type & 0x8000)
			continue;
		snprintf(path, sizeof(path), "/title/%08x/%08x/content/%08x.app", (unsigned) (title >> 32),
				 (unsigned) title, (unsigned) t->contents[i].cid);
		r = find_in(path, "Character.szs", MAX_SZS, szs, szs_size);
		if (!r)
			snprintf(where, where_len, "Mii Channel v%u, content %u", (unsigned) t->title_version,
					 (unsigned) t->contents[i].index);
		else if (r == -ENOMEM)
			break;
	}
	return r;
}

// Character.szs's male and female bodies, and its effects when it has
// them, to MII_DIR; after the NAND check is back. 0, or why not.
static s32 save_bodies(const u8 *szs, u32 szs_size) {
	static const char *files[] = { "maleBody.brres", "femaleBody.brres" };
	static const char *effects[] = { "effect_nigaoe.breff", "effect_nigaoe.breft" };
	u32 arc_size = 0, off, len;
	char dest[48];
	s32 r = 0;
	u8 *arc = yaz0(szs, szs_size, &arc_size);
	int k;

	if (!arc)
		return -EINVAL;
	for (k = 0; k < 2 && !r; ++k) {
		if (!find_mem(arc, arc_size, files[k], &off, &len) || len < 16 || memcmp(arc + off, "bres", 4)) {
			r = -EINVAL;
			break;
		}
		snprintf(dest, sizeof(dest), MII_DIR "/%s", files[k]);
		r = save(dest, arc + off, len);
	}
	// Its effects too (sneezes, talk balloons, smoke: sdk/mii's player),
	// when this Mii Channel has them; the bodies do without.
	for (k = 0; k < 2 && !r; ++k) {
		if (find_mem(arc, arc_size, effects[k], &off, &len) && len >= 16 && !memcmp(arc + off, "REF", 3)) {
			snprintf(dest, sizeof(dest), MII_DIR "/%s", effects[k]);
			save(dest, arc + off, len);
		}
	}
	free(arc);
	return r;
}

// The copies an older HBC (1.16.1 and before) left in sd:/mii, once their
// new ones are saved; then sd:/mii itself, if nothing else is in it.
static void remove_old(bool mii, bool bodies, bool pointers) {
	static const char *const mii_files[] = { "RFL_Res.dat", NULL };
	static const char *const body_files[] = { "maleBody.brres", "femaleBody.brres",
											  "effect_nigaoe.breff", "effect_nigaoe.breft", NULL };
	static const char *const pointer_files[] = { "cursor.ash", NULL };
	const char *const *lists[] = { mii ? mii_files : NULL, bodies ? body_files : NULL,
								   pointers ? pointer_files : NULL };
	char path[48];
	int k, i;

	for (k = 0; k < 3; ++k)
		for (i = 0; lists[k] && lists[k][i]; ++i) {
			snprintf(path, sizeof(path), OLD_DIR "/%s", lists[k][i]);
			unlink(path);
		}
	rmdir(OLD_DIR);   // fails, and stays, while anything else is there
}

// Adds a kind of art to a comma-separated list.
static void add_kind(char *list, size_t size, const char *kind) {
	size_t n = strlen(list);

	snprintf(list + n, size - n, "%s%s", n ? ", " : "", kind);
}

s32 miires_save(char *msg, size_t len) {
	enum { FACES, POINTERS, KEYBOARD, FONT, FONT2, WANTS };
	// The Menu's files other than the faces are extra: without any of them
	// the rest still save.
	want w[WANTS] = {
		{ "RFL_Res.dat", MAX_RES, res_ok, NULL, 0, -ENOENT, "" },
		{ "cursor.ash", MAX_ARC, arc_ok, NULL, 0, -ENOENT, "" },
		{ "sofkeybd.ash", MAX_ARC, arc_ok, NULL, 0, -ENOENT, "" },
		{ "wbf1.brfna", MAX_FONT, font_ok, NULL, 0, -ENOENT, "" },
		{ "wbf2.brfna", MAX_FONT, font_ok, NULL, 0, -ENOENT, "" },
	};
	static const char *const dests[WANTS] = { DEST, ART_DIR "/pointer/cursor.ash",
											  ART_DIR "/keyboard/sofkeybd.ash", ART_DIR "/font/wbf1.brfna",
											  ART_DIR "/font/wbf2.brfna" };
	static const char *const what[WANTS] = { "faces", "pointers", "keyboard", "font", "letter font" };
	enum { DICTS = 4, HOME = DICTS, GLOBE, SHARED };
	shared_file shared[SHARED] = {
		{ "eZTSystemNA.arc", ART_DIR "/keyboard/dict/eZTSystemNA.arc", MAX_DICT, false, u8_ok },
		{ "eZTSystemEU.arc", ART_DIR "/keyboard/dict/eZTSystemEU.arc", MAX_DICT, false, u8_ok },
		{ "eZTNintendoNA.arc", ART_DIR "/keyboard/dict/eZTNintendoNA.arc", MAX_DICT, false, u8_ok },
		{ "eZTNintendoEU.arc", ART_DIR "/keyboard/dict/eZTNintendoEU.arc", MAX_DICT, false, u8_ok },
		{ "LZ77_homeBtn.arc", ART_DIR "/home/HomeButton.arc", MAX_HOME, true, u8_ok },
		{ "earth.brres.LZ", ART_DIR "/globe/earth.brres.LZ", MAX_GLOBE, false, lz_ok },
	};
	char body_where[48] = "", got[128] = "", missing[128] = "";
	u8 *szs = NULL;
	u32 szs_size = 0, level;
	s32 res, bodies = -ENOENT, saved[WANTS], copied[SHARED];
	u64 t0 = gettime();
	int k, dicts = 0;

	_CPU_ISR_Disable(level);
	if (lock == LWP_MUTEX_NULL)
		LWP_MutexInit(&lock, false);
	_CPU_ISR_Restore(level);
	if (LWP_MutexTryLock(lock)) {
		snprintf(msg, len, "Already saving the Wii Menu art");
		return -EBUSY;
	}
	if (!nand_unlock()) {
		snprintf(msg, len, "Wii Menu art: needs AHBPROT (HBC's own IOS)");
		LWP_MutexUnlock(lock);
		hlog("Wii Menu art: %s\n", msg);
		return -EACCES;
	}
	// Only the NAND reads run with the check lifted; the SD writes and the
	// Yaz0 unpacking come after it is back.
	res = find_menu(w, WANTS);
	if (!res)
		res = w[FACES].res;
	if (!res)
		bodies = find_bodies(&szs, &szs_size, body_where, sizeof(body_where));
	for (k = 0; k < SHARED; ++k)
		shared[k].res = -ENOENT;
	locate_shared(shared, SHARED);
	nand_relock();

	for (k = 0; k < WANTS; ++k)
		saved[k] = w[k].res ? w[k].res : save(dests[k], w[k].data, w[k].size);
	if (!res && !bodies)
		bodies = save_bodies(szs, szs_size);
	for (k = 0; k < SHARED; ++k) {
		copied[k] = copy_shared(&shared[k]);
		dicts += k < DICTS && !copied[k];
	}
	if (!res && saved[FACES])
		res = saved[FACES];
	if (!res)
		remove_old(true, !bodies, !saved[POINTERS]);
	else if (!saved[POINTERS])
		remove_old(false, false, true);

	// The toast (63 characters at most) says all was saved, or what was not:
	// "sd:/wiimenu: saved; no dictionaries, globe". The log has each result.
	for (k = 0; k < WANTS; ++k) {
		add_kind(saved[k] ? missing : got, sizeof(got), what[k]);
		if (k == FACES)
			add_kind(bodies ? missing : got, sizeof(got), "bodies");
	}
	add_kind(dicts ? got : missing, sizeof(got), "dictionaries");
	add_kind(copied[HOME] ? missing : got, sizeof(got), "HOME Menu");
	add_kind(copied[GLOBE] ? missing : got, sizeof(got), "globe");
	if (res == -ENOENT && w[FACES].res)
		snprintf(msg, len, "No Mii faces in the System Menu%s%s", got[0] ? "; saved " : "", got);
	else if (res && w[FACES].res)
		snprintf(msg, len, "Mii faces: could not read the System Menu (%d)", (int) res);
	else if (res)
		snprintf(msg, len, "Mii faces: could not write " DEST " (%d)", (int) res);
	else if (!missing[0])
		snprintf(msg, len, "Saved all the Wii Menu art to " ART_DIR);
	else
		snprintf(msg, len, ART_DIR ": saved; no %s", missing);
	for (k = 0; k < SHARED; ++k)
		hlog("Wii Menu art: %s %d%s%s\n", shared[k].name, (int) copied[k], shared[k].path[0] ? " from " : "",
			 shared[k].path);

	hlog("Wii Menu art: %s in %u ms (faces %s%s; bodies %d%s%s; pointers %d, keyboard %d, font %d, letter font %d%s%s)\n",
		 msg, (unsigned) ticks_to_millisecs(gettime() - t0), w[FACES].where[0] ? "from " : "",
		 w[FACES].where, (int) bodies, body_where[0] ? ", from " : "", body_where, (int) saved[POINTERS],
		 (int) saved[KEYBOARD], (int) saved[FONT], (int) saved[FONT2], w[KEYBOARD].where[0] ? ", keyboard from " : "",
		 w[KEYBOARD].where);
	for (k = 0; k < WANTS; ++k)
		free(w[k].data);
	free(szs);
	LWP_MutexUnlock(lock);
	return res;
}

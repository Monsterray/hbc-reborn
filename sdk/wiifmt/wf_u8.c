/*
 * wf_u8.c - U8 archives (wiifmt.h). Public domain.
 *
 * Header: 0x55AA382D, the node table's offset (0x20), the size of the nodes
 * and names, the data's offset. Nodes are 12 bytes: type (0 file, 1 folder),
 * a 24-bit name offset, then a file's data offset (from the archive's start,
 * not from the header's data offset) and size, or a folder's parent and the
 * number one past its last node. Node 0 is the root.
 */

#include <ctype.h>
#include <string.h>

#include "wiifmt.h"

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

int wf_u8_open(wf_u8 *a, const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t root, count;

	memset(a, 0, sizeof(*a));
	if (n < 0x20 || be32(d) != 0x55AA382Du)
		return WF_E_FORMAT;
	root = be32(d + 4);
	if (root < 0x10 || root > n || n - root < 12)
		return WF_E_SHORT;
	if (d[root] != 1)
		return WF_E_FORMAT;
	count = be32(d + root + 8);
	if (!count || count > (n - root) / 12)
		return WF_E_SHORT;
	a->d = d;
	a->size = n;
	a->nodes = root;
	a->count = count;
	a->names = root + count * 12;
	return WF_OK;
}

static const uint8_t *node(const wf_u8 *a, uint32_t i) {
	return a->d + a->nodes + i * 12;
}

/* Node i's name, or NULL if it runs past the end. */
static const char *name_of(const wf_u8 *a, uint32_t i) {
	const uint8_t *e = node(a, i);
	uint32_t at = a->names + ((uint32_t) e[1] << 16 | (uint32_t) e[2] << 8 | e[3]);

	if (at >= a->size || !memchr(a->d + at, 0, a->size - at))
		return NULL;
	return (const char *) a->d + at;
}

static int file_of(const wf_u8 *a, uint32_t i, const uint8_t **data, uint32_t *size) {
	const uint8_t *e = node(a, i);
	uint32_t off = be32(e + 4), len = be32(e + 8);

	if (off > a->size || len > a->size - off)
		return WF_E_SHORT;
	*data = a->d + off;
	*size = len;
	return WF_OK;
}

/* "." and "" are the root's names in the Wii's archives; skip them in paths. */
static int skip_name(const char *s) {
	return !s[0] || !strcmp(s, ".");
}

/* Node at as an entry, its path rebuilt from the root. */
static int entry(const wf_u8 *a, uint32_t at, wf_u8_entry *e) {
	uint32_t ends[32], dirs[32], depth = 0, i;
	size_t len = 0;

	/* Rebuild the folders that contain node at: walk from the root, entering
	 * each folder whose range holds it. Archives are small; this keeps the
	 * iterator to one number. */
	ends[0] = a->count;
	for (i = 1; i < at; ++i) {
		const uint8_t *n = node(a, i);

		while (depth && i >= ends[depth])
			--depth;
		if (n[0] == 1) {
			uint32_t end = be32(n + 8);

			if (end > at) {
				if (depth == 31)
					return WF_E_SPACE;   /* a path this deep is not kept */
				++depth;
				ends[depth] = end;
				dirs[depth] = i;
			}
		}
	}
	while (depth && at >= ends[depth])
		--depth;
	e->path[0] = 0;
	for (i = 1; i <= depth; ++i) {
		const char *s = name_of(a, dirs[i]);

		if (!s)
			return WF_E_SHORT;
		if (skip_name(s))
			continue;
		if (len + strlen(s) + 2 > sizeof(e->path))
			return WF_E_SPACE;
		memcpy(e->path + len, s, strlen(s));
		len += strlen(s);
		e->path[len++] = '/';
		e->path[len] = 0;
	}
	{
		const char *s = name_of(a, at);

		if (!s)
			return WF_E_SHORT;
		if (len + strlen(s) + 1 > sizeof(e->path))
			return WF_E_SPACE;
		strcpy(e->path + len, s);
	}
	e->node = at;
	e->is_dir = node(a, at)[0] == 1;
	e->data = NULL;
	e->size = 0;
	return e->is_dir ? WF_OK : file_of(a, at, &e->data, &e->size);
}

/* Past a node it cannot read too, so a loop until WF_E_NOTFOUND ends (up
 * to 0.2.0 it stayed on that node for ever). */
int wf_u8_next(const wf_u8 *a, uint32_t *at, wf_u8_entry *e) {
	if (*at >= a->count)
		return WF_E_NOTFOUND;
	return entry(a, (*at)++, e);
}

/* a's first n characters are b's, case aside (stops at the first that differs). */
static int same(const char *a, const char *b, size_t n) {
	while (n--)
		if (tolower((unsigned char) *a++) != tolower((unsigned char) *b++))
			return 0;
	return 1;
}

/* One walk: the open folders on a stack, as wf_u8_next rebuilds them, and
 * the path compared only for a file of the right name. */
int wf_u8_find(const wf_u8 *a, const char *path, const uint8_t **data, uint32_t *size) {
	uint32_t ends[32], dirs[32], depth = 0, i, k;
	const char *base;

	while (path[0] == '/' || (path[0] == '.' && path[1] == '/'))
		path += path[0] == '/' ? 1 : 2;
	base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	ends[0] = a->count;
	for (i = 1; i < a->count; ++i) {
		const uint8_t *n = node(a, i);
		const char *s = name_of(a, i), *p = path;

		while (depth && i >= ends[depth])
			--depth;
		if (!s)
			return WF_E_SHORT;
		if (n[0] == 1) {
			if (depth < 31) {
				ends[++depth] = be32(n + 8);
				dirs[depth] = i;
			} else if (be32(n + 8) > i + 1) {
				i = be32(n + 8) - 1;   /* too deep for a path: skip what it holds */
			}
			continue;
		}
		if (!same(s, base, strlen(base) + 1))
			continue;
		for (k = 1; k <= depth && p; ++k) {
			const char *dir = name_of(a, dirs[k]);
			size_t len = strlen(dir);

			if (!skip_name(dir))
				p = same(p, dir, len) && p[len] == '/' ? p + len + 1 : NULL;
		}
		if (p == base)
			return file_of(a, i, data, size);
	}
	return WF_E_NOTFOUND;
}

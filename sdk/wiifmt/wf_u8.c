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

int wf_u8_next(const wf_u8 *a, uint32_t *at, wf_u8_entry *e) {
	uint32_t ends[32], dirs[32], depth = 0, i;
	size_t len = 0;

	if (*at >= a->count)
		return WF_E_NOTFOUND;
	/* Rebuild the folders that contain node *at: walk from the root, entering
	 * each folder whose range holds it. Archives are small; this keeps the
	 * iterator to one number. */
	ends[0] = a->count;
	for (i = 1; i < *at; ++i) {
		const uint8_t *n = node(a, i);

		while (depth && i >= ends[depth])
			--depth;
		if (n[0] == 1) {
			uint32_t end = be32(n + 8);

			if (end > *at && depth < 31) {
				++depth;
				ends[depth] = end;
				dirs[depth] = i;
			}
		}
	}
	while (depth && *at >= ends[depth])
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
		const char *s = name_of(a, *at);

		if (!s)
			return WF_E_SHORT;
		if (len + strlen(s) + 1 > sizeof(e->path))
			return WF_E_SPACE;
		strcpy(e->path + len, s);
	}
	e->node = *at;
	e->is_dir = node(a, *at)[0] == 1;
	e->data = NULL;
	e->size = 0;
	if (!e->is_dir) {
		int r = file_of(a, *at, &e->data, &e->size);

		if (r)
			return r;
	}
	++*at;
	return WF_OK;
}

static int same_path(const char *a, const char *b) {
	while (*a && *b) {
		if (tolower((unsigned char) *a) != tolower((unsigned char) *b))
			return 0;
		++a;
		++b;
	}
	return !*a && !*b;
}

int wf_u8_find(const wf_u8 *a, const char *path, const uint8_t **data, uint32_t *size) {
	uint32_t at = 1;
	wf_u8_entry e;
	int r;

	while (path[0] == '/' || (path[0] == '.' && path[1] == '/'))
		path += path[0] == '/' ? 1 : 2;
	while ((r = wf_u8_next(a, &at, &e)) == WF_OK) {
		const char *p = e.path;

		while (p[0] == '.' && p[1] == '/')
			p += 2;
		if (!e.is_dir && same_path(p, path)) {
			*data = e.data;
			*size = e.size;
			return WF_OK;
		}
	}
	return r == WF_E_NOTFOUND ? WF_E_NOTFOUND : r;
}

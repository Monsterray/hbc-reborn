/*
 * wiifmt_host - sdk/wiifmt on a PC, for tests/host/test_wiifmt.py and for
 * looking at the Wii's files. Public domain.
 *
 *   unpack IN OUT              any packing (or none) -> OUT
 *   u8 IN                      "<size> <path>" per file, "<dir>/" per folder
 *   u8all IN                   the same, going on past "error <rc>" lines
 *                              until WF_E_NOTFOUND ("end <rc>")
 *   u8get IN PATH OUT          one file
 *   tpl IN INDEX OUT.rgba      "<w> <h> <fmt>"; RGBA bytes to OUT
 *   rgba IN W H FMT OUT.rgba   IN is GX texture data, W x H in FMT
 *   font IN CODE...            "<code> <glyph> <found> <left> <w> <adv> <sheet> <x> <y>"
 *   fontsheet IN I OUT         sheet I, as GX data
 *   lyt IN                     the panes, materials and textures
 *   lytfind IN NAME            one pane: "<name> kind <k> parent <i> depth <d>"
 *   brres IN FOLDER            "<size> <name>" per entry
 *   tex0 IN NAME OUT.rgba      a BRRES texture: "<w> <h> <fmt>"
 *   mdl0 IN NAME               a model's arrays, shapes, materials and draws
 *   batch                      a command per stdin line, its arguments
 *                              tab-separated, each followed by "==rc RC": one
 *                              process for many (the damaged-file checks)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wiifmt.h"

/* What one command allocated: freed after it, so a batch does not grow. */
static void *owned[4];
static int n_owned;

static void *own(size_t n) {
	void *p = malloc(n ? n : 1);

	if (!p || n_owned == (int) (sizeof(owned) / sizeof(owned[0]))) {
		fprintf(stderr, "out of memory\n");
		exit(2);
	}
	return owned[n_owned++] = p;
}

static void free_owned(void) {
	while (n_owned)
		free(owned[--n_owned]);
}

static uint8_t *load(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	uint8_t *d;
	long len;

	if (!f) {
		perror(path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = own((size_t) len);
	if (fread(d, 1, (size_t) len, f) != (size_t) len) {
		fprintf(stderr, "%s: read failed\n", path);
		exit(2);
	}
	fclose(f);
	*n = (size_t) len;
	return d;
}

static void save(const char *path, const void *d, size_t n) {
	FILE *f = fopen(path, "wb");

	if (!f || fwrite(d, 1, n, f) != n) {
		perror(path);
		exit(2);
	}
	fclose(f);
}

static int fail(const char *what, long r) {
	printf("error %s %ld\n", what, r);
	return 1;
}

/* Unpacked, if packed; NULL (said) when it cannot be. */
static const uint8_t *unpacked(const uint8_t *d, size_t *n) {
	uint32_t size;
	uint8_t *out;
	long r;

	if (wf_packed(d, *n, &size) == WF_RAW)
		return d;
	out = own(size);
	r = wf_unpack(d, *n, out, size);
	if (r < 0) {
		fail("unpack", r);
		return NULL;
	}
	*n = (size_t) r;
	return out;
}

static int rgba_out(const wf_tex *t, const char *out) {
	size_t n = (size_t) t->w * t->h * 4;
	uint8_t *px = own(n);
	int r = wf_tex_rgba(t, px, n);

	if (r)
		return fail("rgba", r);
	printf("%u %u %u\n", t->w, t->h, t->fmt);
	save(out, px, n);
	return 0;
}

static void utf16(const uint8_t *s, int bytes) {
	int i;

	for (i = 0; i + 1 < bytes; i += 2) {
		unsigned c = (unsigned) s[i] << 8 | s[i + 1];

		if (!c)
			break;
		if (c < 0x80)
			putchar(c == '\n' ? '|' : (int) c);
		else
			printf("\\u%04X", c);
	}
}

static int lyt(const uint8_t *d, size_t n) {
	wf_lyt l;
	wf_lyt_cursor c;
	wf_pane p;
	wf_material m;
	int r = wf_lyt_open(&l, d, n), i;

	if (r)
		return fail("lyt", r);
	printf("layout %u %g %g textures %u fonts %u materials %u\n", l.version, l.width, l.height, l.textures,
	       l.fonts, l.materials);
	for (i = 0; i < l.textures; ++i)
		printf("texture %d %s\n", i, wf_lyt_texture(&l, i) ? wf_lyt_texture(&l, i) : "?");
	for (i = 0; i < l.fonts; ++i)
		printf("font %d %s\n", i, wf_lyt_font(&l, i) ? wf_lyt_font(&l, i) : "?");
	for (i = 0; i < l.materials; ++i) {
		int k;

		if ((r = wf_lyt_material(&l, i, &m)))
			return fail("material", r);
		printf("material %d %s %08x %08x %08x maps", i, m.name, m.color[0], m.color[1], m.color[2]);
		for (k = 0; k < m.textures; ++k)
			printf(" %d/%u/%u", m.tex[k], m.wrap_s[k], m.wrap_t[k]);
		printf("\n");
	}
	c.at = 0;
	while ((r = wf_lyt_next(&l, &c, &p)) == WF_OK) {
		printf("pane %d %d %d %s vis %d origin %u alpha %u at %g %g size %g %g scale %g %g rot %g mat %d",
		       c.index - 1, p.kind, p.parent, p.name, p.flags & 1, p.origin, p.alpha, p.trans[0], p.trans[1],
		       p.size[0], p.size[1], p.scale[0], p.scale[1], p.rot[2], p.material);
		if (p.kind == WF_TXT) {
			printf(" font %d size %g text \"", p.font, p.font_size[1]);
			if (p.text)
				utf16(p.text, p.text_len);
			printf("\"");
		}
		printf("\n");
	}
	return r == WF_E_NOTFOUND ? 0 : fail("pane", r);
}

static int mdl0(const uint8_t *d, size_t n, const char *name) {
	static const char *kinds[] = { "verts", "normals", "colors", "uvs" };
	static const int kind_ids[] = { WF_MDL_VERTS, WF_MDL_NORMALS, WF_MDL_COLORS, WF_MDL_UVS };
	wf_brres b;
	wf_mdl0 m;
	const uint8_t *sec;
	uint32_t size;
	int r, i, k, mat, shp, xlu;

	if ((r = wf_brres_open(&b, d, n)) || (r = wf_brres_find(&b, "3DModels(NW4R)", name, &sec, &size)) ||
			(r = wf_mdl0_open(&m, sec, size)))
		return fail("mdl0", r);
	printf("mdl0 version %u\n", m.version);
	for (k = 0; k < 4; ++k)
		for (i = 0; i < wf_mdl0_count(&m, kind_ids[k]); ++i) {
			wf_mdl0_array a;

			if ((r = wf_mdl0_read_array(&m, kind_ids[k], i, &a)))
				return fail(kinds[k], r);
			printf("%s %d %s count %u comp %u type %u frac %u stride %u\n", kinds[k], i, a.name, a.count, a.comp,
			       a.type, a.frac, a.stride);
		}
	for (i = 0; i < wf_mdl0_count(&m, WF_MDL_SHAPES); ++i) {
		wf_mdl0_shape s;

		if ((r = wf_mdl0_read_shape(&m, i, &s)))
			return fail("shape", r);
		/* The lists' first bytes: the pointers must lead into the file. */
		printf("shape %d %s bone %d pos %d nrm %d uv0 %d verts %u faces %u dl %u desc %u dl0 %02x desc0 %02x\n", i,
		       s.name, s.bone, s.pos, s.nrm, s.uv[0], s.vertices, s.faces, s.dl_size, s.vtxdesc_size,
		       s.dl_size ? s.dl[0] : 0, s.vtxdesc_size ? s.vtxdesc[0] : 0);
	}
	for (i = 0; i < wf_mdl0_count(&m, WF_MDL_MATERIALS); ++i) {
		wf_mdl0_material t;

		if ((r = wf_mdl0_read_material(&m, i, &t)))
			return fail("material", r);
		printf("material %d %s xlu %d cull %d textures", i, t.name, t.xlu, t.cull);
		for (k = 0; k < t.textures; ++k)
			printf(" %s", t.tex[k]);
		printf("\n");
	}
	i = 0;
	while (wf_mdl0_draw(&m, &i, &mat, &shp, &xlu) == WF_OK)
		printf("draw %d material %d shape %d xlu %d\n", i - 1, mat, shp, xlu);
	return 0;
}

static int anim(const uint8_t *d, size_t n, int argc, char **argv) {
	wf_anim a;
	wf_anim_ent e;
	wf_anim_crv c;
	int r = wf_anim_open(&a, d, n), i, k, f;

	if (r)
		return fail("anim", r);
	printf("anim frames %u loop %u textures %u entries %u\n", a.frames, a.loop, a.textures, a.entries);
	for (i = 0; i < a.textures; ++i)
		{
			const char *t = wf_anim_texture(&a, i);
			char s[40];
			int q;

			for (q = 0; t && t[q] && q < 39; ++q)
				s[q] = (unsigned char) t[q] < 32 || (unsigned char) t[q] > 126 ? '?' : t[q];
			s[t ? q : 0] = 0;
			printf("texture %d %s\n", i, t ? s : "?");
		}
	for (i = 0; i < a.entries; ++i) {
		if ((r = wf_anim_entry(&a, i, &e)))
			return fail("entry", r);
		for (k = 0; e.name[k]; ++k)
			if ((unsigned char) e.name[k] < 32 || (unsigned char) e.name[k] > 126)
				e.name[k] = '?';
		printf("entry %d %s material %d tags %d curves %d\n", i, e.name, e.material, e.tags, e.curves);
		for (k = 0; k < e.curves; ++k) {
			if ((r = wf_anim_curve(&a, &e, k, &c)))
				return fail("curve", r);
			printf("curve %s %d %d %d keys %d at", c.tag, c.index, c.target, c.type, c.keys);
			for (f = 3; f < argc; ++f)
				printf(" %.3f", wf_anim_eval(&c, (float) atof(argv[f])));
			printf("\n");
		}
	}
	return 0;
}

static int command(int argc, char **argv) {
	const char *cmd = argc > 1 ? argv[1] : "";
	uint8_t *raw;
	const uint8_t *d;
	size_t n;
	int r = 0;

	if (argc < 3) {
		fprintf(stderr, "usage: wiifmt_host unpack|u8|u8get|tpl|rgba|font|fontsheet|lyt|lytfind|anim|brres|tex0|mdl0 ...\n");
		return 2;
	}
	raw = load(argv[2], &n);
	if (!strcmp(cmd, "unpack") && argc == 4) {
		uint32_t size;
		wf_packing how = wf_packed(raw, n, &size);
		uint8_t *out = own(how == WF_RAW ? n + 1 : size + 1);
		long got = wf_unpack(raw, n, out, how == WF_RAW ? n : size);

		if (got < 0)
			return fail("unpack", got);
		printf("%d %ld\n", (int) how, got);
		save(argv[3], out, (size_t) got);
		return 0;
	}
	if (!(d = unpacked(raw, &n)))
		return 1;
	if (!strcmp(cmd, "u8") || !strcmp(cmd, "u8get") || !strcmp(cmd, "u8all")) {
		wf_u8 a;
		wf_u8_entry e;
		uint32_t at = 1;

		if ((r = wf_u8_open(&a, d, n)))
			return fail("u8", r);
		if (!strcmp(cmd, "u8all")) {
			int calls = 0;

			/* As the header says to loop; 0.2.0 stayed on a bad entry for ever. */
			while ((r = wf_u8_next(&a, &at, &e)) != WF_E_NOTFOUND && ++calls < 100000)
				if (r)
					printf("error %d\n", r);
				else if (e.is_dir)
					printf("%s/\n", e.path);
				else
					printf("%u %s\n", e.size, e.path);
			printf("end %d\n", r);
			return r == WF_E_NOTFOUND ? 0 : 1;
		}
		if (!strcmp(cmd, "u8get")) {
			const uint8_t *f;
			uint32_t size;

			if (argc != 5 || (r = wf_u8_find(&a, argv[3], &f, &size)))
				return fail("u8get", r);
			save(argv[4], f, size);
			printf("%u\n", size);
			return 0;
		}
		while ((r = wf_u8_next(&a, &at, &e)) == WF_OK)
			if (e.is_dir)
				printf("%s/\n", e.path);
			else
				printf("%u %s\n", e.size, e.path);
		return r == WF_E_NOTFOUND ? 0 : fail("u8", r);
	}
	if (!strcmp(cmd, "tpl") && argc == 5) {
		wf_tex t;

		if ((r = wf_tpl_get(d, n, atoi(argv[3]), &t)))
			return fail("tpl", r);
		return rgba_out(&t, argv[4]);
	}
	if (!strcmp(cmd, "rgba") && argc == 7) {
		wf_tex t;

		memset(&t, 0, sizeof(t));
		t.w = (uint16_t) atoi(argv[3]);
		t.h = (uint16_t) atoi(argv[4]);
		t.fmt = (uint32_t) atoi(argv[5]);
		t.data = d;
		t.size = (uint32_t) n;
		return rgba_out(&t, argv[6]);
	}
	if (!strcmp(cmd, "font") || !strcmp(cmd, "fontsheet")) {
		wf_font f;
		int i;

		if ((r = wf_font_open(&f, d, n)))
			return fail("font", r);
		if (!strcmp(cmd, "fontsheet") && argc == 5) {
			uint8_t *out = own(f.sheet_size);
			const uint8_t *sheet;
			long got = wf_font_sheet(&f, atoi(argv[3]), &sheet, out, f.sheet_size);

			if (got < 0)
				return fail("sheet", got);
			printf("%u %u %u %ld\n", f.sheet_w, f.sheet_h, f.sheet_fmt, got);
			save(argv[4], sheet, (size_t) got);
			return 0;
		}
		printf("font cell %u %u sheet %u %u fmt %u sheets %u grid %u %u baseline %u line %u default %u\n", f.cell_w,
		       f.cell_h, f.sheet_w, f.sheet_h, f.sheet_fmt, f.sheets, f.cols, f.rows, f.baseline, f.line_feed,
		       f.default_glyph);
		for (i = 3; i < argc; ++i) {
			unsigned code = (unsigned) strtoul(argv[i], NULL, 16);
			int found, g = wf_font_glyph(&f, code, &found), sheet = -1, x = -1, y = -1;
			wf_glyph_width w;

			wf_font_width(&f, g, &w);
			wf_font_cell(&f, g, &sheet, &x, &y);
			printf("%04X %d %d %d %u %u %d %d %d\n", code, g, found, w.left, w.glyph_w, w.advance, sheet, x, y);
		}
		return 0;
	}
	if (!strcmp(cmd, "lyt"))
		return lyt(d, n);
	if (!strcmp(cmd, "lytfind") && argc == 4) {
		wf_lyt l;
		wf_pane p;

		if ((r = wf_lyt_open(&l, d, n)) || (r = wf_lyt_find(&l, argv[3], &p)))
			return fail("lytfind", r);
		printf("%s kind %d parent %d depth %d\n", p.name, p.kind, p.parent, p.depth);
		return 0;
	}
	if (!strcmp(cmd, "anim"))
		return anim(d, n, argc, argv);
	if (!strcmp(cmd, "brres") && argc == 4) {
		wf_brres b;
		const char *name;
		const uint8_t *sec;
		uint32_t size;
		int i;

		if ((r = wf_brres_open(&b, d, n)))
			return fail("brres", r);
		for (i = 0; (r = wf_brres_entry(&b, argv[3], i, &name, &sec, &size)) == WF_OK; ++i)
			printf("%u %s\n", size, name);
		return r == WF_E_NOTFOUND ? 0 : fail("entry", r);
	}
	if (!strcmp(cmd, "tex0") && argc == 5) {
		wf_brres b;
		wf_tex t;
		const uint8_t *sec;
		uint32_t size;

		if ((r = wf_brres_open(&b, d, n)) || (r = wf_brres_find(&b, "Textures(NW4R)", argv[3], &sec, &size)) ||
				(r = wf_tex0(sec, size, &t)))
			return fail("tex0", r);
		return rgba_out(&t, argv[4]);
	}
	if (!strcmp(cmd, "mdl0") && argc == 4)
		return mdl0(d, n, argv[3]);
	fprintf(stderr, "unknown command\n");
	return 2;
}

int main(int argc, char **argv) {
	char line[1024];

	if (!(argc == 2 && !strcmp(argv[1], "batch")))
		return command(argc, argv);
	while (fgets(line, sizeof(line), stdin)) {
		char *arg[16] = { argv[0] }, *t;
		int n = 1;

		line[strcspn(line, "\r\n")] = 0;
		for (t = strtok(line, "\t"); t && n < 16; t = strtok(NULL, "\t"))
			arg[n++] = t;
		printf("==rc %d\n", command(n, arg));
		free_owned();
		fflush(stdout);
	}
	return 0;
}

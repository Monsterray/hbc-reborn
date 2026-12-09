// A command-line front end to sdk/lytgx's tree (lg_tree.c) for tests/host/test_lytgx.py.
//   lytgx_host all  ARC LAYOUT              every pane: "index kind name x y w h alpha"
//   lytgx_host rect ARC LAYOUT PANE...      "name x y w h" or "name missing"
//   lytgx_host shift ARC LAYOUT (NAME|- DX DY FADE)...   lg_shift each pane (- the root), lg_reset, then as "all"
//   lytgx_host hit  ARC LAYOUT PANE X Y     1 or 0
//   lytgx_host text ARC LAYOUT PANE [FILE]  the pane's text (after lg_text with FILE's UTF-8 if given)
//   lytgx_host caret ARC LAYOUT PANE FONT FILE|- POS...   lg_text_caret before each POS: "x y h", or -1
//   lytgx_host anim ARC LAYOUT ANIM ONLY|- FRAME PANE...   the panes with that frame of the animation shown
//   lytgx_host visit ARC LAYOUT STEP...     lg_visit's order and clips after the steps (lg_draw_last, lg_clip)
//   lytgx_host tex  ARC LAYOUT              each texture: "name ok|missing|misaligned"
//   lytgx_host shade ARC LAYOUT PANE ANIM|- FRAME TX TY   the pane's material colours and one texel of its texture through stage 0
//   lytgx_host batch                        a command per stdin line, its arguments tab-separated, each
//                                           followed by "==rc RC": one process for many (the damaged layouts)
// ARC is an unpacked U8 archive. A first argument --16x9 lays the layout out for a 16:9 console
// (lg_set_aspect) before the command. Exit 2 with no arguments.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lytgx.h"
#include "../../../sdk/kbd/kbd.h"
#include "../../../sdk/kbdui/ku_place.h"

static uint8_t *slurp(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	uint8_t *d;
	long len;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc(len + 1);
	if (!d || fread(d, 1, len, f) != (size_t) len)
		exit(3);
	fclose(f);
	*n = len;
	return d;
}

static void visit_print(void *ctx, lg_layout *l, lg_pane *p, const lg_box *clip) {
	(void) ctx;
	(void) l;
	printf("%s", p->p.name);
	if (clip) {
		float side[4] = { clip->x0, clip->y0, clip->x1, clip->y1 };
		int k;

		printf(" clip");
		for (k = 0; k < 4; ++k) {
			if (side[k] <= -LG_CLIP_OPEN / 2 || side[k] >= LG_CLIP_OPEN / 2)
				printf(" -");
			else
				printf(" %.2f", side[k]);
		}
	}
	if (p->text_off[0] || p->text_off[1])
		printf(" off %.2f %.2f", p->text_off[0], p->text_off[1]);
	printf("\n");
}

static void visit_none(void *ctx, lg_layout *l, lg_pane *p, const lg_box *clip) {
	(void) ctx;
	(void) l;
	(void) p;
	(void) clip;
}

// The archive and the layout of one command: done() frees them after it, so a batch does not grow.
static uint8_t *d;
static lg_layout l;
static int l_open;

static void done(void) {
	if (l_open)
		lg_close(&l);
	l_open = 0;
	free(d);
	d = NULL;
	memset(&lg_count, 0, sizeof(lg_count));
}

static int command(int argc, char **argv) {
	size_t n;
	wf_u8 arc;
	lg_aspect aspect = LG_ASPECT_4X3;
	int i, r;

	if (argc > 1 && !strcmp(argv[1], "--16x9")) {
		aspect = LG_ASPECT_16X9;
		--argc;
		++argv;
	}
	if (argc < 4)
		return 2;
	if (!(d = slurp(argv[2], &n)) || wf_u8_open(&arc, d, n) != WF_OK) {
		printf("error open\n");
		return 1;
	}
	if ((r = lg_open(&l, &arc, argv[3], !strcmp(argv[1], "opaque"))) != WF_OK) {
		printf("error lg_open %d\n", r);
		return 1;
	}
	l_open = 1;
	lg_set_aspect(&l, aspect);
	if (!strcmp(argv[1], "shift")) {
		// shift ARC LAYOUT (NAME|- DX DY FADE)...: lg_shift each (- the root), then lg_reset (which leaves them)
		for (i = 4; i + 3 < argc; i += 4)
			if (lg_shift(&l, strcmp(argv[i], "-") ? argv[i] : NULL, (float) atof(argv[i + 1]),
						 (float) atof(argv[i + 2]), (float) atof(argv[i + 3])))
				printf("%s missing\n", argv[i]);
		lg_reset(&l);
	}
	if (!strcmp(argv[1], "all") || !strcmp(argv[1], "opaque") || !strcmp(argv[1], "shift")) {
		for (i = 0; i < l.count; ++i) {
			lg_rect rc = lg_pane_rect(&l.pane[i]);

			printf("%d %d %s %.2f %.2f %.2f %.2f %.3f\n", i, l.pane[i].p.kind, l.pane[i].p.name, rc.x, rc.y,
			       rc.w, rc.h, l.pane[i].alpha);
		}
	} else if (!strcmp(argv[1], "rect") || !strcmp(argv[1], "krect")) {
		if (argv[1][0] == 'k') {   // with the placements sdk/kbdui makes
			ku_place_phone(&l);
			ku_place_toolbar(&l);
		}
		for (i = 4; i < argc; ++i) {
			lg_pane *p = lg_find(&l, argv[i]);

			if (p) {
				lg_rect rc = lg_pane_rect(p);

				printf("%s %.2f %.2f %.2f %.2f\n", argv[i], rc.x, rc.y, rc.w, rc.h);
			} else {
				printf("%s missing\n", argv[i]);
			}
		}
	} else if (!strcmp(argv[1], "window") && argc >= 5) {
		// window ARC LAYOUT PANE: the pieces of a window pane, "content|frame MATERIAL x0 y0 x1 y1 uv x8"
		lg_pane *p = lg_find(&l, argv[4]);
		lg_wpiece pc[LG_WINDOW_PIECES];
		int k, count;

		if (!p) {
			printf("error pane\n");
			return 1;
		}
		printf("pieces ");
		count = lg_window_pieces(&l, p, pc, LG_WINDOW_PIECES);
		printf("%d\n", count);
		for (i = 0; i < count; ++i) {
			wf_material m;

			wf_lyt_material(&l.lyt, pc[i].mat, &m);
			printf("%s %s %.2f %.2f %.2f %.2f uv", pc[i].content ? "content" : "frame", m.name, pc[i].x0, pc[i].y0,
			       pc[i].x1, pc[i].y1);
			for (k = 0; k < 8; ++k)
				printf(" %.4f", pc[i].uv[k]);
			printf("\n");
		}
		// the archive lookups the first layout of it made, and a second one (each frame draws it again)
		k = (int) lg_count.tex_finds;
		lg_window_pieces(&l, p, pc, LG_WINDOW_PIECES);
		printf("tex_finds %d %d\n", k, (int) lg_count.tex_finds);
	} else if (!strcmp(argv[1], "hit") && argc >= 7) {
		lg_pane *p = lg_find(&l, argv[4]);

		printf("%d\n", p ? lg_hit(p, (float) atof(argv[5]), (float) atof(argv[6])) : -1);
	} else if (!strcmp(argv[1], "caret") && argc >= 7) {
		// caret ARC LAYOUT PANE FONT FILE|- POS...: "x y h" (or -1) of lg_text_caret, the text from FILE if given
		size_t fn, tn;
		uint8_t *fd = slurp(argv[5], &fn), *t = strcmp(argv[6], "-") ? slurp(argv[6], &tn) : NULL;
		wf_font f;
		lg_rect c;

		if (!fd || wf_font_open(&f, fd, fn) != WF_OK) {
			free(fd);
			free(t);
			return 1;
		}
		if (t) {
			t[tn] = 0;
			lg_text(&l, argv[4], (const char *) t);
			free(t);
		}
		for (i = 7; i < argc; ++i)
			if (lg_text_caret(&l, &f, argv[4], atoi(argv[i]), &c))
				printf("-1\n");
			else
				printf("%.3f %.3f %.3f\n", c.x, c.y, c.h);
		free(fd);
	} else if (!strcmp(argv[1], "text") && argc >= 5) {
		lg_pane *p = lg_find(&l, argv[4]);
		uint32_t codes[600];
		char out[8];
		int k, c;

		if (!p) {
			printf("missing\n");
			return 1;
		}
		if (argc >= 6) {   // the override is read from a file: argv is not UTF-8 on Windows
			size_t tn;
			uint8_t *t = slurp(argv[5], &tn);

			if (!t)
				return 1;
			t[tn] = 0;
			r = lg_text(&l, argv[4], (const char *) t);
			free(t);
			if (r)
				return 1;
		}
		c = lg_text_codes(p, codes, 600);
		for (k = 0; k < c; ++k) {
			out[kbd_utf8_put(codes[k], out)] = 0;
			fputs(out, stdout);
		}
		printf("\n");
	} else if (!strcmp(argv[1], "anim") && argc >= 7) {
		// anim ARC LAYOUT ANIM ONLY|- FRAME PANE...: the panes after bind + frame
		// ONLY may be ENTRY=PANE: the entries of a template played on another pane
		char *eq = strchr(argv[5], '=');
		lg_anim *a;

		if (eq) {
			*eq = 0;
			a = lg_anim_bind_as(&l, &arc, argv[4], argv[5], eq + 1);
		} else {
			a = lg_anim_bind(&l, &arc, argv[4], strcmp(argv[5], "-") ? argv[5] : NULL);
		}

		if (!a) {
			printf("error bind\n");
			return 1;
		}
		printf("frames %d\n", lg_anim_frames(a));
		lg_anim_frame(a, (float) atof(argv[6]));
		lg_relayout(&l);
		for (i = 7; i < argc; ++i) {
			lg_pane *p = lg_find(&l, argv[i]);

			if (p) {
				lg_rect rc = lg_pane_rect(p);

				printf("%s %.2f %.2f %.2f %.2f alpha %.3f vis %d vtx %08x", argv[i], rc.x, rc.y, rc.w, rc.h,
				       p->alpha, p->an ? p->an->vis : -1, (unsigned) p->vtx[0]);
				if (p->p.kind == WF_TXT) {   // a text's two colours, with the animation's
					uint32_t top, bottom;

					lg_text_colours(p, &top, &bottom);
					printf(" text %08x %08x", (unsigned) top, (unsigned) bottom);
				}
				printf("\n");
			} else {
				printf("%s missing\n", argv[i]);
			}
		}
		lg_anim_free(a);
		lg_anim_clear(&l);
		// the archive lookups the bind made, and after a second bind of the same file (kbdui binds per focus move)
		i = (int) lg_count.anim_finds;
		lg_anim_free(eq ? lg_anim_bind_as(&l, &arc, argv[4], argv[5], eq + 1)
		                : lg_anim_bind(&l, &arc, argv[4], strcmp(argv[5], "-") ? argv[5] : NULL));
		lg_anim_clear(&l);
		printf("anim_finds %d %d\n", i, (int) lg_count.anim_finds);
	} else if (!strcmp(argv[1], "shade") && argc >= 9) {
		// shade ARC LAYOUT PANE ANIM|- FRAME TX TY: the pane's material colours (with the animation's
		// entries of that pane at FRAME) and its first texture's texel (TX, TY) through stage 0
		lg_pane *p = lg_find(&l, argv[4]);
		int16_t c0[4], c1[4];
		wf_material m;
		wf_tex t;
		const uint8_t *f;
		uint32_t fn, texel = 0xFFFFFFFFu;
		uint8_t *rgba;
		char path[96];
		lg_anim *a = NULL;
		int tx = atoi(argv[7]), ty = atoi(argv[8]), mat;

		if (!p || p->p.material < 0) {
			printf("error pane\n");
			return 1;
		}
		mat = p->p.material;
		if (strcmp(argv[5], "-") && !(a = lg_anim_bind(&l, &arc, argv[5], argv[4]))) {
			printf("error bind\n");
			return 1;
		}
		if (a) {
			lg_anim_frame(a, (float) atof(argv[6]));
			lg_relayout(&l);
		}
		if (lg_material_colours(&l, p, mat, c0, c1) < 0 || wf_lyt_material(&l.lyt, mat, &m) != WF_OK) {
			printf("error material\n");
			lg_anim_free(a);
			lg_anim_clear(&l);
			return 1;
		}
		printf("c0 %d %d %d %d c1 %d %d %d %d\n", c0[0], c0[1], c0[2], c0[3], c1[0], c1[1], c1[2], c1[3]);
		if (m.textures) {
			rgba = NULL;
			snprintf(path, sizeof(path), "arc/timg/%s", wf_lyt_texture(&l.lyt, m.tex[0]));
			if (wf_u8_find(&arc, path, &f, &fn) != WF_OK || wf_tpl_get(f, fn, 0, &t) != WF_OK ||
					tx < 0 || ty < 0 || tx >= t.w || ty >= t.h || !(rgba = malloc((size_t) t.w * t.h * 4)) ||
					wf_tex_rgba(&t, rgba, (size_t) t.w * t.h * 4) < 0) {
				printf("error texture\n");
				free(rgba);
				lg_anim_free(a);
				lg_anim_clear(&l);
				return 1;
			}
			texel = (uint32_t) rgba[4 * (ty * t.w + tx)] << 24 | (uint32_t) rgba[4 * (ty * t.w + tx) + 1] << 16 |
			        (uint32_t) rgba[4 * (ty * t.w + tx) + 2] << 8 | rgba[4 * (ty * t.w + tx) + 3];
			free(rgba);
			printf("texture %s %ux%u fmt %u\n", wf_lyt_texture(&l.lyt, m.tex[0]), t.w, t.h, (unsigned) t.fmt);
		} else {
			printf("texture none\n");
		}
		printf("texel %08x shaded %08x\n", (unsigned) texel, (unsigned) lg_material_shade(c0, c1, texel));
		lg_anim_free(a);
		lg_anim_clear(&l);
	} else if (!strcmp(argv[1], "visit")) {
		// visit ARC LAYOUT STEP...: the steps in order, then lg_visit's panes, "NAME" or "NAME clip LEFT TOP RIGHT
		// BOTTOM" (an open side as "-"). A step: last:PANE (lg_draw_last), clear (lg_draw_last_clear), hide:PANE, reset
		// (lg_reset), clip:PANE:BY:EDGES:LAST (lg_clip, edges as numbers; BY - for none), offset:PANE:DX:DY
		// (lg_text_offset; a pane with one prints "off DX DY" after its clip), repeat:PANE:N:DX:DY (lg_repeat),
		// visits:N (lg_visit N times, nothing printed), at:PANE (its world origin: "at PANE X Y", %.9g), null:PANE
		// (lg_find of NULL and lg_text of NULL on PANE: "null find FOUND text RESULT").
		// A refused step prints "error STEP".
		for (i = 4; i < argc; ++i) {
			char step[96], *f[5], *t;
			int k = 0, bad;

			snprintf(step, sizeof(step), "%s", argv[i]);
			for (t = strtok(step, ":"); t && k < 5; t = strtok(NULL, ":"))
				f[k++] = t;
			if (!k)
				return 2;
			if (!strcmp(f[0], "last") && k == 2)
				bad = lg_draw_last(&l, f[1]);
			else if (!strcmp(f[0], "clear") && k == 1)
				bad = (lg_draw_last_clear(&l), 0);
			else if (!strcmp(f[0], "hide") && k == 2)
				bad = lg_hide(&l, f[1], 1);
			else if (!strcmp(f[0], "reset") && k == 1)
				bad = (lg_reset(&l), 0);
			else if (!strcmp(f[0], "clip") && k == 5)
				bad = lg_clip(&l, f[1], strcmp(f[2], "-") ? f[2] : NULL, (unsigned) atoi(f[3]), (unsigned) atoi(f[4]));
			else if (!strcmp(f[0], "offset") && k == 4)
				bad = lg_text_offset(&l, f[1], (float) atof(f[2]), (float) atof(f[3]));
			else if (!strcmp(f[0], "repeat") && k == 5)
				bad = lg_repeat(&l, f[1], atoi(f[2]), (float) atof(f[3]), (float) atof(f[4]));
			else if (!strcmp(f[0], "visits") && k == 2)
				for (bad = atoi(f[1]); bad > 0; --bad)
					lg_visit(&l, visit_none, NULL);
			else if (!strcmp(f[0], "null") && k == 2)
				bad = (printf("null find %d text %d\n", lg_find(&l, NULL) != NULL, lg_text(&l, f[1], NULL)), 0);
			else if (!strcmp(f[0], "at") && k == 2 && lg_find(&l, f[1]))
				bad = (printf("at %s %.9g %.9g\n", f[1], lg_find(&l, f[1])->m[2], lg_find(&l, f[1])->m[5]), 0);
			else
				return 2;
			if (bad)
				printf("error %s\n", argv[i]);
		}
		lg_visit(&l, visit_print, NULL);
	} else if (!strcmp(argv[1], "tex")) {
		for (i = 0; i < l.lyt.textures; ++i) {
			char path[96];
			const uint8_t *f;
			uint32_t fn;
			wf_tex t;
			const char *name = wf_lyt_texture(&l.lyt, i);

			snprintf(path, sizeof(path), "arc/timg/%s", name);
			if (wf_u8_find(&arc, path, &f, &fn) != WF_OK || wf_tpl_get(f, fn, 0, &t) != WF_OK)
				printf("%s missing\n", name);
			else
				printf("%s %s\n", name, ((uintptr_t) t.data - (uintptr_t) d) % 32 ? "misaligned" : "ok");
		}
	} else {
		return 2;
	}
	return 0;
}

int main(int argc, char **argv) {
	char line[1024];
	int r;

	if (!(argc == 2 && !strcmp(argv[1], "batch"))) {
		r = command(argc, argv);
		done();
		return r;
	}
	while (fgets(line, sizeof(line), stdin)) {
		char *arg[32] = { argv[0] }, *t;
		int n = 1;

		line[strcspn(line, "\r\n")] = 0;
		for (t = strtok(line, "\t"); t && n < 32; t = strtok(NULL, "\t"))
			arg[n++] = t;
		printf("==rc %d\n", command(n, arg));
		done();
		fflush(stdout);
	}
	return 0;
}

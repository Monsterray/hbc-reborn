/* sdk/mii's drawing (miidraw.c) on a PC, built with -DMII_NO_OGC, for
 * tests/host/test_miidraw.py and for looking at a Mii without a Wii:
 *
 *   miidraw_host RES [DB SLOT | -d SEX HEIGHT BUILD FAV] OUTDIR
 *
 * builds the Mii in RFL_DB.dat's SLOT, or a default Mii (-d: of that sex,
 * height, build and favourite colour; none: a default man), from RFL_Res.dat
 * RES and writes OUTDIR/mask_N.rgba (each expression's face, raw RGBA with
 * a "W H WRAP_S WRAP_T\n" header), OUTDIR/tex_N.rgba, OUTDIR/mii.obj (every part, placed
 * standing as mii_draw places it, without a pose) and prints a summary.
 * Exits 0, or 1 with the error. RES and DB are the user's own files.
 *
 * With MII_BODY set to a Mii Channel body (maleBody.brres, femaleBody.brres:
 * the user's own), the OBJ has that body instead, posed with MII_ANIM
 * (bodyWait, bodyGreeting, ...) at MII_FRAME, the head on its head bone; it
 * prints the bones, meshes and animations it read.
 *
 *   miidraw_host --fuzz BODY N SEED
 *
 * attaches N seeded mutations of a body (see fuzz below), and
 *
 *   miidraw_host --attach BODY
 *
 * attaches one from the caller's buffer and frees it (see attach), and
 *
 *   miidraw_host --anim
 *
 * prints the Mii Channel's timing on a body built by hand (see anim_timing). */

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mii.h"
#include "miidraw.h"

#include "channel_anims.h"

static int write_tex(const char *dir, const char *name, int n, const mii_tex *t) {
	char path[512];
	FILE *f;

	if (!t->rgba)
		return 0;
	snprintf(path, sizeof(path), "%s/%s_%d.rgba", dir, name, n);
	f = fopen(path, "wb");
	if (!f)
		return -1;
	fprintf(f, "%d %d %d %d\n", t->w, t->h, t->wrap_s, t->wrap_t);
	fwrite(t->rgba, 4, (size_t) t->w * t->h, f);
	fclose(f);
	return 0;
}

static const char *part_names[MII_PARTS] = {
	"beard", "nose", "forehead", "hair", "cap", "faceline", "mask", "noseline", "glass",
	"torso", "hips", "leg", "shoe", "arm", "hand", "neck"
};

/* Places body parts as mii_draw does for a still pose (no rotation). */
static void place(const mii_model *md, int part, int side, float o[3], float s[3]) {
	float sx = md->body_scale[0], sy = md->body_scale[1], x;

	o[0] = o[1] = o[2] = 0;
	s[0] = s[2] = sx;
	s[1] = sy;
	switch (part) {
	case MII_BODY_LEG:
		o[0] = side ? -md->hip[0] : md->hip[0];
		o[1] = md->hip[1];
		break;
	case MII_BODY_SHOE:
		o[0] = side ? -md->hip[0] : md->hip[0];
		o[1] = md->shoe[0] * sy;
		o[2] = md->shoe[1];
		break;
	case MII_BODY_ARM:
	case MII_BODY_HAND:
		x = side ? -md->shoulder[0] : md->shoulder[0];
		o[0] = x;
		o[1] = md->shoulder[1] - (part == MII_BODY_HAND ? md->arm_len * sy : 0);
		if (part == MII_BODY_HAND)
			s[0] = s[1] = s[2] = (sx + sy) / 2;
		break;
	case MII_BODY_NECK:
		o[1] = md->head_y - 2;
		s[0] = s[1] = s[2] = 1;
		break;
	default:
		if (part < MII_HEAD_PARTS) {
			o[1] = md->head_y;
			s[0] = s[1] = s[2] = 1;
		}
	}
}

/* miidraw_host --fuzz BODY N SEED: N seeded mutations of BODY (the user's own
 * maleBody.brres), each attached and freed: a bad read crashes or, under a
 * sanitizer, reports. */
static int fuzz(const char *path, long n, uint32_t seed) {
	uint8_t *orig;
	long size, k, attached = 0;
	FILE *f = fopen(path, "rb");

	if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET))
		return 2;
	orig = malloc((size_t) size);
	if (!orig || fread(orig, 1, (size_t) size, f) != (size_t) size)
		return 2;
	fclose(f);
	for (k = 0; k < n; ++k) {
		uint8_t *d = malloc((size_t) size);
		long len = size;
		int edits, e;
		mii_body body;

		memcpy(d, orig, (size_t) size);
		seed = seed * 1103515245u + 12345u;
		edits = 1 + (int) ((seed >> 16) % 8);
		for (e = 0; e < edits && len > 8; ++e) {
			long at;

			seed = seed * 1103515245u + 12345u;
			at = (long) ((seed >> 8) % (uint32_t) (len - 4));
			switch ((seed >> 4) & 7) {
			case 0: len = at + 4; break;                        /* cut short */
			case 1: memset(d + at, 0, 4); break;
			case 2: memset(d + at, 0xff, 4); break;
			case 3: d[at] = (uint8_t) (d[at] + 1); break;
			case 4: d[at] = (uint8_t) (d[at] - 1); break;
			default: d[at] = (uint8_t) (seed >> 24); break;
			}
		}
		if (mii_body_attach(&body, d, (size_t) len) == MII_OK) {
			++attached;
			mii_body_free(&body);
		}
		free(d);
	}
	printf("fuzz: %ld cases, %ld attached\n", n, attached);
	free(orig);
	return 0;
}

/* miidraw_host --attach BODY: attaches a body kept in a static buffer, frees
 * it, and says whether the buffer is as it was (mii_body_attach refers to the
 * caller's copy and mii_body_free leaves it). */
static int attach(const char *path) {
	static uint8_t data[1 << 16];
	static uint8_t copy[sizeof(data)];
	mii_body body;
	size_t size;
	FILE *f = fopen(path, "rb");
	int r;

	if (!f)
		return 2;
	size = fread(data, 1, sizeof(data), f);
	fclose(f);
	memcpy(copy, data, size);
	r = mii_body_attach(&body, data, size);
	printf("attach %d: %d bones, %d objects, %d + %d triangles\n", r, body.nbones, body.nobjs,
		   body.ntris[0], body.ntris[1]);
	mii_body_free(&body);
	printf("after free: %s\n", memcmp(copy, data, size) ? "changed" : "intact");
	printf("no body, 1 s: frame %g, done %d\n", mii_anim_frame(NULL, 1, 1.0f, &r), r);
	return 0;
}

/* miidraw_host --read PATH: mii_art_read's answer, the size and the first byte. */
static int read_art(const char *path) {
	void *data = (void *) 1;
	size_t size = 1;
	int r = mii_art_read(path, &data, &size);

	printf("read %d: %zu bytes, first %d\n", r, size, data ? *(uint8_t *) data : -1);
	free(data);
	return 0;
}

/* The cues of animation `name` met frame by frame from 0 up to `to`, as an
 * app meets them (from: the last frame's, to: this one's), each with the
 * frame it came on: "13 step, 33 step, ...". */
static void print_cues(const mii_body *body, const char *name, int to) {
	static const char *kinds[] = { "step", "ground", "effect", "mark" };
	int anim = 1 + mii_body_anim(body, name), f, i, n, first = 1;
	const mii_cue *cs[8];

	printf("cues %s:", name);
	for (f = 0; f < to; ++f) {
		n = mii_anim_cues(body, anim, (float) f, (float) (f + 1), cs, 8);
		for (i = 0; i < n; ++i) {
			printf("%s %d %s", first ? "" : ",", f, kinds[cs[i]->kind]);
			if (cs[i]->effect)
				printf(" %s", cs[i]->effect);
			first = 0;
		}
	}
	printf("\n");
}

/* miidraw_host --anim: the Mii Channel's timing (drawing 2.1.0) on a body
 * built by hand, its animations only names, lengths and loop flags (no
 * file): the fade, speeds and rates, the cues, the face modes and a long
 * run of the blinking and talking face from a fixed seed. */
static int anim_timing(void) {
	static mii_body body;
	const mii_cue *cs[2];
	mii_face face, again;
	int i, f, walk, run, wait, n, shut, open, runs, len, gap, last, pauses;
	float sum_len, sum_gap, from, to;

	channel_anims(&body);   /* channel_anims.h */
	walk = 1 + mii_body_anim(&body, "bodyWalk");
	run = 1 + mii_body_anim(&body, "bodyRun");
	wait = 1 + mii_body_anim(&body, "bodyWait");

	/* The fade: from_weight a frame at a time, half a frame on, and the
	 * eased one halfway. */
	printf("fade:");
	for (f = 0; f <= 11; ++f)
		printf(" %.3f", mii_fade_weight(f / 60.0f));
	printf(", half a frame %.3f, smooth half %.3f\n", mii_fade_weight(0.5f / 60), mii_fade_smooth(0.2f, 0.4f));

	printf("speed: 0 %.3f, 64 %.3f, 127 %.3f\n", mii_anim_speed(0), mii_anim_speed(64), mii_anim_speed(127));
	printf("rate at 0.5: Walk %.3f, Run %.3f, Run slow %.3f, Wait %.3f, Greeting %.3f, none %.3f\n",
		   mii_anim_rate(&body, walk, 0.5f, 0), mii_anim_rate(&body, run, 0.5f, 0),
		   mii_anim_rate(&body, run, 0.5f, 1), mii_anim_rate(&body, wait, 0.5f, 0),
		   mii_anim_rate(&body, 1 + mii_body_anim(&body, "bodyGreeting"), 0.5f, 0),
		   mii_anim_rate(NULL, walk, 0.5f, 0));

	print_cues(&body, "bodyWalk", 80);
	print_cues(&body, "bodyRun", 80);
	print_cues(&body, "bodySlap_00", 200);
	print_cues(&body, "bodySlap_03", 200);
	print_cues(&body, "bodyGetDown", 60);
	print_cues(&body, "bodySlip_00", 60);
	print_cues(&body, "bodysnart_01", 60);
	print_cues(&body, "bodyGreeting", 200);
	print_cues(&body, "bodyTalk", 1);
	/* The edges (from <= frame < to), a short out, and Walk met at its
	 * rate in uneven steps: each step once, as in one call. */
	n = 0;
	for (from = 0, to = 0.7f; from < 400; from = to, to += 1.45f * 0.681f)
		n += mii_anim_cues(&body, walk, from, to, NULL, 0);
	i = mii_anim_cues(&body, walk, 0, 80, cs, 2);
	printf("cue edges: at 13 %d, before 13 %d, to 13 %d, out of 2 %d (%.0f %.0f), stepped %d of %d\n",
		   mii_anim_cues(&body, walk, 13, 13.5f, NULL, 0), mii_anim_cues(&body, walk, 12, 13, NULL, 0),
		   mii_anim_cues(&body, walk, 12, 13.01f, NULL, 0), i, cs[0]->frame, cs[1]->frame, n,
		   mii_anim_cues(&body, walk, 0, from, NULL, 0));
	/* mii_anim_cues_from: Run (40 frames, a loop) going on from 30; begun
	 * again by the app, its frame back to 2.64 a frame later (from a frame
	 * before it: no cue; 59eac4e's lap back, from 30 - 40, gave last time
	 * round's step at 35); bodyTalk new at frame 0.5 (its mark at 0 comes);
	 * bodyGreeting, a one-shot, begun again. */
	from = mii_anim_cues_from(run, 30, run, 2.64f, 1);
	to = mii_anim_cues_from(run, 75, 1 + mii_body_anim(&body, "bodyTalk"), 0.5f, 1);
	printf("cues from: on %.2f, run again %.2f with %d cues (lap back %d), new Talk %.2f with %d, "
		   "Greeting again %.2f\n",
		   mii_anim_cues_from(run, 30, run, 31, 1), from, mii_anim_cues(&body, run, from, 2.64f, NULL, 0),
		   mii_anim_cues(&body, run, 30 - 40, 2.64f, NULL, 0), to,
		   mii_anim_cues(&body, 1 + mii_body_anim(&body, "bodyTalk"), to, 0.5f, NULL, 0),
		   mii_anim_cues_from(1 + mii_body_anim(&body, "bodyGreeting"), 90,
							  1 + mii_body_anim(&body, "bodyGreeting"), 1, 1));

	/* The face mode for each animation, and on an Empty body. */
	printf("face modes:");
	for (i = 0; i < body.nanims; ++i)
		printf(" %s %d", body.anim[i].name + 4, mii_anim_face(&body, i + 1));
	printf(", none %d", mii_anim_face(&body, 0));
	body.empty = 1;
	printf(", empty Wait %d Talk %d, empty Wait rate %.3f\n", mii_anim_face(&body, wait),
		   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodyTalk")), mii_anim_rate(&body, wait, 0.5f, 0));
	body.empty = 0;

	/* Blinking, seed 1, 6000 frames (100 s): how many blinks, how far
	 * apart, how long. */
	memset(&face, 0, sizeof(face));
	face.seed = 1;
	mii_face_mode(&face, MII_FACE_BLINKING);
	again = face;
	runs = 0, len = 0, sum_len = 0, sum_gap = 0, last = -1, shut = 0;
	for (f = 0; f < 6000; ++f) {
		int e = mii_face_step(&face, 1);

		if (e == MII_EXPR_BLINK) {
			if (!shut) {
				if (last >= 0)
					sum_gap += f - last;
				last = f;
				++runs;
			}
			++len;
			shut = 1;
		} else {
			if (shut)
				sum_len += len;
			len = 0;
			shut = 0;
		}
		if (e != MII_EXPR_BLINK && e != MII_EXPR_NORMAL)
			printf("blink: face %d\n", e);
	}
	printf("blink: %d blinks, gap %.1f, length %.1f", runs, runs > 1 ? sum_gap / (runs - 1) : 0,
		   runs ? sum_len / runs : 0);
	/* The same seed, the same face; KEEP and the same mode leave it. */
	for (f = 0; f < 6000; ++f)
		mii_face_step(&again, 1);
	mii_face_mode(&again, MII_FACE_KEEP);
	mii_face_mode(&again, MII_FACE_BLINKING);
	printf(", same seed %d, kept %d\n", again.phase == face.phase && again.seed == face.seed,
		   again.mode == MII_FACE_BLINKING);

	/* Talking, seed 1, 6000 frames: the mouth's openings, how long open
	 * and shut, and the pauses (shut more than 60 frames). */
	memset(&face, 0, sizeof(face));
	face.seed = 1;
	mii_face_mode(&face, MII_FACE_TALKING);
	open = 0, runs = 0, len = 0, sum_len = 0, sum_gap = 0, pauses = 0, shut = 0, gap = 0;
	for (f = 0; f < 6000; ++f) {
		int e = mii_face_step(&face, 1);

		if (e == MII_EXPR_OPEN_MOUTH) {
			if (!open) {
				++runs;
				sum_gap += gap;
				pauses += gap > 60;
				shut += gap > 0;
			}
			gap = 0;
			++len;
			open = 1;
		} else {
			if (open)
				sum_len += len;
			len = 0;
			open = 0;
			++gap;
		}
	}
	printf("talk: %d openings, open %.1f, shut %.1f, pauses %d\n", runs, runs ? sum_len / runs : 0,
		   shut ? sum_gap / shut : 0, pauses);

	/* Two frames a step: the phase twice as far, as fast in time. */
	memset(&face, 0, sizeof(face));
	face.seed = 1;
	mii_face_mode(&face, MII_FACE_BLINKING);
	for (f = 0, runs = 0, shut = 0; f < 3000; ++f) {
		int e = mii_face_step(&face, 2);

		runs += e == MII_EXPR_BLINK && !shut;
		shut = e == MII_EXPR_BLINK;
	}
	memset(&face, 0, sizeof(face));
	mii_face_mode(&face, MII_FACE_EYES_SHUT);
	n = mii_face_step(&face, 1);
	mii_face_mode(&face, MII_FACE_NORMAL);
	printf("blink at 2 frames a step: %d blinks in 3000 steps; eyes shut %d, normal %d, null %d\n", runs, n,
		   mii_face_step(&face, 1), mii_face_step(NULL, 1));

	/* The face's constants, each on its own: where 2000 blinks and talks
	 * start (whole frames, lowest and highest), the mouth at phase 67.99
	 * and 68 (a step of 0 frames moves nothing), and where 2000 talks past
	 * 75 go back to (0, 60 or anything else). */
	{
		float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
		int to0 = 0, to60 = 0, other = 0, m, shut_at, open_at;

		memset(&face, 0, sizeof(face));
		face.seed = 1;
		for (f = 0; f < 4000; ++f) {
			m = f & 1;
			face.mode = MII_FACE_NORMAL;
			mii_face_mode(&face, m ? MII_FACE_TALKING : MII_FACE_BLINKING);
			if (face.phase < lo[m]) lo[m] = face.phase;
			if (face.phase > hi[m]) hi[m] = face.phase;
		}
		face.mode = MII_FACE_TALKING;
		face.phase = 67.99f;
		shut_at = mii_face_step(&face, 0);
		face.phase = 68;
		open_at = mii_face_step(&face, 0);
		for (f = 0; f < 2000; ++f) {
			face.phase = 75.5f;
			mii_face_step(&face, 0);
			if (face.phase == 0)
				++to0;
			else if (face.phase == 60)
				++to60;
			else
				++other;
		}
		printf("face starts: blink %d to %d, talk %d to %d; mouth at 67.99 %d, at 68 %d; "
			   "talk back to 0 %d, 60 %d, other %d\n", (int) floorf(lo[0]), (int) floorf(hi[0]),
			   (int) floorf(lo[1]), (int) floorf(hi[1]), shut_at, open_at, to0, to60, other);
	}
	return 0;
}

int main(int argc, char **argv) {
	const char *dir = argv[argc - 1];
	mii_res res;
	mii_model md;
	mii m;
	char path[512];
	FILE *obj;
	int r, i, e, side, base = 1;

	if (argc == 5 && !strcmp(argv[1], "--fuzz"))
		return fuzz(argv[2], atol(argv[3]), (uint32_t) strtoul(argv[4], NULL, 0));
	if (argc == 3 && !strcmp(argv[1], "--attach"))
		return attach(argv[2]);
	if (argc == 3 && !strcmp(argv[1], "--read"))
		return read_art(argv[2]);
	if (argc == 2 && !strcmp(argv[1], "--anim"))
		return anim_timing();
	if (argc != 3 && argc != 5 && !(argc == 8 && !strcmp(argv[2], "-d"))) {
		fprintf(stderr, "usage: miidraw_host RES [DB SLOT | -d SEX HEIGHT BUILD FAV] OUTDIR\n");
		return 2;
	}
	if ((r = mii_res_load(&res, argv[1])) < 0) {
		printf("res: %s\n", mii_strerror(r));
		return 1;
	}
	printf("res: version %#x, %u bytes\n", (unsigned) res.version, (unsigned) res.size);
	if (argc == 8) {   /* a default Mii: sex (0 male, 1 female), height, build, favourite colour */
		mii_default(&m, atoi(argv[3]));
		m.height = (uint8_t) atoi(argv[4]);
		m.build = (uint8_t) atoi(argv[5]);
		m.fav_color = (uint8_t) atoi(argv[6]);
	} else if (argc == 5) {
		FILE *f = fopen(argv[2], "rb");
		static uint8_t buf[MII_DB_FILE_SIZE];
		mii_db db;
		size_t n;

		if (!f) {
			printf("db: cannot open\n");
			return 1;
		}
		n = fread(buf, 1, sizeof(buf), f);
		fclose(f);
		if ((r = mii_db_attach(&db, buf, n)) < 0 || (r = mii_db_get(&db, atoi(argv[3]), &m)) < 0) {
			printf("db: %s\n", mii_strerror(r));
			return 1;
		}
	} else {
		mii_default(&m, MII_MALE);
	}
	if ((r = mii_model_make(&res, &m, 128, &md)) < 0) {
		printf("model: %s\n", mii_strerror(r));
		return 1;
	}
	if (getenv("MII_VIEW")) {   /* "aspect margin head_only": mii_view's matrices, mii_pixels_tall */
		float aspect = 0, margin = 0, top, half;
		int head_only = 0, k;
		mii_pose pose;
		Mtx44 proj;
		Mtx view, place = { { 2, 0, 0, 30 }, { 0, 2, 0, 0 }, { 0, 0, 2, -500 } };

		if (sscanf(getenv("MII_VIEW"), "%f %f %d", &aspect, &margin, &head_only) != 3)
			return 2;
		memset(&pose, 0, sizeof(pose));
		pose.head_only = head_only;
		r = mii_view(&md, &pose, aspect, margin, MII_VIEW_FOVY, proj, view);
		mii_model_bounds(&md, head_only, &top, &half);
		printf("view %d bounds %.9g %.9g\n", r, top, half);
		for (k = 0; k < 4; ++k)
			printf("proj %.9g %.9g %.9g %.9g\n", proj[k][0], proj[k][1], proj[k][2], proj[k][3]);
		for (k = 0; k < 3; ++k)
			printf("view %.9g %.9g %.9g %.9g\n", view[k][0], view[k][1], view[k][2], view[k][3]);
		printf("tall %.9g placed %.9g\n", mii_pixels_tall(&md, view, NULL, proj, 480),
			   mii_pixels_tall(&md, view, place, proj, 480));
		/* mii_face_pixels and mii_mask_size_for at a Mii 100 px tall and on. */
		printf("face %.9g sizes", mii_face_pixels(&md, 100));
		for (k = 25; k <= 3200; k *= 2)
			printf(" %d", mii_mask_size_for(&md, (float) k));
		printf("\n");
		mii_model_free(&md);
		mii_res_free(&res);
		return 0;
	}
	for (e = 0; e < MII_EXPR_COUNT; ++e)
		write_tex(dir, "mask", e, &md.mask[e]);
	/* The shapes' textures as RFL_Res.dat holds them (the Wii keeps them in
	 * that format, mii_tex_size bytes), and a face's. */
	for (i = 0; i < MII_TEX_COUNT + 1; ++i) {
		const mii_tex *t = i < MII_TEX_COUNT ? &md.tex[i] : &md.mask[MII_EXPR_NORMAL];

		if (t->rgba)
			printf("tex %d: fmt %d %dx%d wrap %d/%d levels %d bytes %u\n", i, t->fmt, t->w, t->h, t->wrap_s,
				   t->wrap_t, t->levels, (unsigned) mii_tex_size(t));
	}
	{   /* mii_tex_size: each format RFL uses (I4, I8, IA4, IA8, RGB5A3),
		 * whole tiles, at sizes off a tile and with smaller levels. */
		static const int sizes[][3] = { { 8, 8, 1 }, { 7, 5, 1 }, { 16, 16, 1 }, { 128, 128, 3 }, { 64, 32, 2 } };
		static const int fmts[] = { 0, 1, 2, 3, 5, 4 };
		unsigned s, f;

		printf("texsize:");
		for (f = 0; f < sizeof(fmts) / sizeof(fmts[0]); ++f)
			for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
				mii_tex t;

				memset(&t, 0, sizeof(t));
				t.fmt = fmts[f];
				t.w = sizes[s][0];
				t.h = sizes[s][1];
				t.levels = sizes[s][2];
				printf(" %d/%dx%dx%d=%u", t.fmt, t.w, t.h, t.levels, (unsigned) mii_tex_size(&t));
			}
		printf("; rgb5a3 %u %u\n", (unsigned) mii_tex_rgb5a3_size(128, 128, 1),
			   (unsigned) mii_tex_rgb5a3_size(128, 128, 3));
	}
	{   /* The packed meshes give back the floats; RGB5A3 the faces' texels, to its bits. */
		float pe = 0, ne = 0, se = 0;
		long corners = 0, verts = 0;
		int te = 0, ae = 0;

		for (i = 0; i < MII_PARTS; ++i) {
			const mii_mesh *p = &md.part[i];
			const int16_t *pos = (const int16_t *) p->pack, *st = (const int16_t *) (p->pack + p->pack_st);
			const int16_t *nrm = (const int16_t *) (p->pack + p->pack_nrm);
			int k, j;

			corners += p->count;
			verts += p->nverts;
			for (k = 0; k < p->count; ++k) {
				const float *v = p->v + 8 * k;
				int x = p->idx[k];

				for (j = 0; j < 3; ++j) {
					float d = fabsf(pos[3 * x + j] / (float) (1 << p->pos_frac) - v[j]);
					float n = fabsf(nrm[3 * x + j] / 16384.0f - v[3 + j]);   /* s16, 14 fraction bits */

					pe = d > pe ? d : pe;
					ne = n > ne ? n : ne;
				}
				for (j = 0; j < 2; ++j) {
					float d = fabsf(st[2 * x + j] / (float) (1 << p->st_frac) - v[6 + j]);

					se = d > se ? d : se;
				}
			}
		}
		for (i = 0; i < MII_EXPR_COUNT; ++i) {
			const mii_tex *t = &md.mask[i];
			uint8_t *g;
			int x, y;

			if (!t->rgba)
				continue;
			g = malloc(mii_tex_size(t));
			mii_tex_rgb5a3(t, g);
			for (y = 0; y < t->h; ++y)
				for (x = 0; x < t->w; ++x) {
					const uint8_t *q = g + 32 * ((y / 4) * ((t->w + 3) / 4) + x / 4) + 2 * (4 * (y % 4) + x % 4);
					const uint8_t *p = t->rgba + 4 * (y * t->w + x);
					int v = q[0] << 8 | q[1], c[4], k;

					if (v & 0x8000) {
						c[0] = (v >> 10 & 31) * 255 / 31;
						c[1] = (v >> 5 & 31) * 255 / 31;
						c[2] = (v & 31) * 255 / 31;
						c[3] = 255;
					} else {
						c[0] = (v >> 8 & 15) * 17;
						c[1] = (v >> 4 & 15) * 17;
						c[2] = (v & 15) * 17;
						c[3] = (v >> 12 & 7) * 255 / 7;
					}
					for (k = 0; k < 3; ++k)
						if (p[3] && abs(c[k] - p[k]) > te)
							te = abs(c[k] - p[k]);   /* colour where there is any */
					if (abs(c[3] - p[3]) > ae)
						ae = abs(c[3] - p[3]);
				}
			free(g);
		}
		printf("pack: %ld corners, %ld vertices; largest error: position %.4f, normal %.4f, "
			   "coordinate %.5f; rgb5a3 colour %d, alpha %d\n", corners, verts, pe, ne, se, te, ae);
	}
	{   /* Coarser heads (mii_model_opts.lods): each level's corners name the
		 * part's own vertices, fewer triangles a level, the levels in the cache's
		 * copy too. */
		mii_model_opts o = { 64, 0, NULL, MII_HEAD_LODS, 0 };
		mii_model lm;
		int tris[MII_HEAD_LODS + 1] = { 0 }, bad = 0, l;

		if ((r = mii_model_build(&res, &m, &o, &lm)) < 0) {
			printf("model (lods): %s\n", mii_strerror(r));
			return 1;
		}
		for (i = 0; i < MII_HEAD_PARTS; ++i) {
			const mii_mesh *p = &lm.part[i];

			tris[0] += p->count / 3;
			bad += p->count && p->lods != MII_HEAD_LODS;
			for (l = 0; l < p->lods; ++l) {
				int c;

				tris[l + 1] += p->lod_count[l] / 3;
				bad += p->lod_count[l] % 3 != 0 || p->lod_count[l] > (l ? p->lod_count[l - 1] : p->count);
				for (c = 0; c < p->lod_count[l]; ++c)
					bad += p->idx[p->lod_first[l] + c] >= p->nverts;
			}
		}
		printf("headlod: %d %d %d %d %d triangles, %d bad\n", tris[0], tris[1], tris[2], tris[3], tris[4], bad);
		{   /* Strips (mii_strips) give back every triangle, the same way round, once. */
			long in = 0, sent = 0, wrong = 0;

			for (i = 0; i < MII_HEAD_PARTS; ++i)
				for (l = 0; l <= lm.part[i].lods; ++l) {
					const mii_mesh *p = &lm.part[i];
					const uint16_t *t = l ? p->idx + p->lod_first[l - 1] : p->idx;
					int n = (l ? p->lod_count[l - 1] : p->count) / 3, ns, s, k, at = 0;
					uint16_t *out = malloc(sizeof(uint16_t) * 3 * (n + 1)), *lens = malloc(sizeof(uint16_t) * (n + 1));
					int *seen = calloc(n + 1, sizeof(int));

					if (!n)
						goto next_level;
					ns = mii_strips(t, n, out, lens);
					in += n;
					for (s = 0; s < ns; ++s) {
						for (k = 0; k + 2 < lens[s]; ++k) {
							int a = out[at + k], b = out[at + k + 1], c = out[at + k + 2], j, hit = -1;

							if (k % 2) {
								int x = a;

								a = b;
								b = x;
							}
							for (j = 0; j < n && hit < 0; ++j)
								if (!seen[j] && ((t[3 * j] == a && t[3 * j + 1] == b && t[3 * j + 2] == c) ||
												 (t[3 * j + 1] == a && t[3 * j + 2] == b && t[3 * j] == c) ||
												 (t[3 * j + 2] == a && t[3 * j] == b && t[3 * j + 1] == c)))
									hit = j;
							if (hit < 0)
								++wrong;
							else
								seen[hit] = 1;
						}
						sent += lens[s];
						at += lens[s];
					}
					for (k = 0; k < n; ++k)
						wrong += !seen[k];
				next_level:
					free(out);
					free(lens);
					free(seen);
				}
			printf("strips: %ld triangles sent as %ld vertices (%ld as triangles), %ld wrong\n", in, sent, 3 * in,
				   wrong);
		}
		mii_model_free(&lm);
	}
	{   /* The skin: the forehead, the nose and the faceline (under its
		 * make-up) take one konstant, the skin's colour at full precision, for
		 * every skin colour (RFLDrawOpaCore's cFacelineColor). */
		int c, same = 0;

		printf("skin:");
		for (c = 0; c < 6; ++c) {
			mii sk = m;
			mii_model sm;
			uint32_t k;

			sk.face_color = (uint8_t) c;
			if (mii_model_make(&res, &sk, 32, &sm) < 0)
				return 1;
			k = sm.part[MII_PART_FACELINE].color;
			same += sm.part[MII_PART_FOREHEAD].color == k && sm.part[MII_PART_NOSE].color == k;
			printf(" %08x", (unsigned) k);
			mii_model_free(&sm);
		}
		printf("; %d of 6 one konstant\n", same);
	}
	{   /* The other konstants: the cap's the favourite colour, the glasses'
		 * their colour, the hair's and beard's their colours. */
		mii g = m;
		mii_model gm;

		g.fav_color = 3;
		g.glass_type = 1;
		g.glass_color = 2;
		g.hair_color = 4;
		g.beard_type = 1;
		g.beard_color = 5;
		if (mii_model_make(&res, &g, 32, &gm) < 0)
			return 1;
		printf("konst: cap %08x glass %08x hair %08x beard %08x\n", (unsigned) gm.part[MII_PART_CAP].color,
			   (unsigned) gm.part[MII_PART_GLASS].color, (unsigned) gm.part[MII_PART_HAIR].color,
			   (unsigned) gm.part[MII_PART_BEARD].color);
		mii_model_free(&gm);
	}
	{   /* mii_model_opts: only the expressions asked for (and the normal one), at 32 px */
		mii_model_opts o = { 32, MII_EXPR_BIT(MII_EXPR_BLINK), NULL, 0, 0 };
		mii_model few;
		unsigned built = 0;

		if ((r = mii_model_build(&res, &m, &o, &few)) < 0) {
			printf("model (opts): %s\n", mii_strerror(r));
			return 1;
		}
		for (e = 0; e < MII_EXPR_COUNT; ++e)
			if (few.mask[e].rgba)
				built |= 1u << e;
		printf("opts: expressions %#x, %d px\n", built, few.mask[MII_EXPR_NORMAL].w);
		mii_model_free(&few);
	}
	{   /* A face's levels, as RFL makes them: down to 32 px, each drawn afresh
		 * at its own size, so level l of a 256 px face is the 256 >> l px face
		 * itself, byte for byte. */
		static const int sides[] = { 256, 128, 64, 32 };
		mii_model_opts o = { 256, MII_EXPR_BIT(MII_EXPR_SMILE), NULL, 0, 0 };
		mii_model lv;
		uint8_t *big = NULL;
		size_t at = 0;
		int s, diff = 0;

		if ((r = mii_model_build(&res, &m, &o, &lv)) < 0) {
			printf("model (levels): %s\n", mii_strerror(r));
			return 1;
		}
		printf("masklevels:");
		for (s = 0; s < 4; ++s) {
			const mii_tex *t = &lv.mask[MII_EXPR_SMILE];

			if (s && mii_model_set_mask_size(&lv, &res, sides[s]) < 0) {
				printf(" set_mask_size %d failed\n", sides[s]);
				return 1;
			}
			printf(" %d=%d/%u", t->w, t->levels, (unsigned) mii_tex_size(t));
			if (!s) {   /* keep the 256 px face's levels */
				big = malloc((size_t) mii_tex_size(t) * 2);   /* RGBA: twice RGB5A3's bytes */
				if (!big)
					return 1;
				memcpy(big, t->rgba, (size_t) mii_tex_size(t) * 2);
				at = (size_t) t->w * t->h * 4;
				continue;
			}
			diff += memcmp(big + at, t->rgba, (size_t) t->w * t->h * 4) != 0;   /* this size against level s */
			at += (size_t) t->w * t->h * 4;
		}
		printf("; %d levels differ\n", diff);
		free(big);
		mii_model_free(&lv);
	}
	{   /* A cache: two of the same Mii share every part; the last one out frees them.
		 * mii_model_set_mask_size: the faces rebuilt at another size, still shared. */
		mii_model_opts o = { 128, MII_EXPR_BIT(MII_EXPR_SMILE), NULL, MII_HEAD_LODS, 0 };   /* the second takes the first's parts whole, levels and all */
		mii_model a, b;
		int same = 0, parts = 0, entries[4], users[4];
		uint32_t bytes[4];

		o.cache = mii_cache_new();
		if (!o.cache || mii_model_build(&res, &m, &o, &a) < 0 || mii_model_build(&res, &m, &o, &b) < 0) {
			printf("cache: did not build\n");
			return 1;
		}
		for (i = 0; i < MII_PARTS; ++i)
			if (a.part[i].count) {
				++parts;
				same += a.part[i].pack == b.part[i].pack && a.part[i].idx == b.part[i].idx &&
						(i >= MII_HEAD_PARTS || (a.part[i].lods == MII_HEAD_LODS && b.part[i].lods == MII_HEAD_LODS &&
												  !memcmp(a.part[i].lod_count, b.part[i].lod_count, sizeof(a.part[i].lod_count))));
			}
		same += a.mask[MII_EXPR_SMILE].rgba == b.mask[MII_EXPR_SMILE].rgba;
		mii_cache_stats(o.cache, &entries[0], &bytes[0], &users[0]);
		r = mii_model_set_mask_size(&a, &res, 32);
		mii_cache_stats(o.cache, &entries[1], &bytes[1], &users[1]);
		if (r < 0 || mii_model_set_mask_size(&b, &res, 32) < 0) {
			printf("cache: set_mask_size %d\n", r);
			return 1;
		}
		mii_cache_stats(o.cache, &entries[2], &bytes[2], &users[2]);
		mii_model_free(&a);
		mii_model_free(&b);
		mii_cache_stats(o.cache, &entries[3], &bytes[3], &users[3]);
		mii_cache_free(o.cache);
		printf("cache: %d of %d parts and the face shared; entries %d %d %d %d, users %d %d %d %d; "
			   "bytes %u then %u at 32 px; faces %d px\n", same - 1, parts, entries[0], entries[1],
			   entries[2], entries[3], users[0], users[1], users[2], users[3], (unsigned) bytes[0],
			   (unsigned) bytes[2], 32);
	}
	for (i = 0; i < MII_TEX_COUNT; ++i)
		write_tex(dir, "tex", i, &md.tex[i]);
	snprintf(path, sizeof(path), "%s/mii.obj", dir);
	obj = fopen(path, "w");
	if (!obj) {
		printf("cannot write %s\n", path);
		return 1;
	}
	if (getenv("MII_BODY")) {
		static mii_body body;
		mii_pose pose;
		float rot[MII_BODY_BONES][3][3], pos[MII_BODY_BONES][3], hm[3][4];
		const float (*b)[3];
		int a, j, k;

		if ((r = mii_body_load(&body, getenv("MII_BODY"))) < 0) {
			printf("body: %s\n", mii_strerror(r));
			return 1;
		}
		printf("body: %d bones, %d skin vertices, %d + %d triangles, %d animations\n", body.nbones,
			   body.nverts, body.ntris[0], body.ntris[1], body.nanims);
		for (a = 0; a < body.nanims; ++a)
			printf("anim %s: %d frames%s\n", body.anim[a].name, body.anim[a].frames,
				   body.anim[a].loop ? ", loops" : "");
		{
			/* mii_anim_frame: Wait (loops) and Greeting (once) through 10 s. */
			static const float at[] = { 0, 1, 1.5f, 1.6f, 2.5f, 10 };
			static const char *names[] = { "bodyWait", "bodyGreeting" };

			for (a = 0; a < 2; ++a)
				for (j = 0; j < 6; ++j) {
					int done;
					float f = mii_anim_frame(&body, 1 + mii_body_anim(&body, names[a]), at[j], &done);

					printf("frame %s %.1f s: %.2f%s\n", names[a], at[j], f, done ? " done" : "");
				}
		}
		if ((r = mii_model_set_body(&md, &body)) < 0) {
			printf("set_body: %s\n", mii_strerror(r));
			return 1;
		}
		/* The Mii Channel's look (sdk/mii 1.4.0): its textures and shadow,
		 * and the shadow through animations that size it. */
		printf("look: env %dx%d, shadow %s %dx%d half %.1f rgb %d %d %d, ground %.2f\n", body.env.w, body.env.h,
			   body.shadow >= 0 ? body.bone[body.shadow].name : "none", body.shadow_tex.w, body.shadow_tex.h,
			   body.shadow_half, body.shadow_rgb[0], body.shadow_rgb[1], body.shadow_rgb[2], md.ground);
		{
			static const char *names[] = { "bodyWait", "bodyGetDown", "bodySlip_00", "bodySlap_00" };

			for (a = 0; a < 4; ++a) {
				int an = mii_body_anim(&body, names[a]), f, n = an >= 0 ? body.anim[an].frames : 0;
				float lo = 1e9f, hi = 0, ylo = 1e9f, yhi = -1e9f, sm[3][4];
				int none = 0;

				for (f = 0; f < n; ++f) {
					memset(&pose, 0, sizeof(pose));
					pose.anim = 1 + an;
					pose.frame = (float) f;
					if (!mii_body_shadow(&md, &pose, sm)) {
						++none;
						continue;
					}
					{
						float w = sqrtf(sm[0][0] * sm[0][0] + sm[1][0] * sm[1][0] + sm[2][0] * sm[2][0]);

						lo = w < lo ? w : lo;
						hi = w > hi ? w : hi;
						ylo = sm[1][3] < ylo ? sm[1][3] : ylo;
						yhi = sm[1][3] > yhi ? sm[1][3] : yhi;
					}
				}
				printf("shadow %s: %d frames, none %d, width %.1f to %.1f, y %.2f to %.2f\n", names[a], n, none,
					   lo, hi, ylo, yhi);
			}
		}
		{   /* The shadow under the feet at every height and build (sdk/mii
			 * 1.5.1): in Wait the lowest skinned vertex against the
			 * shadow's height, and in Wait and Walk the ankles' midpoint
			 * against its centre. Back to this Mii's own after. */
			static const char *names[] = { "bodyWait", "bodyWalk" };
			int h0 = md.m.height, b0 = md.m.build, ankle[2] = { -1, -1 }, sizes = 0;
			float dy = 0, dc = 0, sm[3][4];
			int hy = 0, by = 0, hc = 0, bc = 0, h, bd;

			for (j = 0; j < body.nbones; ++j)
				if (!strncmp(body.bone[j].name, "ankle", 5))
					ankle[ankle[0] >= 0] = j;
			for (h = 0; h <= 128 && ankle[1] >= 0; h += 8)
				for (bd = 0; bd <= 128; bd += 8) {
					md.m.height = (uint8_t) h;
					md.m.build = (uint8_t) bd;
					if (mii_model_set_body(&md, &body) < 0)
						continue;
					++sizes;
					for (a = 0; a < 2; ++a) {
						int an = mii_body_anim(&body, names[a]), f, n = an >= 0 ? body.anim[an].frames : 0;

						for (f = 0; f < n; f += 4) {
							float d, cx, cz, low = FLT_MAX;

							memset(&pose, 0, sizeof(pose));
							pose.anim = 1 + an;
							pose.frame = (float) f;
							if (!mii_body_shadow(&md, &pose, sm))
								continue;
							mii_body_pose(&md, &pose, rot, pos);
							cx = (pos[ankle[0]][0] + pos[ankle[1]][0]) / 2 - sm[0][3];
							cz = (pos[ankle[0]][2] + pos[ankle[1]][2]) / 2 - sm[2][3];
							if ((d = sqrtf(cx * cx + cz * cz)) > dc) {
								dc = d;
								hc = h;
								bc = bd;
							}
							if (a)
								continue;
							mii_body_skin(&md, &pose);
							for (k = 0; md.skin_pos && k < body.nverts; ++k)
								low = md.skin_pos[3 * k + 1] < low ? md.skin_pos[3 * k + 1] : low;
							if ((d = fabsf(sm[1][3] - low)) > dy) {
								dy = d;
								hy = h;
								by = bd;
							}
						}
					}
				}
			md.m.height = (uint8_t) h0;
			md.m.build = (uint8_t) b0;
			if ((r = mii_model_set_body(&md, &body)) < 0) {
				printf("set_body: %s\n", mii_strerror(r));
				return 1;
			}
			printf("shadow sizes: %d, y off %.2f at height %d build %d, centre off %.2f at height %d build %d\n",
				   sizes, dy, hy, by, dc, hc, bc);
		}
		{   /* Where effects go (mii_fx_place): the head bone (its X up the
			 * neck, Y out of the face) and the ground under the feet;
			 * the chin at the origin for an icon. */
			float at[3][4], g[3][4];

			memset(&pose, 0, sizeof(pose));
			mii_fx_place(&md, &pose, 1, at);
			mii_fx_place(&md, &pose, 0, g);
			printf("place: head %.1f %.1f %.1f, up %.2f %.2f %.2f, face %.2f %.2f %.2f, ground y %.1f\n",
				   at[0][3], at[1][3], at[2][3], at[0][0], at[1][0], at[2][0], at[0][1], at[1][1], at[2][1], g[1][3]);
			pose.head_only = 1;
			mii_fx_place(&md, &pose, 1, at);
			printf("place icon: head %.1f %.1f %.1f, face %.2f %.2f %.2f\n", at[0][3], at[1][3], at[2][3], at[0][1],
				   at[1][1], at[2][1]);
			if (getenv("MII_FX_DIR")) {
				/* The effects played there: where their particles are, a
				 * few frames on, from the chin (Wait's first frame: the
				 * face to +Z, the top of the head about 70 up). */
				static mii_fx fx;
				static mii_fx_state fs;
				static mii_fx_particle pt[MII_FX_PARTICLES];
				static const char *names[] = { "Nc_sneeze01", "Nc_talk01", "Nc_zzz01" };
				char e1[512], e2[512];
				int n2, q;

				snprintf(e1, sizeof(e1), "%s/effect_nigaoe.breff", getenv("MII_FX_DIR"));
				snprintf(e2, sizeof(e2), "%s/effect_nigaoe.breft", getenv("MII_FX_DIR"));
				if (mii_fx_load(&fx, e1, e2) < 0) {
					printf("fx: no files\n");
					return 1;
				}
				pose.head_only = 0;
				mii_fx_place(&md, &pose, 1, at);
				for (q = 0; q < 3; ++q) {
					float sum[3] = { 0, 0, 0 };
					int shown = 0;

					mii_fx_init(&fs, &fx, 1);
					mii_fx_play(&fs, mii_fx_find(&fx, names[q]), at);
					for (k = 0; k < (q == 2 ? 40 : 4); ++k)
						mii_fx_step(&fs, 1);
					n2 = mii_fx_particles(&fs, pt, MII_FX_PARTICLES);
					for (j = 0; j < n2; ++j)
						if (!pt[j].hidden) {
							for (k = 0; k < 3; ++k)
								sum[k] += pt[j].pos[k] - at[k][3];
							++shown;
						}
					printf("fx %s: %d shown, side %.0f, up %.0f, forward %.0f\n", names[q], shown,
						   shown ? sum[0] / shown : 0, shown ? sum[1] / shown : 0, shown ? sum[2] / shown : 0);
				}
				mii_fx_free(&fx);
			}
		}
		/* The Mii Channel's face modes for the animations (mii_anim_face). */
		printf("faces: Catnap_00 %d, Catnap_01 %d, Greeting %d, Talk %d, snart_00 %d, Slip_00 %d, none %d\n",
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodyCatnap_00")),
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodyCatnap_01")),
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodyGreeting")),
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodyTalk")),
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodysnart_00")),
			   mii_anim_face(&body, 1 + mii_body_anim(&body, "bodySlip_00")),
			   mii_anim_face(&body, 0));
		{   /* The body's pose memo: a frame posed again is found, and is the same. */
			static float r1[MII_BODY_BONES][3][3], p1[MII_BODY_BONES][3];
			int walk = 1 + mii_body_anim(&body, "bodyWalk"), f;

			memset(&pose, 0, sizeof(pose));
			pose.anim = walk;
			pose.frame = 10.5f;
			mii_body_pose(&md, &pose, r1, p1);
			for (f = 0; f < MII_POSE_MEMO - 1; ++f) {   /* fills all but the first */
				pose.frame = 20.0f + f;
				mii_body_pose(&md, &pose, rot, pos);
			}
			body.memo_hits = 0;
			pose.frame = 10.5f;
			mii_body_pose(&md, &pose, rot, pos);
			printf("memo: hits %u, same %d\n", (unsigned) body.memo_hits,
				   !memcmp(rot, r1, sizeof(float) * 9 * body.nbones) && !memcmp(pos, p1, sizeof(float) * 3 * body.nbones));
		}
		{   /* pose.reuse: the bones as the last draw left them (here set as
			 * draw_body sets them: each bone's rotation and position), the
			 * frame unread and the memo untouched; mii_fx_place on them. */
			static float r1[MII_BODY_BONES][3][3], p1[MII_BODY_BONES][3];
			float at1[3][4], at2[3][4];
			uint32_t calls;
			int f, c, same;

			memset(&pose, 0, sizeof(pose));
			pose.anim = 1 + mii_body_anim(&body, "bodyWalk");
			pose.frame = 10.5f;
			mii_body_pose(&md, &pose, r1, p1);
			mii_fx_place(&md, &pose, 1, at1);
			for (k = 0; k < body.nbones; ++k)
				for (f = 0; f < 3; ++f) {
					for (c = 0; c < 3; ++c)
						md.last_w[k][f][c] = r1[k][f][c];
					md.last_w[k][f][3] = p1[k][f];
				}
			md.posed = 1;
			calls = body.memo_hits + body.memo_misses;
			pose.frame = 40;
			pose.reuse = 1;
			mii_body_pose(&md, &pose, rot, pos);
			mii_fx_place(&md, &pose, 1, at2);
			same = !memcmp(rot, r1, sizeof(float) * 9 * body.nbones) &&
				   !memcmp(pos, p1, sizeof(float) * 3 * body.nbones);
			printf("reuse: same %d, place same %d, memo calls %u", same, !memcmp(at1, at2, sizeof(at1)),
				   (unsigned) (body.memo_hits + body.memo_misses - calls));
			md.posed = 0;   /* never drawn: the fields */
			mii_body_pose(&md, &pose, rot, pos);
			printf(", undrawn same %d\n", !memcmp(rot, r1, sizeof(float) * 9 * body.nbones) &&
										   !memcmp(pos, p1, sizeof(float) * 3 * body.nbones));
		}
		{   /* mii_fx_place_in: the Mii's place times its own; NULL as
			 * mii_fx_place. The place: turned a quarter about Y, moved. */
			const float place[3][4] = { { 0, 0, 1, 100 }, { 0, 1, 0, 5 }, { -1, 0, 0, -50 } };
			float own[3][4], in[3][4], none[3][4];

			memset(&pose, 0, sizeof(pose));
			mii_fx_place(&md, &pose, 1, own);
			mii_fx_place_in(&md, &pose, 1, place, in);
			mii_fx_place_in(&md, &pose, 1, NULL, none);
			printf("place in: own %.2f %.2f %.2f, placed %.2f %.2f %.2f, face %.2f %.2f %.2f, null same %d\n",
				   own[0][3], own[1][3], own[2][3], in[0][3], in[1][3], in[2][3], in[0][1], in[1][1], in[2][1],
				   !memcmp(own, none, sizeof(own)));
		}
		if (getenv("MII_LOD")) {
			/* Levels of detail: each level's lists are the object's own matrix
			 * loads, then one run of triangles whose every corner is, byte for
			 * byte, a vertex of the object's own list; fewer triangles each
			 * level. */
			int l;

			if ((r = mii_body_make_lods(&body, NULL, 0)) < 0) {
				printf("lods: %s\n", mii_strerror(r));
				return 1;
			}
			printf("lod 0: %d triangles\n", body.full_tris);
			for (l = 0; l < body.nlods; ++l) {
				int bad = 0, tris = 0;
				long sent = 0;

				for (k = 0; k < body.nobjs; ++k) {
					const mii_body_obj *o = &body.obj[k];
					const uint8_t *d = body.lod[l].dl[k];
					uint32_t at = 0, size = body.lod[l].dl_size[k];
					int tm = 0, vs;

					for (j = 1; j <= 8; ++j)
						tm += o->vcd >> j & 1;
					vs = 1 + tm + ((o->vcd >> 9 & 3) == 2 ? 1 : 2) + ((o->vcd >> 11 & 3) == 2 ? 1 : 2);
					if (!d || size % 32 || memcmp(d, o->dl, 5)) {
						++bad;
						continue;
					}
					/* Each primitive (strips, 0x99, or triangles, 0x91) after
					 * the run's loads: every vertex one of the object's own. */
					while (at < size && !bad) {
						int op = d[at], n, c;

						if (!op) {
							++at;
							continue;
						}
						if (op == 0x20 || op == 0x28 || op == 0x30) {
							at += 5;
							continue;
						}
						if (op != 0x99 && op != 0x91) {
							++bad;
							break;
						}
						n = d[at + 1] << 8 | d[at + 2];
						if (at + 3 + (uint32_t) n * vs > size || (op == 0x91 && n % 3) || n < 3) {
							++bad;
							break;
						}
						tris += op == 0x99 ? n - 2 : n / 3;
						sent += n;
						for (c = 0; c < n && !bad; ++c) {
							const uint8_t *v = d + at + 3 + c * vs;
							uint32_t b;
							int found = 0;

							for (b = 0; b < o->dl_size && !found;) {   /* the object's own vertices */
								int m, cnt;

								if (!o->dl[b]) {
									++b;
									continue;
								}
								if (o->dl[b] == 0x20 || o->dl[b] == 0x28 || o->dl[b] == 0x30) {
									b += 5;
									continue;
								}
								cnt = o->dl[b + 1] << 8 | o->dl[b + 2];
								for (m = 0; m < cnt && !found; ++m)
									found = !memcmp(o->dl + b + 3 + m * vs, v, vs);
								b += 3 + (uint32_t) cnt * vs;
							}
							bad += !found;
						}
						at += 3 + (uint32_t) n * vs;
					}
				}
				bad += tris != body.lod[l].tris;
				printf("lod %d: %d triangles, %ld vertices sent, moved at most %.2f, %d bad\n", l + 1,
					   body.lod[l].tris, sent, body.lod[l].err, bad);
			}
			return 0;
		}
		if (getenv("MII_FADE")) {
			/* Cross-fades (mii_pose.from_*): a pose faded into itself is
			 * unchanged (the quaternion round trip), weight 1 is the
			 * animation before alone, and a fade's steps are small. */
			static float ref[2048 * 3], prev[2048 * 3];
			int wait = 1 + mii_body_anim(&body, "bodyWait"), greet = 1 + mii_body_anim(&body, "bodyGreeting");
			float self = 0, whole = 0, step = 0;
			int f, s, n = 3 * body.nverts < 2048 * 3 ? 3 * body.nverts : 2048 * 3;

			for (f = 0; f < 200; f += 7) {
				memset(&pose, 0, sizeof(pose));
				pose.anim = greet;
				pose.frame = f;
				mii_body_skin(&md, &pose);
				memcpy(ref, md.skin_pos, sizeof(float) * n);
				pose.from_anim = greet;
				pose.from_frame = f;
				pose.from_weight = 0.5f;
				mii_body_skin(&md, &pose);
				for (i = 0; i < n; ++i)
					if (fabsf(md.skin_pos[i] - ref[i]) > self)
						self = fabsf(md.skin_pos[i] - ref[i]);
				memset(&pose, 0, sizeof(pose));
				pose.anim = wait;
				pose.frame = 3 * f;
				mii_body_skin(&md, &pose);
				memcpy(ref, md.skin_pos, sizeof(float) * n);
				pose.anim = greet;
				pose.frame = f;
				pose.from_anim = wait;
				pose.from_frame = 3 * f;
				pose.from_weight = 1;
				mii_body_skin(&md, &pose);
				for (i = 0; i < n; ++i)
					if (fabsf(md.skin_pos[i] - ref[i]) > whole)
						whole = fabsf(md.skin_pos[i] - ref[i]);
				/* The fade itself, in 60 steps of the weight. */
				for (s = 0; s <= 60; ++s) {
					pose.from_weight = mii_fade_smooth(s / 240.0f, 0.25f);
					mii_body_skin(&md, &pose);
					for (i = 0; s && i < n; ++i)
						if (fabsf(md.skin_pos[i] - prev[i]) > step)
							step = fabsf(md.skin_pos[i] - prev[i]);
					memcpy(prev, md.skin_pos, sizeof(float) * n);
				}
			}
			printf("fade: self %.5f, whole %.5f, largest step %.3f\n", self, whole, step);
			{
				/* HBC's way out of the wave, at 60 frames a second: Wait
				 * fading in over the Mii Channel's 10 frames from
				 * Greeting's last frame, held or played on (and wrapping),
				 * against Wait's own motion. */
				int last = body.anim[greet - 1].frames - 1, mode, w0;
				float most[3] = { 0, 0, 0 };

				for (w0 = 0; w0 < 120; w0 += 10)
					for (mode = 0; mode < 3; ++mode)
						for (s = 0; s <= 30; ++s) {
							memset(&pose, 0, sizeof(pose));
							pose.anim = wait;
							pose.frame = (float) (w0 + s);
							if (mode) {
								pose.from_anim = greet;
								pose.from_frame = mode == 1 ? (float) last : (float) (last + s);
								pose.from_weight = mii_fade_weight(s / 60.0f);
							}
							mii_body_skin(&md, &pose);
							for (i = 0; s && i < n; ++i)
								if (fabsf(md.skin_pos[i] - prev[i]) > most[mode])
									most[mode] = fabsf(md.skin_pos[i] - prev[i]);
							memcpy(prev, md.skin_pos, sizeof(float) * n);
						}
				printf("out of the wave: largest frame step: wait alone %.3f, held %.3f, played on %.3f\n",
					   most[0], most[1], most[2]);
			}
			return 0;
		}
		if (getenv("MII_PALETTE")) {
			/* The GPU's way (docs/plans/mii-sdk-2.md, step 1): each vertex through its bone's
			 * palette matrices, against the CPU reference, mii_body_skin.
			 * Positions must match; normals point the same way (the GPU's
			 * leave out the scale's inverse). And every primitive of every
			 * object's list rewritten to GX_VTXFMT1. */
			static float pm[MII_BODY_BONES][3][4], nm[MII_BODY_BONES][3][3];
			float worst = 0, least = 1;
			long poses = 0, prims = 0, fmt1 = 0;
			int f, o;

			for (a = 0; a <= body.nanims; ++a)
				for (f = 0; f < 600; ++f) {
					memset(&pose, 0, sizeof(pose));
					pose.anim = a;
					pose.frame = f * 0.37f;
					mii_body_skin(&md, &pose);
					mii_body_matrices(&md, &pose, pm, nm);
					++poses;
					for (i = 0; i < body.nverts; ++i) {
						int bn = body.vbone[i];
						const float *p = body.vpos + 3 * i, *n = body.vnrm + 3 * i;
						float q[3], r[3], l = 0, d = 0;

						for (k = 0; k < 3; ++k) {
							q[k] = pm[bn][k][0] * p[0] + pm[bn][k][1] * p[1] + pm[bn][k][2] * p[2] +
								   pm[bn][k][3];
							r[k] = nm[bn][k][0] * n[0] + nm[bn][k][1] * n[1] + nm[bn][k][2] * n[2];
							if (fabsf(q[k] - md.skin_pos[3 * i + k]) > worst)
								worst = fabsf(q[k] - md.skin_pos[3 * i + k]);
							l += r[k] * r[k];
						}
						l = l > 0 ? 1 / sqrtf(l) : 0;
						for (k = 0; k < 3; ++k)
							d += r[k] * l * md.skin_nrm[3 * i + k];
						if (d < least)
							least = d;
					}
				}
			for (o = 0; o < body.nobjs; ++o) {
				const uint8_t *d = body.obj[o].dl;
				uint32_t at = 0, n = body.obj[o].dl_size;
				int tex = 0;

				for (k = 1; k <= 8; ++k)
					tex += body.obj[o].vcd >> k & 1;
				while (at < n) {
					uint8_t op = d[at];

					if (op == 0) {
						++at;
					} else if (op == 0x20 || op == 0x28 || op == 0x30) {
						at += 5;
					} else {
						int cnt = d[at + 1] << 8 | d[at + 2];
						int vsz = 1 + tex + ((body.obj[o].vcd >> 9 & 3) == 2 ? 1 : 2) +
								  ((body.obj[o].vcd >> 11 & 3) == 2 ? 1 : 2);

						++prims;
						fmt1 += (op & 7) == 1;
						at += 3 + (uint32_t) cnt * vsz;
					}
				}
			}
			printf("palette: %ld poses, objects %d, matrices %d, worst position %.5f, least normal dot %.4f, "
				   "primitives %ld, on VTXFMT1 %ld\n", poses, body.nobjs, body.nmatrices, worst, least, prims, fmt1);
			return 0;
		}
		if (getenv("MII_SWEEP")) {
			/* Every animation at many fractional frames, and the avatar's
			 * large ones: every posed vertex finite and near the body. */
			long poses = 0, bad = 0, sub = 0;
			int f;
			float big = 0, nbig = 0, wf = 0;
			int wa = 0, wv = 0;

			for (a = 0; a <= body.nanims; ++a)
				for (f = 0; f < 3000; ++f) {
					if (getenv("MII_ANIM") && a != 1 + mii_body_anim(&body, getenv("MII_ANIM")))
						break;
					memset(&pose, 0, sizeof(pose));
					pose.anim = a;
					pose.frame = f < 2000 ? f * 0.137f : 1e3f * (float) (f - 2000) + 0.3f;
					mii_body_skin(&md, &pose);
					++poses;
					for (i = 0; i < 3 * body.nverts; ++i) {
						float p = fabsf(md.skin_pos[i]), n = fabsf(md.skin_nrm[i]);

						if (!isfinite(p) || !isfinite(n))
							++bad;
						else {
							if ((p != 0 && p < FLT_MIN) || (n != 0 && n < FLT_MIN))
								++sub;
							if (p > big) {
								big = p;
								wa = a;
								wf = pose.frame;
								wv = i / 3;
							}
							if (n > nbig)
								nbig = n;
						}
					}
				}
			printf("sweep: %ld poses, %ld non-finite, largest position %.1f, normal %.3f\n", poses,
				   bad, big, nbig);
			printf("subnormal: %ld\n", sub);
			printf("largest: %s frame %.3f vertex %d\n", wa ? body.anim[wa - 1].name : "bind", wf, wv);
			return 0;
		}
		memset(&pose, 0, sizeof(pose));
		pose.anim = getenv("MII_ANIM") ? 1 + mii_body_anim(&body, getenv("MII_ANIM")) : 0;
		pose.frame = getenv("MII_FRAME") ? (float) atof(getenv("MII_FRAME")) : 0;
		mii_body_skin(&md, &pose);
		mii_body_pose(&md, &pose, rot, pos);
		b = body.bone[body.head].bind_rot;
		for (j = 0; j < 3; ++j) {
			for (k = 0; k < 3; ++k)
				hm[j][k] = rot[body.head][j][0] * b[k][0] + rot[body.head][j][1] * b[k][1] +
						   rot[body.head][j][2] * b[k][2];
			hm[j][3] = pos[body.head][j];
		}
		printf("head bone at %.2f %.2f %.2f, ground %.2f\n", pos[body.head][0], pos[body.head][1],
			   pos[body.head][2], md.ground);
		for (i = 0; i < MII_HEAD_PARTS; ++i) {
			const mii_mesh *p = &md.part[i];

			if (!p->count)
				continue;
			fprintf(obj, "o %s\nusemtl c%08x_t%d\n", part_names[i], (unsigned) p->color, p->tex);
			for (k = 0; k < p->count; ++k) {
				const float *v = p->v + 8 * k;
				float w[3], n[3];

				for (j = 0; j < 3; ++j) {
					w[j] = hm[j][0] * v[0] + hm[j][1] * v[1] + hm[j][2] * v[2] + hm[j][3];
					n[j] = hm[j][0] * v[3] + hm[j][1] * v[4] + hm[j][2] * v[5];
				}
				fprintf(obj, "v %.4f %.4f %.4f\nvn %.4f %.4f %.4f\nvt %.5f %.5f\n", w[0], w[1], w[2],
						n[0], n[1], n[2], v[6], v[7]);
			}
			for (k = 0; k < p->count; k += 3)
				fprintf(obj, "f %d/%d/%d %d/%d/%d %d/%d/%d\n", base + k, base + k, base + k,
						base + k + 1, base + k + 1, base + k + 1, base + k + 2, base + k + 2, base + k + 2);
			base += p->count;
		}
		for (i = 0; i < 2; ++i) {
			fprintf(obj, "o body_%s\nusemtl c%08x_t-1\n", i ? "pants" : "shirt",
					(unsigned) (i ? md.pants : md.shirt));
			for (k = 0; k < 3 * body.ntris[i]; ++k) {
				int v = body.tris[i][k];
				const float *q = md.skin_pos + 3 * v, *n = md.skin_nrm + 3 * v;

				fprintf(obj, "v %.4f %.4f %.4f\nvn %.4f %.4f %.4f\nvt 0 0\n", q[0], q[1], q[2], n[0], n[1], n[2]);
			}
			for (k = 0; k < 3 * body.ntris[i]; k += 3)
				fprintf(obj, "f %d/%d/%d %d/%d/%d %d/%d/%d\n", base + k, base + k, base + k,
						base + k + 1, base + k + 1, base + k + 1, base + k + 2, base + k + 2, base + k + 2);
			base += 3 * body.ntris[i];
		}
		fclose(obj);
		mii_model_free(&md);
		mii_body_free(&body);
		mii_res_free(&res);
		printf("ok\n");
		return 0;
	}
	for (i = 0; i < MII_PARTS; ++i) {
		const mii_mesh *p = &md.part[i];
		int sides = i == MII_BODY_LEG || i == MII_BODY_SHOE || i == MII_BODY_ARM || i == MII_BODY_HAND ? 2 : 1;

		printf("part %s: %d vertices, colour %08x, texture %d\n", part_names[i], p->count,
			   (unsigned) p->color, p->tex);
		for (side = 0; side < sides; ++side) {
			float o[3], s[3];
			int k;

			if (!p->count)
				continue;
			place(&md, i, side, o, s);
			fprintf(obj, "o %s%s\nusemtl c%08x_t%d\n", part_names[i], side ? "_left" : "",
					(unsigned) p->color, p->tex);
			for (k = 0; k < p->count; ++k) {
				const float *v = p->v + 8 * k;

				fprintf(obj, "v %.4f %.4f %.4f\nvn %.4f %.4f %.4f\nvt %.5f %.5f\n",
						o[0] + v[0] * s[0], o[1] + v[1] * s[1], o[2] + v[2] * s[2], v[3], v[4], v[5],
						v[6], v[7]);
			}
			for (k = 0; k < p->count; k += 3)
				fprintf(obj, "f %d/%d/%d %d/%d/%d %d/%d/%d\n", base + k, base + k, base + k,
						base + k + 1, base + k + 1, base + k + 1, base + k + 2, base + k + 2, base + k + 2);
			base += p->count;
		}
	}
	fclose(obj);
	printf("body scale %.3f %.3f, head at %.2f\n", md.body_scale[0], md.body_scale[1], md.head_y);
	mii_model_free(&md);
	mii_res_free(&res);
	printf("ok\n");
	return 0;
}

/* sdk/mii's effects (miifx.c) on a PC, built with -DMII_NO_OGC, for
 * tests/host/test_miifx.py:
 *
 *   miifx_host BREFF BREFT [EMITTER FRAMES [SEED]]
 *   miifx_host --batch LIST
 *
 * The first loads the two files (BREFT "-": none) and prints each emitter
 * and texture; with EMITTER (a name), plays it for FRAMES frames and prints
 * every live particle after each. MII_FX_AT (12 numbers, a 3 x 4 matrix
 * row by row) places it; MII_FX_STOP=N stops it after frame N;
 * MII_FX_PLAYS=N plays it N times at once (the handle printed and followed
 * is the last). Each frame's line ends with the state's replaced. Exits 0, or
 * 1 with the error.
 *
 * --batch runs every line of LIST ("BREFF BREFT EMITTER FRAMES", EMITTER
 * "-": load only) the same way without printing the particles, and prints
 * "case N rc R" for each (R as the exit code above). The files are the
 * user's own (effect_nigaoe.breff and .breft from the Mii Channel), or the
 * test's. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mii.h"
#include "miidraw.h"

static mii_fx fx;
static mii_fx_state s;
static mii_fx_particle out[MII_FX_PARTICLES];

static int load(const char *breff, const char *breft) {
	int r;

	if (!strcmp(breft, "-")) {
		FILE *f = fopen(breff, "rb");
		static unsigned char data[0x1000000];
		size_t size;

		if (!f) {
			printf("load: no file\n");
			return 1;
		}
		size = fread(data, 1, sizeof(data), f);
		fclose(f);
		r = mii_fx_attach(&fx, data, size, NULL, 0);
	} else {
		r = mii_fx_load(&fx, breff, breft);
	}
	if (r < 0) {
		printf("load: %s\n", mii_strerror(r));
		return 1;
	}
	return 0;
}

/* Plays EMITTER for FRAMES frames; prints every particle when verbose. */
static int play(const char *name, int frames, uint32_t seed, int verbose) {
	float at[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
	int i, j, e, h, n, stop = -1, plays = 1;

	e = mii_fx_find(&fx, name);
	if (e < 0) {
		printf("no emitter %s\n", name);
		return 1;
	}
	if (verbose && getenv("MII_FX_AT")) {
		const char *p = getenv("MII_FX_AT");
		char *q;

		for (i = 0; i < 12; ++i, p = q)
			at[i / 4][i % 4] = strtof(p, &q);
	}
	if (verbose && getenv("MII_FX_STOP"))
		stop = atoi(getenv("MII_FX_STOP"));
	if (verbose && getenv("MII_FX_PLAYS"))
		plays = atoi(getenv("MII_FX_PLAYS"));
	mii_fx_init(&s, &fx, seed);
	h = 0;
	for (i = 0; i < plays; ++i)
		h = mii_fx_play(&s, e, (const float (*)[4]) at);
	if (verbose)
		printf("play %s %d\n", name, h);
	for (i = 0; i < frames; ++i) {
		mii_fx_step(&s, 1);
		n = mii_fx_particles(&s, out, MII_FX_PARTICLES);
		if (!verbose)
			continue;
		printf("frame %d live %d playing %d replaced %u\n", i, n, mii_fx_playing(&s, h), (unsigned) s.replaced);
		for (j = 0; j < n && j < MII_FX_PARTICLES; ++j) {
			const mii_fx_particle *p = &out[j];

			printf("p %d age %d life %d pos %.4f %.4f %.4f size %.4f %.4f rot %.5f col %u %u %u %u sec %u %u %u"
				   " tex %d hidden %d\n", p->emitter, p->age, p->life, p->pos[0], p->pos[1], p->pos[2], p->size[0],
				   p->size[1], p->rot, p->color[0], p->color[1], p->color[2], p->color[3], p->color2[0],
				   p->color2[1], p->color2[2], p->tex, p->hidden);
		}
		if (i == stop)
			mii_fx_stop(&s, h);
	}
	return 0;
}

static int batch(const char *list) {
	char eff[1024], tex[1024], name[64];
	int frames, r, n = 0;
	FILE *f = fopen(list, "r");

	if (!f) {
		fprintf(stderr, "no list %s\n", list);
		return 2;
	}
	while (fscanf(f, "%1023s %1023s %63s %d", eff, tex, name, &frames) == 4) {
		fflush(stdout);   /* a crash names its case: the last line printed is the one before */
		r = load(eff, tex);
		if (!r) {
			if (strcmp(name, "-"))
				r = play(name, frames, 1, 0);
			mii_fx_free(&fx);
		}
		printf("case %d rc %d\n", n++, r);
	}
	fclose(f);
	return 0;
}

int main(int argc, char **argv) {
	int i;

	if (argc == 3 && !strcmp(argv[1], "--batch"))
		return batch(argv[2]);
	if (argc != 3 && argc != 5 && argc != 6) {
		fprintf(stderr, "usage: miifx_host BREFF BREFT [EMITTER FRAMES [SEED]] | --batch LIST\n");
		return 2;
	}
	if (load(argv[1], argv[2]))
		return 1;
	printf("emitters %d curves %d keys %d ranges %d\n", fx.nemitters, fx.ncurves, fx.nkeys, fx.nranges);
	for (i = 0; i < fx.nemitters; ++i) {
		const mii_fx_emitter *em = &fx.emitter[i];

		printf("emitter %d %s form %u tracks %d init %d emit_tracks %d tex %d life %u\n", i, em->name,
			   (unsigned) (em->emit_flag & 0xFF), em->ntracks, em->ninit, em->nemit_tracks, em->tex,
			   (unsigned) em->ptcl_life);
	}
	for (i = 0; i < fx.ntex; ++i)
		printf("texture %d %s %ux%u fmt %u bytes %u\n", i, fx.tex[i].name, (unsigned) fx.tex[i].w,
			   (unsigned) fx.tex[i].h, (unsigned) fx.tex[i].fmt, (unsigned) fx.tex[i].size);
	i = argc == 3 ? 0 : play(argv[3], atoi(argv[4]), argc == 6 ? (uint32_t) strtoul(argv[5], NULL, 0) : 1, 1);
	mii_fx_free(&fx);
	return i;
}

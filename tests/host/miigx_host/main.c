/* sdk/mii's drawing (miidraw.c, miibody.c, miifx.c) on a PC against a GX
 * that records what it sends (gxrec.c), for tests/host/test_miidraw.py:
 *
 *   miigx_host RES [BODY]
 *
 * For each case, a default Mii's model built fresh (its head's display
 * lists recorded at its first draw), drawn twice as an app would: the app
 * sets TEV stage 1's order through libogc before each draw (another one the
 * second time). After each draw it prints the lists recorded and called and
 * every register whose GPU value differs from libogc's copy:
 *
 *   CASE draw N: level L, recorded R, called C, primitives P, mismatches: none
 *   CASE draw N: level L, recorded R, called C, primitives P, mismatches: REG hw H shadow S ...
 *
 * Cases: the whole Mii and the head alone at head levels 0, 1 and 2; with
 * BODY (a body file, as test_miidraw.body() writes), the whole Mii on it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxrec.h"
#include "mii.h"
#include "miidraw.h"

static mii_res res;
static mii_body body;
static int have_body;

static void report(const char *name, int n, const mii_model *md) {
	int r, any = 0, level = -1;

	for (r = 0; r <= MII_HEAD_LODS; ++r)   /* the level whose lists were made */
		if (md->head_dl[r][0])
			level = r;
	printf("%s draw %d: level %d, recorded %d, called %d, primitives %d, mismatches:", name, n, level,
		   gxr_lists_recorded, gxr_lists_called, gxr_prims_called);
	for (r = 0; r < GXR_COUNT; ++r)
		if (gxr_hw[r] != gxr_shadow[r]) {
			printf(" %s hw %#x shadow %#x", gxr_name(r), (unsigned) gxr_hw[r], (unsigned) gxr_shadow[r]);
			any = 1;
		}
	printf("%s\n", any ? "" : " none");
}

static int run(const char *name, int head_only, int lod, int on_body) {
	mii m;
	mii_model md;
	mii_model_opts o = { 64, 0, NULL, MII_HEAD_LODS, 0 };
	mii_pose pose;
	Mtx44 proj;
	Mtx view;
	int r;

	mii_default(&m, MII_MALE);
	memset(&md, 0, sizeof(md));
	if ((r = mii_model_build(&res, &m, &o, &md)) < 0) {
		printf("%s: model: %s\n", name, mii_strerror(r));
		return 1;
	}
	if (on_body && (r = mii_model_set_body(&md, &body)) < 0) {
		printf("%s: set_body: %s\n", name, mii_strerror(r));
		mii_model_free(&md);
		return 1;
	}
	memset(&pose, 0, sizeof(pose));
	pose.head_only = head_only;
	pose.lod = lod;
	gxr_reset();
	GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP2, GX_COLOR0A0);   /* the app's stage 1 */
	mii_view(&md, &pose, 4.0f / 3, 0.05f, proj, view);
	mii_draw(&md, &pose, view, NULL);
	report(name, 1, &md);
	GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD3, GX_TEXMAP5, GX_COLOR0A0);   /* changed between draws */
	mii_draw(&md, &pose, view, NULL);
	report(name, 2, &md);
	mii_model_free(&md);
	return 0;
}

int main(int argc, char **argv) {
	int r, bad = 0;

	if (argc != 2 && argc != 3) {
		fprintf(stderr, "usage: miigx_host RES [BODY]\n");
		return 2;
	}
	if ((r = mii_res_load(&res, argv[1])) < 0) {
		printf("res: %s\n", mii_strerror(r));
		return 1;
	}
	if (argc == 3) {
		if ((r = mii_body_load(&body, argv[2])) < 0) {
			printf("body: %s\n", mii_strerror(r));
			return 1;
		}
		have_body = 1;
	}
	bad |= run("whole lod 0", 0, 0, 0);
	bad |= run("head lod 0", 1, 0, 0);
	bad |= run("whole lod 1", 0, 1, 0);
	bad |= run("head lod 2", 1, 2, 0);
	if (have_body) {
		bad |= run("body lod 0", 0, 0, 1);
		bad |= run("body lod 1", 0, 1, 1);
		mii_body_free(&body);
	}
	mii_res_free(&res);
	return bad;
}

/* HBC's avatar (channel/channelapp/source/avatar.c) on the PC, for
 * tests/host/test_avatar.py: avatar.c itself, included whole, with
 * stand-ins for the Wii (a fake clock, the loader thread run at once, GX
 * calls that do nothing) and for the Mii's files: one or two Miis in the
 * database, a body built by hand (the Mii Channel's animation names,
 * lengths and loop flags: tests/host/miidraw_host/channel_anims.h) and effects
 * that only print their names. The timing itself is sdk/mii's own
 * (miibody.c: mii_anim_rate, mii_anim_cues, mii_anim_cues_from,
 * mii_anim_face, mii_face_step), linked in.
 *
 *   avatar_host rates HEIGHT   frames a frame of each animation, at HEIGHT
 *   avatar_host cues HEIGHT    every effect played, as "fx ..." lines
 *   avatar_host face           the face's mode and expressions per animation
 *   avatar_host hour           an animation playing across the hourly restart
 *   avatar_host poof           another Mii chosen: the dust it appears in
 *   avatar_host icon           the playground's icon: only the head's effects
 *
 * A frame is 1/60 s of the fake clock (17, 17 and 16 ms in turn), and
 * avatar_frame runs once each, as HBC's main loop calls it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gctypes.h>

/* HBC's headers avatar.c includes: what it takes from each. */
#define _CONFIG_H_
#define hlog(...) printf(__VA_ARGS__)
#define _APPENTRY_H_
static void app_entry_mount_for(const char *path) { (void) path; }
#define _CONTROLS_H_
#define PADS_A 0x0100
#define PADS_B 0x0200
#define _BOOTLOG_H_
#define BOOTLOG(call, expr) (expr)
static void bootlog_thread(const char *name) { (void) name; }
#define _FPURELEASE_H_
static void fpu_release(void) {}
#define _POISON_H_
static void poison_fill(void *p, size_t n) { (void) p; (void) n; }
#define _GFX_H_
#define COL_DEFAULT 0xFFFFFFFF
#define WIDESCREEN_RATIO (852.0 / 640.0)
typedef struct {
	f32 x, y, w, h;
	f32 z_near, z_far;
	f32 aspect;
} gfx_rect;
typedef enum { GFXE_GRADIENT, GFXE_TEXTURE, GFXE_DRAW } gfx_entity_type;
typedef struct {
	gfx_entity_type type;
	u16 w, h;
	struct {
		void (*fn)(void *ctx, const gfx_rect *r);
		void *ctx;
	} draw;
} gfx_entity;
typedef struct {
	gfx_entity *entity;
	f32 x, y;
} gfx_queue_entry;
static bool widescreen;
static u16 view_width = 640, view_height = 480;
static void gfx_depth_fill(const gfx_rect *r) { (void) r; }
static void gfx_qe_entity(gfx_queue_entry *e, gfx_entity *entity, f32 x, f32 y, s16 layer, u32 color) {
	(void) layer;
	(void) color;
	e->entity = entity;
	e->x = x;
	e->y = y;
}

/* sdk/mii: the files and the drawing are stand-ins (below), the timing is
 * the library's. */
#define mii_res_load host_res_load
#define mii_res_free host_res_free
#define mii_db_load host_db_load
#define mii_db_get host_db_get
#define mii_db_free host_db_free
#define mii_model_build host_model_build
#define mii_model_free host_model_free
#define mii_body_load host_body_load
#define mii_model_set_body host_model_set_body
#define mii_model_bounds host_model_bounds
#define mii_body_pose host_body_pose
#define mii_body_skin host_body_skin
#define mii_view host_view
#define mii_draw host_draw
#define mii_fx_load host_fx_load
#define mii_fx_init host_fx_init
#define mii_fx_free host_fx_free
#define mii_fx_find host_fx_find
#define mii_fx_play host_fx_play
#define mii_fx_step host_fx_step
#define mii_fx_move host_fx_move
#define mii_fx_stop host_fx_stop
#define mii_fx_place host_fx_place
#define mii_fx_particles host_fx_particles
#define mii_fx_draw host_fx_draw
#include "mii.h"
#include "miidraw.h"
#include "../miidraw_host/channel_anims.h"
/* The Wii's half of sdk/mii, which -DMII_NO_OGC leaves out. */
int mii_db_load(mii_db *db);
void mii_draw(const mii_model *model, const mii_pose *pose, Mtx view, Mtx place);
void mii_fx_draw(const mii_fx_state *s, Mtx view);
static void mii_gpu_begin(void) {}
static void mii_gpu_end(void) {}
static uint32_t mii_gpu_ticks(void) { return 0; }
/* Smoothed edges and the face's size: the Wii's half, and a size picked
 * without a face to measure. */
typedef struct {
	int w, h, efb_clear;
	void *tex;
} mii_smooth;
static int mii_smooth_init(mii_smooth *s, int w, int h) {
	s->w = (w + 3) & ~3;
	s->h = (h + 3) & ~3;
	s->tex = s;
	return 0;
}
static void mii_smooth_free(mii_smooth *s) { memset(s, 0, sizeof(*s)); }
static int mii_smooth_capture(mii_smooth *s, const mii_model *m, const mii_pose *p, Mtx44 proj, Mtx view) {
	(void) s, (void) m, (void) p, (void) proj, (void) view;
	return 0;
}
static void mii_smooth_draw(const mii_smooth *s) { (void) s; }
static void gfx_get_efb_size(u16 *x, u16 *y) {
	*x = 640;
	*y = 480;
}
static void gfx_restore(void) {}
#define mii_model_set_mask_size(m, r, s) ((m)->mask_size = (s), 0)
#define mii_mask_size_for(m, px) 128

#include "../../../channel/channelapp/source/avatar.c"

/* ---- The Wii ---------------------------------------------------------------- */

static u64 h_now = 1000000;   /* not 0: avatar.c's t0 of 0 is "not started" */
static int h_frame;           /* frames run */

u64 gettime(void) {
	return h_now;
}

#ifdef _WIN32
int usleep(unsigned us) {
	(void) us;
	return 0;
}
#endif

s32 LWP_CreateThread(lwp_t *t, void *(*entry)(void *), void *arg, void *stackbase, u32 stack_size, u8 prio) {
	(void) stackbase;
	(void) stack_size;
	(void) prio;
	*t = 1;
	entry(arg);   /* the loader, at once */
	return 0;
}

s32 LWP_JoinThread(lwp_t t, void **value) {
	(void) t;
	(void) value;
	return 0;
}

s32 LWP_MutexInit(mutex_t *m, bool recursive) {
	(void) recursive;
	*m = 1;
	return 0;
}

s32 LWP_MutexLock(mutex_t m) {
	(void) m;
	return 0;
}

s32 LWP_MutexUnlock(mutex_t m) {
	(void) m;
	return 0;
}

void GX_SetViewport(f32 x, f32 y, f32 w, f32 h, f32 n, f32 f) {
	(void) x, (void) y, (void) w, (void) h, (void) n, (void) f;
}

void GX_SetScissor(u32 x, u32 y, u32 w, u32 h) {
	(void) x, (void) y, (void) w, (void) h;
}

void GX_LoadProjectionMtx(f32 mt[4][4], u8 type) {
	(void) mt, (void) type;
}

/* ---- The Mii's files ---------------------------------------------------------- */

static int h_height = 64;

int mii_res_load(mii_res *r, const char *path) {
	(void) path;
	memset(r, 0, sizeof(*r));
	return 0;
}

void mii_res_free(mii_res *r) {
	(void) r;
}

/* Two Miis, "One" (slot 0) and "Two" (slot 1), of the height asked for;
 * creation IDs 80000001... and 80000002... */
int mii_db_load(mii_db *db) {
	memset(db, 0, sizeof(*db));
	return 0;
}

int mii_db_get(const mii_db *db, int slot, mii *m) {
	(void) db;
	if (slot > 1)
		return MII_E_EMPTY;
	memset(m, 0, sizeof(*m));
	m->sex = MII_MALE;
	m->height = (uint8_t) h_height;
	m->id[0] = 0x80;
	m->id[3] = (uint8_t) (slot + 1);
	mii_set_name(m->name, slot ? "Two" : "One");
	return 0;
}

void mii_db_free(mii_db *db) {
	(void) db;
}

int mii_model_build(const mii_res *r, const mii *m, const mii_model_opts *o, mii_model *out) {
	(void) r, (void) m, (void) o;
	memset(out, 0, sizeof(*out));
	return 0;
}

void mii_model_free(mii_model *m) {
	(void) m;
}

/* The Mii Channel's animations, miidraw_host's table (channel_anims.h):
 * names, lengths and loop flags; sdk/mii's cue table goes by the names. */
int mii_body_load(mii_body *b, const char *path) {
	(void) path;
	channel_anims(b);
	return 0;
}

int mii_model_set_body(mii_model *m, const mii_body *b) {
	(void) m, (void) b;
	return 0;
}

void mii_model_bounds(const mii_model *m, int head_only, float *top, float *half) {
	(void) m, (void) head_only;
	*top = 180;
	*half = 40;
}

void mii_body_pose(const mii_model *m, const mii_pose *p, float rot[][3][3], float pos[][3]) {
	(void) m, (void) p, (void) rot, (void) pos;
}

void mii_body_skin(mii_model *m, const mii_pose *p) {
	(void) m, (void) p;
}

int mii_view(const mii_model *m, const mii_pose *p, float aspect, float margin, float fovy, Mtx44 proj, Mtx view) {
	(void) m, (void) p, (void) aspect, (void) margin, (void) fovy;
	memset(proj, 0, sizeof(Mtx44));
	memset(view, 0, sizeof(Mtx));
	return 0;
}

void mii_draw(const mii_model *m, const mii_pose *p, Mtx view, Mtx place) {
	(void) m, (void) p, (void) view, (void) place;
}

/* ---- The effects: each one played or stopped is a line ------------------------- */

static const char *h_fx_names[] = { "Nc_slapsmoke01", "Nc_slapsmoke02", "Nc_bodyslip01", "Nc_zzz01",
									"Nc_talk01", "Nc_sneeze01", "Nc_run_smoke01" };
static int h_handles;
static int h_handle_fx[4096];

static const char *h_anim(int an) {
	return an > 0 && an <= body.nanims ? body.anim[an - 1].name : "-";
}

int mii_fx_load(mii_fx *f, const char *breff, const char *breft) {
	(void) breff, (void) breft;
	memset(f, 0, sizeof(*f));
	return 0;
}

void mii_fx_init(mii_fx_state *s, const mii_fx *f, uint32_t seed) {
	(void) s, (void) f, (void) seed;
}

void mii_fx_free(mii_fx *f) {
	(void) f;
}

int mii_fx_find(const mii_fx *f, const char *name) {
	int i;

	(void) f;
	for (i = 0; i < (int) (sizeof(h_fx_names) / sizeof(h_fx_names[0])); ++i)
		if (!strcmp(name, h_fx_names[i]))
			return i;
	return -1;
}

/* "fx FRAME ANIM POSE_FRAME NAME [head]": pose is the one being posed
 * (avatar_frame passes its own), at = the head when it is mii_fx_place's
 * head (the stand-in puts the head 100 up). */
int mii_fx_play(mii_fx_state *s, int e, const float at[3][4]) {
	(void) s;
	printf("fx %d %s %.3f %s%s\n", h_frame, h_anim(pose.anim), pose.frame, h_fx_names[e],
		   at[1][3] > 50 ? " head" : "");
	++h_handles;
	h_handle_fx[h_handles % 4096] = e;
	return h_handles;
}

void mii_fx_step(mii_fx_state *s, float frames) {
	(void) s, (void) frames;
}

void mii_fx_move(mii_fx_state *s, int h, const float at[3][4]) {
	(void) s, (void) h, (void) at;
}

void mii_fx_stop(mii_fx_state *s, int h) {
	(void) s;
	printf("stop %d %s\n", h_frame, h_fx_names[h_handle_fx[h % 4096]]);
}

int mii_fx_place(const mii_model *m, const mii_pose *p, int head, float at[3][4]) {
	(void) m, (void) p;
	memset(at, 0, 12 * sizeof(float));
	at[0][0] = at[1][1] = at[2][2] = 1;
	at[1][3] = head ? 100 : 0;
	return 0;
}

int mii_fx_particles(const mii_fx_state *s, mii_fx_particle *out, int max) {
	(void) s, (void) out, (void) max;
	return 0;
}

void mii_fx_draw(const mii_fx_state *s, Mtx view) {
	(void) s, (void) view;
}

/* ---- Running it ---------------------------------------------------------------- */

/* n frames of HBC's loop: the clock on 1/60 s, then avatar_frame. */
static void step(int n) {
	while (n-- > 0) {
		h_now += (h_frame % 3 == 2 ? 16 : 17) * 1000;
		++h_frame;
		if (!avatar_frame(false, 0, 0, 0, 0)) {
			printf("no avatar at frame %d\n", h_frame);
			exit(1);
		}
	}
}

static void begin(void) {
	avatar_init("");
	step(1);
	if (state != AV_READY) {
		printf("not ready\n");
		exit(1);
	}
}

/* The animation's frames a frame: from the 3rd frame after avatar_play to
 * the 63rd (1 s). name NULL: the Mii's own (Wait). */
static float rate_of(const char *name) {
	float f0;

	if (name)
		avatar_play(name);
	step(3);
	f0 = pose.frame;
	step(60);
	return (pose.frame - f0) / 60;
}

static int rates(void) {
	static const char *names[] = { "bodyWait", "bodyWalk", "bodyRun", "bodyGreeting", "bodyTalk" };
	unsigned i;

	float r;

	begin();
	r = rate_of(NULL);
	printf("rate own %s %.4f\n", h_anim(pose.anim), r);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		r = rate_of(names[i]);
		printf("rate %s %s %.4f\n", names[i], h_anim(pose.anim), r);
	}
	return 0;
}

/* "seg NAME FROM TO": the animation asked for and the frames it was shown
 * at; the fx lines between are what it played. */
static void segment(const char *name, int frames) {
	float from;

	avatar_play(name);
	step(1);
	from = pose.frame;
	step(frames - 1);
	printf("seg %s %s %.3f %.3f\n", name, h_anim(pose.anim), from, pose.frame);
}

static int cues(void) {
	begin();
	segment("bodyRun", 90);
	segment("bodyRun", 45);   /* begun again: from 0 */
	segment("bodyRun", 20);   /* and again, to frame 28: in its first lap */
	segment("bodyRun", 30);   /* and again: a lap back from 28 would pass 35 */
	segment("bodySlap_00", 145);
	segment("bodyGetDown", 55);
	segment("bodySlip_00", 55);
	segment("bodysnart_01", 35);
	segment("bodyCatnap_00", 30);
	segment("bodyWalk", 30);   /* zzz stops */
	segment("bodyTalk", 420);
	segment("bodyRun", 30);
	return 0;
}

/* "face NAME MODES N0 N1 ... N6": over 3 s of it (or until a one-shot
 * ends), the face's modes (MII_FACE_*, a bit each) and how many frames
 * showed each expression (MII_EXPR_*). */
static int face_modes(void) {
	static const char *names[] = { "bodyWait", "bodyTalk", "bodyCatnap_00", "bodysnart_01", "bodySlap_00",
								   "bodyWalk" };
	unsigned i;

	begin();
	for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		int n[MII_EXPR_COUNT] = { 0 }, k, modes = 0;

		avatar_play(names[i]);
		for (k = 0; k < 180; ++k) {
			step(1);
			if (pose.anim == 1 + mii_body_anim(&body, names[i])) {
				++n[pose.expression];
				modes |= 1 << face.mode;
			}
		}
		printf("face %s %d", names[i], modes);
		for (k = 0; k < MII_EXPR_COUNT; ++k)
			printf(" %d", n[k]);
		printf("\n");
	}
	return 0;
}

/* Run asked for a second before the avatar's clock starts over (every
 * hour): its frames a frame for half a second before, then for a second
 * across the restart. */
static int hour(void) {
	float f0, f1, f2;

	begin();
	step(30);
	t0 -= secs_to_ticks(3598);   /* the clock 3598.5 s on */
	step(3);
	avatar_play("bodyRun");
	step(3);
	f0 = pose.frame;
	step(30);   /* 0.5 s: to just before the hour */
	f1 = pose.frame;
	step(60);   /* 1 s: across it */
	f2 = pose.frame;
	printf("hour: t %.3f, %s %.4f then %.4f a frame\n", a.t, h_anim(pose.anim), (f1 - f0) / 30, (f2 - f1) / 60);
	return 0;
}

static int poof_test(void) {
	begin();
	printf("shown %s\n", avatar_mii_id());
	step(30);
	avatar_choose("8000000200000000");
	step(1);
	printf("shown %s\n", avatar_mii_id());
	step(5);
	return 0;
}

static int icon(void) {
	begin();
	if (!avatar_pg_begin(400))
		return 1;
	avatar_pg_pose(AV_POSE_ICON);
	segment("bodysnart_01", 35);
	segment("bodySlap_00", 145);
	segment("bodyRun", 60);
	segment("bodyCatnap_00", 10);
	segment("bodyTalk", 10);
	avatar_pg_end();
	return 0;
}

int main(int argc, char **argv) {
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc >= 3)
		h_height = atoi(argv[2]);
	if (argc >= 2 && !strcmp(argv[1], "rates"))
		return rates();
	if (argc >= 2 && !strcmp(argv[1], "cues"))
		return cues();
	if (argc >= 2 && !strcmp(argv[1], "face"))
		return face_modes();
	if (argc >= 2 && !strcmp(argv[1], "hour"))
		return hour();
	if (argc >= 2 && !strcmp(argv[1], "poof"))
		return poof_test();
	if (argc >= 2 && !strcmp(argv[1], "icon"))
		return icon();
	fprintf(stderr, "usage: avatar_host rates|cues|face|hour|poof|icon [height]\n");
	return 2;
}

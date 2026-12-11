// The user's Mii, standing beside the app list, as an avatar stands beside a
// console's dashboard: it breathes, looks around, blinks, now and then smiles
// and waves, and looks at the Wii Remote's pointer. A on it opens the Mii
// picker (miipick.c), and the Mii chosen there stands in its place.
//
// This file doubles as the worked example of sdk/mii's drawing
// (sdk/mii/miidraw.h): load the face models, load a Mii, build it once, and
// each frame pose it and draw it in its place in the frame.
//
//   1. mii_res_load: the face models, RFL_Res.dat. They are Nintendo's, so
//      HBC never ships them: the user saves the Wii's own copy to the SD card
//      with HOME > HBC > Save Wii Menu art (miires.c), and every app reads that.
//   2. mii_db_load and mii_db_get: the Mii, from the Mii Channel's database.
//   3. mii_model_build: shapes, face textures for all seven expressions
//      (the playground shows each) at the size mii_mask_size_for picks for
//      the Mii as the list shows it, a body; then mii_body_load and
//      mii_model_set_body: the Mii Channel's own body for the Mii's sex
//      (saved beside the faces), with its animations. About 0.1 s, so a
//      background thread does 1 to 3.
//   4. Each frame avatar_frame poses it and queues a GFXE_DRAW entity where
//      a sprite would go. When HBC's frame reaches it, avatar_draw sets the
//      viewport to that rectangle and a thin band of depth (gfx.c's
//      plot_draw), mii_view frames the Mii, and mii_draw draws it; HBC's GX
//      state is then put back. So it stands under the app list and any
//      dialog.
//   5. Smoothed edges (sdk/mii's mii_smooth, on by default, beside the list):
//      avatar_frame, before HBC's frame, draws the Mii at twice the size in
//      the EFB's corner and box-filters it into a texture
//      (mii_smooth_capture); avatar_draw then draws that texture where the
//      Mii goes (mii_smooth_draw) and the effects in place over it. In the
//      playground the Mii is drawn in place (step 4).

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/stat.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>

#include "../config.h"
#include "appentry.h"
#include "controls.h"
#include "mii.h"
#include "miidraw.h"
#include "avatar.h"
#include "bootlog.h"
#include "fpurelease.h"
#include "poison.h"

// The avatar's rectangle in view units (its width times WIDESCREEN_RATIO on
// a 16:9 screen).
#define AV_W 128
#define AV_H 208
#define AV_STACK (64 * 1024)
#define AV_PRIO 40

// Avatar states, set by the loader thread.
enum { AV_LOADING, AV_READY, AV_NONE };

static mii_res res;
static mii_model model;
static mii_body body;                 // the Mii Channel's body, when saved
static int anim_wait, anim_greet;     // 1 + its animations (0: none)
static float anim_speed = 1;          // mii_anim_speed of the Mii's height
static volatile int state = AV_NONE;
static volatile bool reload_asked;
static volatile bool stopping;   // avatar_deinit: the loader ends at once
// Held while the model, body or effects change hands, and by devnet's thread
// while it reads them (avatar_*_json): the main thread frees them on a
// reload, and may run in the middle of that thread's read.
static mutex_t lock = LWP_MUTEX_NULL;
static char want_id[2 * MII_ID_SIZE + 1];   // the Mii chosen (creation ID, hex), or ""
static char shown_id[2 * MII_ID_SIZE + 1];
static bool hit;                // A on it this frame
static volatile bool asked;     // the picker, asked for by the PC (avatar_ask_picker)
static char play_name[sizeof(((mii_anim *) 0)->name)];   // avatar_play's, from the PC
static volatile u32 play_asked;   // avatar_play calls; pose_for() takes each once
static int shown_slot = -1;
static char shown_name[MII_NAME_UTF8_MAX + 1];
// Averaged over the last 64 frames, kept 64 times over: an average kept
// as itself (x - x/64 + v/64) moves only in steps of 64 us.
static u32 frame_us64, draw_us64, gpu_us64, interval_us64, frames;
#define AVERAGE(x64, v) ((x64) = (x64) - (x64) / 64 + (v))
// The PC's settings (avatar_set): the light, the clock held, the face's size.
static const mii_light *light = MII_LIGHT_SOFT;
static volatile bool pinned;
static u64 pin_last;   // avatar_frame's last start
// The face's size asked for: 32 to 256, or 1: the size sdk/mii picks for
// the Mii as the list shows it (mii_mask_size_for). mask_built: the model's.
static volatile int mask_size = 1;
static int mask_built;
// Smoothed edges (sdk/mii's mii_smooth): beside the list, the Mii is drawn
// at twice the size into a texture between frames (avatar_frame), and the
// texture is what the frame shows (avatar_draw). In the playground, where
// the Mii goes anywhere and can be larger than twice fits, it is drawn in
// place. On by default (Monty: the avatar is a centrepiece, and the frame has
// room): on devwii the capture took the GPU about 530 us a frame against
// about 98 us in place (2026-12-10, tests/wii/wii_avatar_lights.py), 3.7%
// of a 60 Hz frame; `hbc.py avatar jagged` draws it in place.
// smoothed: this frame's was captured.
static volatile bool smooth = true;
static mii_smooth sm;
static bool smoothed;
static u32 capture_us;   // the CPU's time for this frame's capture
static u64 last_frame;
static lwp_t thread = LWP_THREAD_NULL;
static u8 stack[AV_STACK] ATTRIBUTE_ALIGN(32);
static gfx_entity entity;
static mii_pose pose;   // this frame's, from avatar_frame() for avatar_draw()
static gfx_queue_entry entry;
// The Mii Channel's effects (sdk/mii's player), when Save Wii Menu art saved
// them: loaded with the first body, kept for every Mii after (a reload
// only clears what is playing, fx_reset).
static mii_fx fx;
static mii_fx_state fxs;
static bool fx_ok;
static u32 fx_played;   // effects started, for HBCS (one lasts under a second)
static volatile bool poof_asked;   // a new Mii: a large poof of dust where it stands

// ---- Loading --------------------------------------------------------------

static void id_hex(const u8 *id, char *out) {
	int i;

	for (i = 0; i < MII_ID_SIZE; ++i)
		sprintf(out + 2 * i, "%02x", id[i]);
}

// The Mii to show: the one chosen in the picker (want_id) while it is
// there; else the first one starred as a favourite in the Mii Channel,
// else the first one there.
static int pick_mii(mii *out) {
	static mii_db db;
	mii m, fav_m, first_m;
	int i, first = -1, fav = -1, r;
	char id[2 * MII_ID_SIZE + 1];

	if ((r = mii_db_load(&db)) < 0)
		return r;
	for (i = 0; i < MII_DB_SLOTS; ++i) {
		if (mii_db_get(&db, i, &m) < 0)
			continue;
		id_hex(m.id, id);
		if (want_id[0] && !strcmp(id, want_id)) {
			*out = m;
			mii_db_free(&db);
			return i;
		}
		if (fav < 0 && m.favorite) {
			fav = i;
			fav_m = m;
		}
		if (first < 0) {
			first = i;
			first_m = m;
		}
	}
	mii_db_free(&db);
	if (fav >= 0) {
		*out = fav_m;
		return fav;
	}
	if (first >= 0)
		*out = first_m;
	return first >= 0 ? first : MII_E_EMPTY;
}

static void *loader_body(void *arg) __attribute__((noinline));
static void *loader(void *arg) {
	void *r = loader_body(arg);

	fpu_release();
	return r;
}

static void *loader_body(void *arg) {
	mii m;
	int r = MII_E_NO_FILE, tries, slot;
	char name[MII_NAME_UTF8_MAX + 1];

	(void) arg;
	bootlog_thread("avatar");
	// HBC mounts its devices as it starts: while the card is not mounted yet,
	// try for a minute. A mounted card without the file (no Save Wii Menu art
	// yet) is an answer, not a wait. Every sleep checks for avatar_deinit,
	// which launching an app or exiting calls right away.
	for (tries = 0; tries < 30 && !stopping; ++tries) {
		struct stat st;
		int k;

		app_entry_mount_for(MII_RES_PATH);
		r = BOOTLOG("mii_res_load", mii_res_load(&res, NULL));
		if ((r != MII_E_NO_FILE && r != MII_E_IO) || stat("sd:/", &st) == 0)
			break;
		for (k = 0; k < 20 && !stopping; ++k)
			usleep(100 * 1000);
	}
	if (stopping) {
		if (r >= 0)
			mii_res_free(&res);
		state = AV_NONE;
		return NULL;
	}
	if (r < 0) {
		hlog("Avatar: no Mii faces (%s): HOME > HBC > Save Wii Menu art\n", mii_strerror(r));
		state = AV_NONE;
		return NULL;
	}
	slot = pick_mii(&m);
	if (slot < 0) {
		hlog("Avatar: no Mii (%s)\n", mii_strerror(slot));
		mii_res_free(&res);
		state = AV_NONE;
		return NULL;
	}
	{
		int ask = mask_size;
		mii_model_opts o = { ask > 1 ? ask : 128, 0, NULL, 0, 0 };   // every expression

		r = mii_model_build(&res, &m, &o, &model);
		// The face's size for the Mii as it stands beside the list: a texel
		// for each of its pixels there (smoothed too: as shown, not as drawn).
		if (r >= 0 && ask == 1) {
			u16 efb_w, efb_h;
			Mtx44 proj;
			Mtx view;
			float px;
			int size;

			gfx_get_efb_size(&efb_w, &efb_h);
			mii_view(&model, NULL, AV_W * (widescreen ? WIDESCREEN_RATIO : 1.0f) / AV_H, 0.04f, MII_VIEW_FOVY,
					 proj, view);
			px = mii_pixels_tall(&model, view, NULL, proj, (float) AV_H * efb_h / view_height);
			size = mii_mask_size_for(&model, px);
			hlog("Avatar: %d px tall, face %d px: %d px face texture\n", (int) px, (int) mii_face_pixels(&model, px),
				 size);
			if (size != model.mask_size && mii_model_set_mask_size(&model, &res, size) < 0)
				hlog("Avatar: no memory for %d px faces\n", size);
		}
		if (r >= 0)
			mask_built = model.mask_size;
	}
	mii_res_free(&res);   // the model keeps all it needs
	if (r < 0) {
		hlog("Avatar: the Mii in slot %d did not build (%s)\n", slot, mii_strerror(r));
		state = AV_NONE;
		return NULL;
	}
	// The Wii's own body for this Mii, if Save Wii Menu art saved them; else
	// the library's.
	anim_wait = anim_greet = 0;
	if (!fx_ok && mii_fx_load(&fx, NULL, NULL) >= 0) {
		mii_fx_init(&fxs, &fx, 1);
		fx_ok = true;
	}
	r = mii_body_load(&body, m.sex == MII_FEMALE ? MII_BODY_FEMALE_PATH : MII_BODY_MALE_PATH);
	if (r >= 0 && (r = mii_model_set_body(&model, &body)) >= 0) {
		anim_wait = 1 + mii_body_anim(&body, "bodyWait");
		anim_greet = 1 + mii_body_anim(&body, "bodyGreeting");
		anim_speed = mii_anim_speed(m.height);
	} else {
		hlog("Avatar: no Mii Channel body (%s): the built one\n", mii_strerror(r));
		mii_body_free(&body);
	}
	mii_get_name(m.name, name, sizeof(name));
	hlog("Avatar: %s (slot %d)\n", name, slot);
	strcpy(shown_name, name);
	{   // another Mii than the one shown (not the first, at start): it poofs in
		char id[sizeof(shown_id)];

		id_hex(m.id, id);
		poof_asked = shown_id[0] && strcmp(id, shown_id);
		strcpy(shown_id, id);
	}
	shown_slot = slot;
	state = AV_READY;
	return NULL;
}

static void start(void) {
	state = AV_LOADING;
	poison_fill(stack, AV_STACK);
	if (LWP_CreateThread(&thread, loader, NULL, stack, AV_STACK, AV_PRIO) < 0) {
		thread = LWP_THREAD_NULL;
		state = AV_NONE;
	}
}

void avatar_init(const char *mii_id) {
	if (lock == LWP_MUTEX_NULL)
		LWP_MutexInit(&lock, false);
	snprintf(want_id, sizeof(want_id), "%s", mii_id ? mii_id : "");
	start();
}

static void fx_reset(void);

// The Mii gone, the effects (fx) kept for the next.
static void unload(void) {
	if (thread != LWP_THREAD_NULL) {
		stopping = true;
		LWP_JoinThread(thread, NULL);
		thread = LWP_THREAD_NULL;
		stopping = false;
	}
	LWP_MutexLock(lock);
	if (state == AV_READY) {
		state = AV_NONE;
		mii_model_free(&model);
		mii_body_free(&body);
	}
	state = AV_NONE;
	fx_reset();
	LWP_MutexUnlock(lock);
}

void avatar_deinit(void) {
	unload();
	LWP_MutexLock(lock);
	if (fx_ok) {
		mii_fx_free(&fx);
		fx_ok = false;
	}
	mii_smooth_free(&sm);   // the last frame is drawn: HBC's frame waits for the GPU
	smoothed = false;
	LWP_MutexUnlock(lock);
}

void avatar_reload(void) {
	reload_asked = true;
}

void avatar_choose(const char *mii_id) {
	snprintf(want_id, sizeof(want_id), "%s", mii_id);
	if (strcmp(want_id, shown_id) || state != AV_READY)
		reload_asked = true;
}

const char *avatar_mii_id(void) {
	return state == AV_READY ? shown_id : NULL;
}

void avatar_ask_picker(void) {
	asked = true;
}

void avatar_play(const char *name) {
	snprintf(play_name, sizeof(play_name), "%s", name);
	++play_asked;
}

bool avatar_set(char light_c, char pin, int mask, char edges) {
	if ((light_c && !strchr("ims", light_c)) || (pin && pin != 'p' && pin != 'r') ||
			(mask > 1 && (mask < 32 || mask > 256 || (mask & (mask - 1)))) || (edges && edges != 's' && edges != 'j'))
		return false;
	if (light_c)
		light = light_c == 'i' ? MII_LIGHT_ICON : light_c == 's' ? MII_LIGHT_SOFT : MII_LIGHT_MID;
	if (pin)
		pinned = pin == 'p';
	if (edges)
		smooth = edges == 's';
	if (mask && mask != mask_size) {
		mask_size = mask;
		avatar_reload();
	}
	return true;
}

bool avatar_clicked(void) {
	bool r = hit || asked;

	hit = asked = false;
	return r;
}

// ---- Animation ------------------------------------------------------------

static u32 seed = 0x4d494921;

static float rnd(void) {   // 0 to 1
	seed = seed * 1103515245u + 12345u;
	return (seed >> 8) / 16777216.0f;
}

static float approach(float v, float target, float rate, float dt) {
	return v + (target - v) * (1 - expf(-rate * dt));
}

// How fast the Mii Channel plays an animation, in its frames a frame:
// bodyWalk and bodyRun faster than the file's 60 a second, a tall Mii more
// slowly, the rest at 1. bodyRun at 2.2 x speed (slow_run): the channel's
// code runs the Mii objects it makes one at a time at 2.2 and those it
// makes in groups at 4.0, and the avatar is one Mii by itself. Which
// screen shows which kind was not checked (sdk/mii's README).
static float anim_rate(int anim) {
	return mii_anim_rate(&body, anim, anim_speed, 1);
}

// What the Mii is doing; times in seconds since the avatar first stood.
// (The time base itself can be large enough that a float of its seconds
// does not move frame to frame.)
static u64 t0;
static struct {
	float t, last;
	float look_yaw, look_pitch, want_yaw, want_pitch, next_look;
	float smile_until, next_smile;
	float wave_from, next_wave;
	float raise;
	// An animation the PC asked for (avatar_play): 1 + its index, or 0, and
	// when it started.
	u32 play_seen;
	int play;
	float play_from;
	// The animation last shown and its frame; on a change, a cross-fade
	// from it (still playing), the Mii Channel's 10 frames.
	int last_anim;
	float last_frame;
	int from_anim;
	float from_frame, from_t;
} a;

// The face as the Mii Channel moves it (sdk/mii's mii_face): blinking, the
// mouth going while it talks, eyes shut asleep and sneezing.
static mii_face face = { MII_FACE_BLINKING, 0, MII_EXPR_NORMAL, 0x4d494921 };

// The playground (miiplay.c): the Mii's feet at (x, y) in view units on the
// whole screen, on the floor or falling to it, or held by the pointer.
#define PG_H 260          // the Mii's box at size 1, as AV_H beside the list
#define PG_SIZE_MIN 4     // its size in tenths: + and - in miiplay.c
#define PG_SIZE_MAX 14
#define PG_GRAVITY 2400   // view units a second, a second
#define PG_TOP 48         // let go with its head this near the top of the screen: it lands hard
static struct {
	bool on, held, falling;
	float x, y, vy, from_y;
	float floor;              // where its feet stand: over miiplay.c's buttons
	int size;                 // tenths of PG_H
	float grab_dx, grab_dy;   // the pointer from the feet, as it took hold
	int expr;                 // MII_EXPR_*, or -1: its own
	int pose;                 // AV_POSE_*
	int freeze_anim;
	float freeze_frame;
	const char *landed;       // the animation it landed with, for HBCS
} pg;

// What effects() remembers from frame to frame: handles into fxs, so
// cleared with it (fx_reset).
static struct {
	int last_anim;   // the animation cued last frame, and its frame
	float last_f;
	int zzz, talk;   // Nc_zzz01 and Nc_talk01, playing: they follow the head
	float talk_frames;   // since the last balloon
} cue;

// No effects playing, and none remembered: for the next Mii.
static void fx_reset(void) {
	if (fx_ok)
		mii_fx_init(&fxs, &fx, 1);
	memset(&cue, 0, sizeof(cue));
}

// A Mii just chosen appears in a puff of the Mii Channel's dust: its smokes
// together, twice the size.
static void poof(const mii_pose *p) {
	static const char *smokes[] = { "Nc_slapsmoke01", "Nc_slapsmoke02", "Nc_bodyslip01" };
	float at[3][4];
	int i, e, r, c;

	mii_fx_place(&model, p, 0, at);
	for (r = 0; r < 3; ++r)
		for (c = 0; c < 3; ++c)
			at[r][c] *= 2;
	at[1][3] += 20;   // around the Mii, not under it
	for (i = 0; i < 3; ++i)
		if ((e = mii_fx_find(&fx, smokes[i])) >= 0)
			fx_played += mii_fx_play(&fxs, e, at) > 0;
}

static void play_fx(const char *name, float at[3][4], bool on_head) {
	int e = mii_fx_find(&fx, name), h;

	if (e < 0)
		return;
	h = mii_fx_play(&fxs, e, at);
	fx_played += h > 0;
	if (on_head && h > 0 && !strcmp(name, "Nc_talk01"))
		cue.talk = h;   // it follows the head
}

// The effects with the animations, as the Mii Channel starts them: at the
// frames sdk/mii's mii_anim_cues gives (the slaps' and bodyGetDown's smoke,
// the slip, the sneeze), zzz while napping, talk's balloon as bodyTalk
// starts and every 100 to 200 frames while it talks. HBC's own: run smoke
// at each step (the channel puffs now and then while running). On the head
// (zzz, talk, the sneeze: following it) or on the ground (smoke), as
// mii_fx_place puts them. dt in seconds.
static void effects(const mii_pose *p, float dt) {
	float at[3][4], head[3][4], from;
	const mii_cue *cs[8];
	const char *name;
	int i, n;

	if (!fx_ok)
		return;
	mii_fx_step(&fxs, dt * 60);
	if (poof_asked) {
		poof_asked = false;
		poof(p);
	}
	mii_fx_place(&model, p, 0, at);
	mii_fx_place(&model, p, 1, head);
	if (cue.zzz)
		mii_fx_move(&fxs, cue.zzz, head);
	if (cue.talk)
		mii_fx_move(&fxs, cue.talk, head);
	if (!anim_wait || p->anim < 1 || p->anim > body.nanims) {
		cue.last_anim = 0;
		return;
	}
	name = body.anim[p->anim - 1].name;
	if (p->anim != cue.last_anim) {
		if (cue.zzz) {
			mii_fx_stop(&fxs, cue.zzz);
			cue.zzz = 0;
		}
		if (!strcmp(name, "bodyCatnap_00") && (i = mii_fx_find(&fx, "Nc_zzz01")) >= 0 &&
				(i = mii_fx_play(&fxs, i, head)) > 0) {
			cue.zzz = i;
			++fx_played;
		}
		cue.talk_frames = !strcmp(name, "bodyTalk") ? 200 : 0;   // bodyTalk: a balloon at once
	}
	// Where this frame's cues start: the last frame, or a frame before this
	// one for a new animation or one the PC began again (its frame fell
	// back), so a cue at frame 0 comes now and none from before comes again.
	from = mii_anim_cues_from(cue.last_anim, cue.last_f, p->anim, p->frame, dt * 60);
	if (!strncmp(name, "bodyTalk", 8)) {
		cue.talk_frames += dt * 60;
		if (cue.talk_frames >= 200 || (cue.talk_frames > 100 && rnd() < 0.01f * dt * 60)) {
			cue.talk_frames = 0;
			play_fx("Nc_talk01", head, true);
		}
	}
	n = mii_anim_cues(&body, p->anim, from, p->frame, cs, 8);
	for (i = 0; i < n; ++i) {
		bool on_head = !strcmp(cs[i]->anim, "bodysnart_01");

		if (!on_head && p->head_only)
			continue;   // no ground under an icon
		if (cs[i]->kind == MII_CUE_EFFECT)
			play_fx(cs[i]->effect, on_head ? head : at, on_head);
		else if (cs[i]->kind == MII_CUE_STEP && !strcmp(cs[i]->anim, "bodyRun"))
			play_fx("Nc_run_smoke01", at, false);
	}
	cue.last_anim = p->anim;
	cue.last_f = p->frame;
}

static void pose_for(mii_pose *p, bool pointer, s32 px, s32 py, float sx, float sy, float sw, float sh) {
	float t = a.t, dt = t - a.last;
	float wave = -1, play_frame = 0;

	if (dt < 0 || dt > 0.5f)
		dt = 1 / 60.0f;
	a.last = t;
	memset(p, 0, sizeof(*p));

	// Look: at the pointer when it is on the screen, else wherever.
	if (pointer) {
		float cx = sx + sw / 2, cy = sy + sh * 0.25f;

		a.want_yaw = (px - cx) / 400.0f;
		a.want_pitch = -(py - cy) / 500.0f;
		if (a.want_yaw > 0.9f) a.want_yaw = 0.9f;
		if (a.want_yaw < -0.6f) a.want_yaw = -0.6f;
		if (a.want_pitch > 0.35f) a.want_pitch = 0.35f;
		if (a.want_pitch < -0.35f) a.want_pitch = -0.35f;
		// Pointed at: a smile and a wave (in the playground, only the smile:
		// the pointer is there to play).
		if (px >= sx && px < sx + sw && py >= sy && py < sy + sh) {
			a.smile_until = t + 1.5f;
			if (a.wave_from < t - 3 && !pg.on)
				a.wave_from = t;
		}
	} else if (t >= a.next_look) {
		a.want_yaw = 0.25f + (rnd() - 0.5f) * 0.9f;
		a.want_pitch = (rnd() - 0.5f) * 0.3f;
		a.next_look = t + 1.5f + rnd() * 3.5f;
	}
	a.look_yaw = approach(a.look_yaw, a.want_yaw, 5, dt);
	a.look_pitch = approach(a.look_pitch, a.want_pitch, 5, dt);

	// The body turns a little towards the list, and sways.
	p->yaw = 0.18f + 0.06f * sinf(t * 0.45f) + a.look_yaw * 0.25f;
	p->head_yaw = a.look_yaw * 0.75f;
	p->head_pitch = a.look_pitch;
	p->head_roll = 0.04f * sinf(t * 0.7f);
	p->breathe = 0.5f + 0.5f * sinf(t * 2 * (float) M_PI / 3.4f);
	p->bob = 0.4f * p->breathe;
	if (pg.on) {
		// The playground's Mii faces the front, or the way it was told to.
		static const float yaw[AV_POSE_COUNT] = { 0, -1.1f, 1.1f, (float) M_PI };

		p->yaw = (pg.pose < 4 ? yaw[pg.pose] : 0) + 0.04f * sinf(t * 0.45f);
		if (pg.pose == AV_POSE_AROUND)
			p->head_yaw = p->head_pitch = 0;
		if (pg.pose == AV_POSE_UP || pg.pose == AV_POSE_DOWN) {
			p->head_yaw = 0;
			p->head_pitch = pg.pose == AV_POSE_UP ? 0.45f : -0.45f;
		}
		if (pg.pose == AV_POSE_TILT)
			p->head_roll = 0.4f;
		if (pg.pose == AV_POSE_ICON)
			p->head_only = 1;   // its icon, live: the face changing, zzz and talk on it
	}

	// An animation the PC asked for: a one-shot once through, a looping one
	// until the next ask (an unknown name stops it); then the Mii's own go
	// on.
	if (a.play_seen != play_asked) {
		a.play_seen = play_asked;
		a.play = anim_wait ? 1 + mii_body_anim(&body, play_name) : 0;
		a.play_from = t;
	}
	if (a.play) {
		int done;

		play_frame = mii_anim_frame(&body, a.play, (t - a.play_from) * anim_rate(a.play), &done);
		if (done)
			a.play = 0;
	}

	// A wave now and then: the right arm up, the hand going side to side.
	if (t >= a.next_wave && !a.play && !pg.on) {
		a.wave_from = t;
		a.next_wave = t + 18 + rnd() * 20;
		a.smile_until = t + 2.6f;
	}
	if (t - a.wave_from < (anim_greet ? body.anim[anim_greet - 1].frames / 60.0f : 2.4f) && !a.play)
		wave = t - a.wave_from;
	a.raise = approach(a.raise, wave >= 0 ? 2.35f : 0.1f, 7, dt);
	p->arm_raise[0] = a.raise + (wave >= 0 ? 0.28f * sinf(wave * 2 * (float) M_PI * 2.2f) : 0);
	p->arm_raise[1] = 0.1f;
	p->arm_swing[0] = wave >= 0 ? 0.35f : 0.05f * sinf(t * 0.9f);
	p->arm_swing[1] = -0.05f * sinf(t * 0.9f);

	// A Wii body plays its own animations, 60 frames a second at the
	// channel's rate (anim_rate): Wait, and Greeting for the wave.
	if (anim_wait) {
		p->anim = wave >= 0 && anim_greet ? anim_greet : anim_wait;
		p->frame = (wave >= 0 && anim_greet ? wave : t) * 60 * anim_rate(p->anim);
		if (a.play) {
			p->anim = a.play;
			p->frame = play_frame;
		}
		if (pg.on && pg.pose == AV_POSE_FREEZE && pg.freeze_anim) {
			p->anim = pg.freeze_anim;
			p->frame = pg.freeze_frame;
		}
		p->bob = 0;
		p->shadow = 1;   // the Mii Channel's, under its feet
		if (pg.on && pg.floor > pg.y) {   // up in the air: it stays on the floor
			float top, half;

			mii_model_bounds(&model, 0, &top, &half);
			p->shadow_drop = (pg.floor - pg.y) * top / (sh * 0.92f);
		}
		// Into the wave and back out: a cross-fade, not a snap.
		if (a.last_anim && p->anim != a.last_anim) {
			a.from_anim = a.last_anim;
			a.from_frame = a.last_frame;
			a.from_t = t;
		}
		a.last_anim = p->anim;
		a.last_frame = p->frame;
		p->from_weight = a.from_anim ? mii_fade_weight(t - a.from_t) : 0;
		if (p->from_weight > 0) {
			p->from_anim = a.from_anim;
			// Wait loops, so it plays on as it fades. The wave (or another
			// one-shot) is done: it holds its last pose (frames wrap, so
			// playing on would fade toward it starting over, the arm going
			// up again).
			p->from_frame = a.from_anim != anim_wait ? a.from_frame :
							a.from_frame + (t - a.from_t) * 60 * anim_rate(a.from_anim);
		}
	}

	// The face: the Mii Channel's for the animation (blinking; the mouth
	// going for bodyTalk; eyes shut asleep and sneezing), and HBC's own
	// smiles now and then and when pointed at, surprise when held up.
	if (t >= a.next_smile) {
		a.smile_until = t + 2 + rnd() * 2;
		a.next_smile = t + 10 + rnd() * 14;
	}
	if (anim_wait && mii_anim_face(&body, p->anim) != MII_FACE_KEEP)
		mii_face_mode(&face, mii_anim_face(&body, p->anim));
	else
		mii_face_mode(&face, MII_FACE_BLINKING);
	p->expression = mii_face_step(&face, dt * 60);
	if (t < a.smile_until && p->expression == MII_EXPR_NORMAL)
		p->expression = MII_EXPR_SMILE;   // blinking and talking on
	if (pg.on && pg.held)
		p->expression = MII_EXPR_SURPRISE;   // up in the air
	if (pg.on && pg.expr >= 0)
		p->expression = pg.expr;   // the one chosen, without blinking
	effects(p, dt);
}

// ---- Each frame -----------------------------------------------------------

static u32 bad;
static char bad_at[96];


#ifdef HBC_DIAG_GPU
// The posed body as the GPU was just sent it: every value finite, every
// position within the body's reach, every normal about unit length. The
// first wild one is kept for the status reply and printed (the kept log).
static void check_pose(const mii_pose *pose) {
	int i;

	if (!model.body)
		return;
	mii_body_skin(&model, pose);   // the CPU reference; the GPU drew from the palette
	if (!model.skin_pos)
		return;   // no memory for it
	for (i = 0; i < 3 * model.body->nverts; ++i) {
		float p = model.skin_pos[i], n = model.skin_nrm[i];

		if (p == p && n == n && p < 400 && p > -400 && n <= 1.01f && n >= -1.01f)
			continue;
		if (!bad++) {
			snprintf(bad_at, sizeof(bad_at), "anim %d frame %d.%03d vertex %d pos %d nrm %d",
					 pose->anim, (int) pose->frame, (int) (pose->frame * 1000) % 1000, i / 3,
					 p == p ? (int) p : -999999, n == n ? (int) (n * 1000) : -999999);
			printf("Avatar: wild vertex: %s\n", bad_at);
		}
		return;
	}
}
#endif

// The Mii's box in the entity, in view units: beside the list, the whole
// entity; in the playground, where its feet are, on a whole-screen entity.
static float box_x, box_y, box_w, box_h;

// mii_view's near and far planes fit a Mii where it stands. Some animations
// throw it far: bodySlap_00 starts it 630 back and 670 up, bodySlap_03 2660
// up, and past the far plane it was not drawn at all (an invisible wall).
// So the planes are widened, frame by frame, to where its bones are (a
// head's reach round each), never narrowed: the face's layers keep all the
// depth they had standing.
static void fit_depth(Mtx44 proj, Mtx view) {
	float rot[MII_BODY_BONES][3][3], pos[MII_BODY_BONES][3];
	float a = proj[2][2], b = proj[2][3], n, f, lo, hi, c = cosf(pose.yaw), s = sinf(pose.yaw);
	int i;

	if (!anim_wait || pose.head_only || a == 1 || a == 0)
		return;
	f = b / a;               // GX: proj[2][2] = -n / (f - n), proj[2][3] = -f n / (f - n)
	n = a * f / (a - 1);
	lo = n;
	hi = f;
	mii_body_pose(&model, &pose, rot, pos);
	for (i = 0; i < body.nbones; ++i) {
		float x = c * pos[i][0] + s * pos[i][2], z = -s * pos[i][0] + c * pos[i][2];
		float d = -(view[2][0] * x + view[2][1] * pos[i][1] + view[2][2] * z + view[2][3]);

		if (d - 120 < lo)
			lo = d - 120;
		if (d + 120 > hi)
			hi = d + 120;
	}
	if (lo < 1)
		lo = 1;
	if (lo == n && hi == f)
		return;
	proj[2][2] = -lo / (hi - lo);
	proj[2][3] = -hi * lo / (hi - lo);
}

// Before the frame, beside the list: the Mii at twice the size into sm's
// texture (sdk/mii's mii_smooth), framed as avatar_draw frames it in place,
// for a box w x h view units. HBC's last screen copy cleared the EFB to
// black, but the picker's icons draw in its corner between frames too and
// leave it opaque black (miipick.c, mii_icon), so the corner is cleared
// first (sm.efb_clear 0).
static void capture(float w, float h) {
	u64 t = gettime();
	u16 efb_w, efb_h;
	float cw, ch, sx, sy;
	Mtx44 proj;
	Mtx view;
	int i;

	smoothed = false;
	gfx_get_efb_size(&efb_w, &efb_h);
	cw = w * efb_w / view_width;   // the box in EFB pixels
	ch = h * efb_h / view_height;
	if (!sm.tex || sm.w != (((int) (cw + 0.5f) + 3) & ~3) || sm.h != (((int) (ch + 0.5f) + 3) & ~3)) {
		mii_smooth_free(&sm);
		if (mii_smooth_init(&sm, (int) (cw + 0.5f), (int) (ch + 0.5f)) < 0)
			return;   // too large to draw twice the size, or no memory: in place
	}
	if (mii_view(&model, &pose, w / h, 0.04f, MII_VIEW_FOVY, proj, view) < 0)
		return;
	// The box in the texture's top-left corner (it is rounded up to 4).
	sx = cw / sm.w;
	sy = ch / sm.h;
	for (i = 0; i < 4; ++i) {
		proj[0][i] = proj[0][i] * sx + proj[3][i] * (sx - 1);
		proj[1][i] = proj[1][i] * sy + proj[3][i] * (1 - sy);
	}
	fit_depth(proj, view);
	mii_gpu_begin();   // the GPU's time for the capture, a frame or so behind
	smoothed = mii_smooth_capture(&sm, &model, &pose, proj, view) >= 0;
	mii_gpu_end();
	gfx_restore();
	if (smoothed)
		AVERAGE(gpu_us64, (u32) ticks_to_microsecs(mii_gpu_ticks()));
	capture_us = diff_usec(t, gettime());
}

// HBC's frame reached the avatar: the Mii in its rectangle, a 3D scene of
// its own in a thin band of depth just in front of where a sprite would be.
static void avatar_draw(void *ctx, const gfx_rect *r) {
	u64 t = gettime();
	Mtx44 proj;
	Mtx view;
	float sx, sy, ox, oy;
	int i;

	(void) ctx;
	if (state != AV_READY || mii_view(&model, &pose, box_w / box_h, 0.04f, MII_VIEW_FOVY, proj, view) < 0)
		return;
	// The camera frames the Mii in its box; the viewport is the whole
	// entity. So the box is moved and scaled to its place in it (in clip
	// space: x' = x * sx + w * ox, as w is what x is divided by), and an
	// arm or a jump past the box is drawn, not cut off.
	sx = box_w / entity.w;
	sy = box_h / entity.h;
	ox = 2 * (box_x + box_w / 2) / entity.w - 1;
	oy = 1 - 2 * (box_y + box_h / 2) / entity.h;
	for (i = 0; i < 4; ++i) {
		proj[0][i] = proj[0][i] * sx + proj[3][i] * ox;
		proj[1][i] = proj[1][i] * sy + proj[3][i] * oy;
	}
	fit_depth(proj, view);
	// The whole depth range in front of the sprite's, for the Mii's own
	// layers (a thin band left its face a few dozen Z steps: the mask,
	// nose line and glasses broke up on a real Wii); then the rectangle's
	// depth is put back to the sprite's (gfx_depth_fill).
	GX_SetScissor((u32) r->x, (u32) r->y, (u32) (r->w + 0.5f), (u32) (r->h + 0.5f));
#ifdef HBC_DIAG_GPU
	gfx_diag_token(0x1001);
#endif
	if (smoothed) {
		// The Mii avatar_frame captured, pixel for pixel, at the sprite's
		// depth; its effects in place over it, as below.
		GX_SetViewport((int) (r->x + 0.5f), (int) (r->y + 0.5f), sm.w, sm.h, r->z_far, r->z_far);
		mii_smooth_draw(&sm);
		GX_SetViewport(r->x, r->y, r->w, r->h, 0, r->z_far);
		GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
	} else {
		GX_SetViewport(r->x, r->y, r->w, r->h, 0, r->z_far);
		GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
		mii_gpu_begin();   // the GPU's time for the Mii, a frame or so behind
		mii_draw(&model, &pose, view, NULL);
		mii_gpu_end();
		AVERAGE(gpu_us64, (u32) ticks_to_microsecs(mii_gpu_ticks()));
	}
	if (fx_ok)
		mii_fx_draw(&fxs, view);   // after the Mii: see-through over it
	gfx_depth_fill(r);
#ifdef HBC_DIAG_GPU
	gfx_diag_token(0x1002);
	check_pose(&pose);
#endif
	AVERAGE(draw_us64, diff_usec(t, gettime()) + (smoothed ? capture_us : 0));
}

// The playground's Mii, each frame: taken hold of with A and B on it (the
// Mii Channel's way), carried, and dropped; it lands on its feet, or from
// higher up trips. It goes anywhere over the floor, all of it in sight (a
// Mii too tall for that keeps its feet on the floor).
static void pg_move(bool pointer, s32 px, s32 py, u32 down, u32 held, float w, float h, float dt) {
	bool both = (held & PADS_A) && (held & PADS_B);

	if (!pg.held && both && (down & (PADS_A | PADS_B)) && pointer &&
			px >= pg.x - w / 2 && px < pg.x + w / 2 && py >= pg.y - h && py < pg.y) {
		pg.held = true;
		pg.falling = false;
		pg.grab_dx = px - pg.x;
		pg.grab_dy = py - pg.y;
		pg.landed = NULL;
		// It squirms, as in the Mii Channel (bodyWallow; with a body
		// without it, its legs go).
		avatar_play(mii_body_anim(&body, "bodyWallow") >= 0 ? "bodyWallow" : "bodyRun");
	}
	if (pg.held) {
		if (both && pointer) {
			pg.x = px - pg.grab_dx;
			pg.y = py - pg.grab_dy;
		} else {
			pg.held = false;
			pg.falling = true;
			pg.vy = 0;
			pg.from_y = pg.y;
		}
	}
	if (pg.falling) {
		float ground = pg.floor;

		pg.vy += PG_GRAVITY * dt;
		pg.y += pg.vy * dt;
		if (pg.y >= ground) {
			pg.y = ground;
			pg.falling = false;
			pg.landed = pg.from_y - h < PG_TOP ? "bodySlip_01" : "bodyGetDown";
			avatar_play(pg.landed);
		}
	}
	// The whole Mii on the screen: its box (the Mii with a little room)
	// inside the edges.
	if (pg.y < h)
		pg.y = h;
	if (pg.y > pg.floor)
		pg.y = pg.floor;
	if (pg.x < w / 2)
		pg.x = w / 2;
	if (pg.x > view_width - w / 2)
		pg.x = view_width - w / 2;
}

const gfx_queue_entry *avatar_frame(bool pointer, s32 px, s32 py, u32 down, u32 held) {
	u64 start_ticks = gettime();
	float stretch = widescreen ? WIDESCREEN_RATIO : 1.0f;
	float w = AV_W * stretch, h = AV_H, x, y, dt;

	hit = false;
	if (reload_asked && state != AV_LOADING) {
		reload_asked = false;
		unload();
		start();
	}
	if (state != AV_READY)
		return NULL;
	if (!t0) {
		t0 = gettime();
		memset(&a, 0, sizeof(a));
		a.next_look = 1;
		a.next_smile = 6;
		a.next_wave = 4;
		a.wave_from = -100;
	}
	// Pinned by the PC: the clock the Mii goes by stands still, and goes on
	// from there after.
	if (pinned && pin_last)
		t0 += start_ticks - pin_last;
	pin_last = start_ticks;
	dt = a.t;
	if (!pinned)
		a.t = diff_msec(t0, gettime()) / 1000.0f;
	dt = a.t > dt && a.t - dt < 0.1f ? a.t - dt : 1 / 60.0f;
	// Every hour, the clock and every time kept against it start over, so
	// a float's step stays well under a frame however long HBC runs.
	if (a.t >= 3600) {
		t0 += secs_to_ticks(3600);
		a.t -= 3600;
		a.last -= 3600;
		a.next_look -= 3600;
		a.smile_until -= 3600;
		a.next_smile -= 3600;
		a.wave_from -= 3600;
		a.from_t -= 3600;
		a.next_wave -= 3600;
		// An animation playing (the PC's, or the playground's carry and
		// landing) too, or it would stop at its first frame.
		a.play_from -= 3600;
	}

	if (pg.on) {
		// The playground: the Mii's box where its feet are, on an entity
		// the size of the screen.
		h = PG_H * pg.size / 10.0f;
		if (pg.pose == AV_POSE_ICON)
			h *= 0.5f;   // the head alone fills its box: an icon's size
		w = h * AV_W / AV_H * stretch;
		if (pg.pose == AV_POSE_ICON) {   // the icon in the middle, over the buttons; not carried
			x = view_width / 2 - w / 2;
			y = pg.floor / 2 - h / 2;
		} else {
			pg_move(pointer, px, py, down, held, w, h, dt);
			x = pg.x - w / 2;
			y = pg.y - h;
		}
		box_x = x;
		box_y = y;
		pose_for(&pose, pointer, px, py, x, y, w, h);
		entity.w = view_width;
		entity.h = view_height;
		x = y = 0;
	} else {
		// In the space left of the app list (320 wide, centred), feet just
		// above the logo.
		x = (view_width / 2 - 160 - w) / 2;
		if (x < 8)
			x = 8;
		y = 404 - h;

		// A on the avatar: the Mii picker (main.c opens it, from the app
		// list).
		hit = (down & PADS_A) && pointer && px >= x && px < x + w && py >= y && py < y + h;
		pose_for(&pose, pointer, px, py, x, y, w, h);
		box_x = box_y = 0;
		entity.w = (u16) (w + 0.5f);
		entity.h = AV_H;
	}
	box_w = w;
	box_h = h;
	pose.light = light;

	// Smoothed, beside the list: captured now, before HBC's frame, and its
	// texture drawn in the frame. Else drawn in its place in HBC's frame
	// (avatar_draw()): no copy, no pixel-format change.
	smoothed = false;
	if (smooth && !pg.on)
		capture(w, h);
	entity.type = GFXE_DRAW;
	entity.draw.fn = avatar_draw;
	entity.draw.ctx = NULL;
	if (last_frame)
		AVERAGE(interval_us64, diff_usec(last_frame, start_ticks));
	last_frame = start_ticks;
	AVERAGE(frame_us64, diff_usec(start_ticks, gettime()));
	++frames;
	gfx_qe_entity(&entry, &entity, x, y, -2, COL_DEFAULT);
	return &entry;
}

void avatar_get_info(avatar_info *info) {
	info->state = state == AV_READY ? "ready" : state == AV_LOADING ? "loading" : "none";
	strcpy(info->name, state == AV_READY ? shown_name : "");
	info->slot = state == AV_READY ? shown_slot : -1;
	info->frame_us = (frame_us64 + draw_us64) / 64;   // posing and drawing
	info->draw_us = draw_us64 / 64;
	info->gpu_us = gpu_us64 / 64;
	info->light = light == MII_LIGHT_ICON ? "icon" : light == MII_LIGHT_SOFT ? "soft" : "mid";
	info->pinned = pinned;
	info->mask = mask_built;
	info->smooth = smoothed;
	info->interval_us = interval_us64 / 64;
	info->frames = frames;
	info->bad = bad;
	snprintf(info->bad_at, sizeof(info->bad_at), "%s", bad_at);
}

// ---- The playground ----------------------------------------------------------

bool avatar_pg_begin(int floor) {
	if (state != AV_READY)
		return false;
	memset(&pg, 0, sizeof(pg));
	pg.on = true;
	pg.expr = -1;
	pg.size = 10;
	pg.floor = floor;
	pg.x = view_width / 2;
	pg.y = floor;
	avatar_play("");   // whatever the PC had it playing stops
	return true;
}

void avatar_pg_end(void) {
	pg.on = false;
	avatar_play("");
	// Its waves were held off while it played; none due the moment it is
	// back.
	a.next_wave = a.t + 18 + rnd() * 20;
}

void avatar_pg_size(int step) {
	pg.size += step;
	if (pg.size < PG_SIZE_MIN)
		pg.size = PG_SIZE_MIN;
	if (pg.size > PG_SIZE_MAX)
		pg.size = PG_SIZE_MAX;
}

void avatar_pg_expression(int expr) {
	pg.expr = expr >= 0 && expr < MII_EXPR_COUNT ? expr : -1;
}

void avatar_pg_pose(int p) {
	// Freeze again plays on; else it holds the frame shown.
	if (p == AV_POSE_FREEZE && pg.pose == AV_POSE_FREEZE)
		p = AV_POSE_STAND;
	if (p == AV_POSE_FREEZE) {
		pg.freeze_anim = a.last_anim;
		pg.freeze_frame = a.last_frame;
	}
	pg.pose = p >= 0 && p < AV_POSE_COUNT ? p : AV_POSE_STAND;
}

const char *avatar_anim_name(int i) {
	return state == AV_READY && anim_wait && i >= 0 && i < body.nanims ? body.anim[i].name : NULL;
}

int avatar_pg_json(char *buf, int size) {
	int n;

	LWP_MutexLock(lock);
	n = snprintf(buf, size, ",\"x\":%d,\"y\":%d,\"held\":%s,"
					"\"falling\":%s,\"landed\":\"%s\",\"expression\":%d,\"pose\":%d,\"size\":%d,"
					"\"floor\":%d,\"effects\":%s,\"particles\":%d,\"played\":%u", (int) pg.x, (int) pg.y,
					pg.held ? "true" : "false", pg.falling ? "true" : "false", pg.landed ? pg.landed : "", pg.expr,
					pg.pose, pg.size, (int) pg.floor, fx_ok ? "true" : "false",
					fx_ok ? mii_fx_particles(&fxs, NULL, 0) : 0, (unsigned) fx_played);
	LWP_MutexUnlock(lock);
	return n;
}

int avatar_anims_json(char *buf, int size) {
	int i, n;
	bool ready;

	LWP_MutexLock(lock);
	ready = state == AV_READY && anim_wait;
	n = snprintf(buf, size, ",\"anim\":\"%s\",\"anims\":[",
				 ready && pose.anim ? body.anim[pose.anim - 1].name : "");
	for (i = 0; ready && i < body.nanims && n < size; ++i)
		n += snprintf(buf + n, size - n, "%s\"%s\"", i ? "," : "", body.anim[i].name);
	if (n < size)
		n += snprintf(buf + n, size - n, "]");
	LWP_MutexUnlock(lock);
	return n < size ? n : size - 1;
}

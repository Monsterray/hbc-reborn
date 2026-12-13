/* sdk/hbc_agent/overlay.c on the PC, against the libogc stub, and its
 * scenarios (ogc_test.c runs them). A session is a real hbc_agent_home_fb():
 * the app's frame at 0x80100000, two lent framebuffers in MEM1, and the
 * app's on_frame callback running a script one overlay frame at a time. */

#include "ogc_host.h"

#include "../../../sdk/hbc_agent/overlay.c"

/* ext_fields.h, written by test_hbc_agent.py: EXT_FIELDS(F) names every
 * field of ov_ext, read from ov_ui.h. */
#include "ext_fields.h"

extern unsigned long draw_floorf_calls, draw_dim_bytes;   // draw_tu.c
#define draw_sprite_px (draw_floorf_calls / 2)   // two floorf per pixel ov_sprite_at visits

static int frame;
static void (*script)(int frame);
static void on_frame(void *user) {
	(void) user;
	script(++frame);
}

static void on_exit_cb(void *user) {
	(void) user;
	stub_call("on_exit");
}

static void init(void) {
	hbc_agent_config c = { .name = "overlay", .no_network = true, .on_frame = on_frame,
						   .on_exit = on_exit_cb };

	hbc_agent_init(&c);
	memset((void *) (uintptr_t) 0x80100000u, 0x80, 640 * 480 * 2);   // the app's frame, grey
	stub.shown = (void *) (uintptr_t) 0x00100000u;   // the VI's physical address
	stub.wpad_up[0] = true;
}

// One overlay session; the script presses HOME to end it. An overlay that
// leaves, exits or never closes (stub.vsync_limit) ends it with -1.
static s32 session(void (*fn)(int)) {
	int out;

	frame = 0;
	script = fn;
	if ((out = setjmp(stub_out))) {
		printf("  the session ended by longjmp %d (%s) at frame %d\n", out, stub.calls, frame);
		return -1;
	}
	return hbc_agent_home_fb(NULL, (void *) (uintptr_t) 0x80200000u, (void *) (uintptr_t) 0x80300000u);
}

static void close_at_once(int f) {
	if (f == 1)
		hbc_agent_push_keys("h");
}

// ---- hbc_agent_home(): its own framebuffers, and when it opens nothing ----

/* hbc_agent_home() draws into framebuffers of its own wherever the heap
 * gives them (the VI scans MEM1 and MEM2 alike; agent 1.1.6 and before
 * threw away any outside MEM1 and drew over the app's frame instead) and
 * leaves the app's frame as it was. With no framebuffer on screen it opens
 * nothing (-EBUSY); after hbc_agent_stop(), -ENODEV.
 * hbc_agent_push_keys(NULL) presses nothing. */
void test_own(void) {
	const u8 *app = (const u8 *) (uintptr_t) 0x80100000u;
	s32 res = -1;
	int out, i, changed = 0;

	init();
	hbc_agent_push_keys(NULL);
	CHECK(!hbc_agent_home_pending(), "hbc_agent_push_keys(NULL) presses nothing");
	frame = 0;
	script = close_at_once;
	if (!(out = setjmp(stub_out)))
		res = hbc_agent_home(NULL);
	CHECK(!out && res == 0 && frame >= 1, "hbc_agent_home() opens and closes (%d, %d frames)", (int) res, frame);
	CHECK(cost.buffers && !strcmp(cost.buffers, "own"), "it drew into its own buffers (%s)",
		  cost.buffers ? cost.buffers : "none");
	for (i = 0; i < 640 * 480 * 2; ++i)
		changed += app[i] != 0x80;
	CHECK(changed == 0, "the app's frame is as it was (%d bytes changed)", changed);

	stub.shown = NULL;
	CHECK(hbc_agent_home(NULL) == -EBUSY, "no framebuffer on screen: -EBUSY, nothing opened");
	stub.shown = (void *) (uintptr_t) 0x00100000u;
	CHECK(hbc_agent_stop() == 0 && hbc_agent_home(NULL) == -ENODEV, "after hbc_agent_stop(): -ENODEV");
}

// ---- Exit when the reset comes back ----

static void exit_case(int action, const char *reset) {
	char want[128];
	int out;

	stub.calls[0] = 0;
	if (!(out = setjmp(stub_out)))
		act(action, 0, NULL);
	snprintf(want, sizeof(want), "on_exit VIDEO_SetBlack(true) %s agent_reset_only agent_leave ", reset);
	CHECK(out == STUB_OUT_LEAVE && !strcmp(stub.calls, want),
		  "%s, libogc's reset returning: on to the way out (%s)", reset, stub.calls);
	CHECK(stub.prii_at_leave == HBC_PRII_WORD_NONE, "%s: Priiloader's word cleared before the way out", reset);
}

/* An Exit whose hbc_leave() comes back (libogc's reset and STM's failed)
 * leaves for HBC through the way out: libogc has turned interrupts off by
 * then, so the overlay's next frame wait would never end. */
void test_exit(void) {
	int out;

	init();
	exit_case(OVA_SYSMENU, "SYS_ResetSystem(menu)");
	CHECK(stub.prii_at_reset == HBC_PRII_WORD_SYSMENU, "System Menu: hbc_leave() set Priiloader's word first");
	exit_case(OVA_RESTART_WII, "SYS_ResetSystem(restart)");
	exit_case(OVA_POWEROFF, "SYS_ResetSystem(off)");

	stub.calls[0] = 0;
	if (!(out = setjmp(stub_out)))
		act(OVA_HBC, 0, NULL);
	CHECK(out == STUB_OUT_EXIT && !strcmp(stub.calls, "on_exit VIDEO_SetBlack(true) exit(0) "),
		  "The Homebrew Channel: exit(0), no reset (%s)", stub.calls);
}

// ---- Find whose chime does not start ----

/* A Find whose chime cannot start (wiispk_play fails: no remote handle, no
 * memory) says so in a toast and leaves no Find running; one that starts
 * runs, with no toast. */
void test_find(void) {
	ov_run r;

	init();
	memset(&r, 0, sizeof(r));
	run = &r;
	stub.wiispk_play = -1;
	act(OVA_FIND, 0, NULL);
	CHECK(strstr(stub.calls, "wiispk_play") != NULL, "Find plays the chime");
	CHECK(!strcmp(r.ext.toast, "Find: this remote's speaker didn't start") && r.toast_frames == TOAST_FRAMES,
		  "a chime that does not start: the toast (\"%s\")", r.ext.toast);
	CHECK(!fx[0].find_end && !ses.finding[0], "and no Find left running");

	stub.wiispk_play = 0;
	r.ext.toast[0] = 0;
	act(OVA_FIND, 1, NULL);
	CHECK(!r.ext.toast[0] && fx[1].find_end && ses.finding[1], "a chime that starts: Find runs, no toast");
	run = NULL;
}

// ---- A calibration left running when the overlay closes ----

static int cal_chan_open = -2;

static void cal_script(int f) {
	if (f == 1)
		act(OVA_CAL_START, 0, NULL);
	if (f == 10) {
		cal_chan_open = cal_run.chan;
		hbc_agent_push_keys("h");
	}
}

/* Closing the overlay ends a calibration left running, so it does not go on
 * at the next open (counting down its wait, then sampling a remote nobody
 * put down). */
void test_calclose(void) {
	int wait;

	init();
	CHECK(session(cal_script) == 0 && frame > 10, "the overlay opens, calibrates, closes (%d frames)", frame);
	CHECK(cal_chan_open == 0, "Calibrate runs while the overlay is open");
	CHECK(cal_run.chan == -1, "closing the overlay ends the calibration (chan %d)", cal_run.chan);
	wait = cal_run.wait;
	CHECK(session(close_at_once) == 0, "the overlay opens and closes again");
	CHECK(cal_run.wait == wait && cal_run.frames == 0 && !cal[0].valid,
		  "the calibration does not resume at the next open (wait %d, was %d)", cal_run.wait, wait);
}

// ---- Every ov_ext field set ----

static const struct {
	const char *name;
	size_t off, size;
} ext_fields[] = {
#define F(f) { #f, offsetof(ov_ext, f), sizeof(((ov_ext *) 0)->f) },
	EXT_FIELDS(F)
#undef F
};

static int ext_unset;

static void ext_script(int f) {
	size_t i, j;

	if (f == 1) {
		// What the rarer fields need: a Test page, a finished calibration and
		// a toast. Then every byte poisoned, for the next poll() to set.
		act(OVA_TEST_START, 0, NULL);
		act(OVA_CAL_START, 0, NULL);
		cal[0].valid = true;
		memset(&run->ext, 0xa5, sizeof(run->ext));
		toast("hello");
	} else if (f == 2) {
		for (i = 0; i < sizeof(ext_fields) / sizeof(ext_fields[0]); ++i) {
			const u8 *p = (const u8 *) &run->ext + ext_fields[i].off;

			for (j = 0; j < ext_fields[i].size && p[j] == 0xa5; ++j)
				;
			if (j == ext_fields[i].size) {
				printf("  ov_ext.%s is never set\n", ext_fields[i].name);
				ext_unset++;
			}
		}
		hbc_agent_push_keys("h");
	}
}

/* overlay.c sets every field of ov_ext that ov_ui.c reads (an unset
 * `searching` once kept a "Press 1+2..." label that never showed): one
 * frame's poll() over a poisoned ov_ext leaves no field all poison. */
void test_ext(void) {
	init();
	CHECK(session(ext_script) == 0 && frame >= 2, "a session with the Test page and Calibrate");
	CHECK(sizeof(ext_fields) / sizeof(ext_fields[0]) > 30, "%d ov_ext fields checked",
		  (int) (sizeof(ext_fields) / sizeof(ext_fields[0])));
	CHECK(ext_unset == 0, "every ov_ext field set (%d not)", ext_unset);
}

// ---- What a pointer costs ----

#define COST_FRAMES 60

typedef struct {
	u32 draws;
	unsigned long sprite_px, dim_bytes;
} cost_count;

static cost_count mark, idle, pointing;

static void cost_mark(void) {
	mark.draws = cost.frames;
	mark.sprite_px = draw_sprite_px;
	mark.dim_bytes = draw_dim_bytes;
}

static void cost_take(cost_count *out) {
	out->draws = cost.frames - mark.draws;
	out->sprite_px = draw_sprite_px - mark.sprite_px;
	out->dim_bytes = draw_dim_bytes - mark.dim_bytes;
}

// Open, settle, COST_FRAMES frames with no pointer; then a remote points at
// the middle of the screen with a pixel of jitter (a hand is never still),
// settles, and COST_FRAMES frames more.
static void cost_script(int f) {
	WPADData *d = &stub.wpad[0];

	if (f == 60)
		cost_mark();
	if (f == 60 + COST_FRAMES) {
		cost_take(&idle);
		d->ir.valid = 1;
	}
	d->ir.x = 320.f + (f & 1);
	d->ir.y = 240.f;
	if (f == 90 + COST_FRAMES)
		cost_mark();
	if (f == 90 + 2 * COST_FRAMES) {
		cost_take(&pointing);
		hbc_agent_push_keys("h");
	}
}

/* The shape of P1 and P2 (docs/review.md, "HOME overlay speed with a pointer
 * on screen"), counted on the PC: a settled overlay with no pointer draws
 * nothing; with a remote pointing, IR jitter redraws every frame, each a full
 * dim copy of the frozen frame and ov_sprite_at's square around the hand. */
void test_cost(void) {
	u32 size = 640 * 480 * 2;
	// ov_sprite_at's square: radius sqrt(38^2 + 54^2) + 1 = 67 around the hotspot
	unsigned long square = 135 * 135;

	init();
	CHECK(session(cost_script) == 0, "a session with and without a pointer");
	printf("COST idle frames=%d draws=%u dim_bytes=%lu sprite_px=%lu\n", COST_FRAMES, idle.draws,
		   idle.dim_bytes, idle.sprite_px);
	printf("COST pointing frames=%d draws=%u dim_bytes=%lu sprite_px=%lu\n", COST_FRAMES, pointing.draws,
		   pointing.dim_bytes, pointing.sprite_px);
	CHECK(idle.draws == 0 && idle.dim_bytes == 0 && idle.sprite_px == 0,
		  "no pointer: a settled overlay draws nothing");
	CHECK(pointing.draws == COST_FRAMES, "P1: pointing, every frame is drawn (%u of %d)", pointing.draws,
		  COST_FRAMES);
	CHECK(pointing.dim_bytes == (unsigned long) COST_FRAMES * size,
		  "P1: each a full dim copy, %u bytes", (unsigned) size);
	CHECK(pointing.sprite_px == COST_FRAMES * square,
		  "P2: each walks %lu pixels around the hand (%lu a frame)", square,
		  pointing.draws ? pointing.sprite_px / pointing.draws : 0);
}

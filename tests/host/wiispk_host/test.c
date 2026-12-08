// Host test for sdk/wiispk: the WAV reader, resampler, encoder and timer tick.
// Prints key=value lines for tests/host/test_wiispk.py.
//
//   test wav IN.wav   loads a WAV, checks the resampler's low-pass, and
//                     measures the ADPCM encoder against two models of the
//                     speaker's decoder
//   test tick         plays sounds through the timer's tick into a fake
//                     remote and decodes what reached it
//
// The decoder models here are written from the speaker's description, not
// from wiispk.c's tables, so they check the encoder rather than repeat it.

#include <stdbool.h>
#include <stdlib.h>

// realloc that can be made to fail, for the resampler's out-of-memory path.
static bool realloc_fails;
static void *test_realloc(void *p, size_t n) { return realloc_fails ? NULL : realloc(p, n); }
#define realloc test_realloc

#include "../../../sdk/wiispk/wiispk.c"

// What the timer sent to the fake remote: every report that went out, and
// one write to fail (counted from 0; -1 for none) as bte_senddata fails with
// ERR_MEM when it has no buffer.
static u8 sent[64][22];
static int n_sent, writes, fail_at = -1;

// The remote table wiispk.c's host build finds: NULL is "before WPAD_Init".
struct wiimote_t **wiispk_host_remotes;

// Stubs for what the driver half calls.
void *hci_dev;
s32 SYS_CreateAlarm(syswd_t *a) { *a = 1; return 0; }
s32 SYS_SetPeriodicAlarm(syswd_t a, const struct timespec *s, const struct timespec *p, alarmcallback cb,
						 void *arg) { (void) a; (void) s; (void) p; (void) cb; (void) arg; return 0; }
s32 SYS_CancelAlarm(syswd_t a) { (void) a; return 0; }
u64 gettime(void) { return 0; }
int wiiuse_io_write(struct wiimote_t *wm, ubyte *b, int n) {
	(void) wm;
	if (writes++ == fail_at)
		return -1;
	if (n_sent < 64)
		memcpy(sent[n_sent++], b, n);
	return 0;
}
int wiiuse_sendcmd(struct wiimote_t *wm, ubyte t, ubyte *m, int n, cmd_blk_cb cb) {
	(void) wm; (void) t; (void) m; (void) n; (void) cb; return 0;
}
int wiiuse_write_data(struct wiimote_t *wm, u32 a, ubyte *d, u8 n, cmd_blk_cb cb) {
	(void) wm; (void) a; (void) d; (void) n; (void) cb; return 0;
}
void wiiuse_status(struct wiimote_t *wm, cmd_blk_cb cb) { (void) wm; (void) cb; }
s8 hci_sniff_mode(struct bd_addr *b, u16 a, u16 c, u16 d, u16 e) { (void) b; (void) a; (void) c; (void) d; (void) e; return 0; }
s32 WPAD_Rumble(s32 c, int s) { (void) c; (void) s; return 0; }
s32 WPAD_Probe(s32 c, u32 *t) { (void) c; (void) t; return WPAD_ERR_NONE; }
s32 WPAD_IsSpeakerEnabled(s32 c) { (void) c; return -1; }

// The level of one frequency, by Goertzel, as RMS.
static double level(const s16 *x, u32 n, double f, double rate) {
	double w = 2 * 3.14159265358979 * f / rate, k = 2 * cos(w), s1 = 0, s2 = 0;
	u32 i;

	for (i = 0; i < n; ++i) {
		double s0 = x[i] + k * s1 - s2;

		s2 = s1;
		s1 = s0;
	}
	return sqrt(s1 * s1 + s2 * s2 - k * s1 * s2) / n * sqrt(2.0);
}

// Yamaha ADPCM's step multipliers in 1/256ths, for magnitudes 0 to 7.
static const int yamaha_scale[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };

// Decoder models: shift-and-add (the speaker's hardware: an eighth of the
// step, plus the step, half and quarter for m's bits 2, 1, 0), and the
// (2m+1)/8 form Dolphin and ffmpeg use.
static int decode(int *pred, int *step, u8 nib, bool shift_add) {
	int m = nib & 7, s = *step, d, v;

	d = shift_add ? s / 8 + (m >> 2) * s + ((m >> 1) & 1) * (s / 2) + (m & 1) * (s / 4) : s * (2 * m + 1) / 8;
	v = *pred + (nib & 8 ? -d : d);
	*pred = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
	v = s * yamaha_scale[m] / 256;
	*step = v < 127 ? 127 : v > 24576 ? 24576 : v;
	return *pred;
}

// libogc's encoder (wiiuse/speaker.c), for comparison.
static u8 libogc_encode(int *pred, int *step, int sample) {
	static const int diff[16] = { 1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15 };
	int delta = sample - *pred, a = delta < 0 ? -delta : delta;
	int nib = (a * 4 / *step > 7 ? 7 : a * 4 / *step) + (delta < 0) * 8, v;

	v = *pred + *step * diff[nib] / 8;
	*pred = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
	v = *step * yamaha_scale[nib & 7] / 256;
	*step = v < 127 ? 127 : v > 24576 ? 24576 : v;
	return (u8) nib;
}

static double snr(const s16 *x, u32 n, bool ours, bool shift_add) {
	coder co = { 0, 127 };
	int pred = 0, step = 127, ep = 0, es = 127;
	double sig = 0, err = 0;
	u32 i;

	for (i = 0; i < n; ++i) {
		u8 nib = ours ? encode(&co, x[i]) : libogc_encode(&ep, &es, x[i]);
		int y = decode(&pred, &step, nib, shift_add);

		sig += (double) x[i] * x[i];
		err += (double) (x[i] - y) * (x[i] - y);
	}
	return 10 * log10(sig / (err + 1));
}

static int test_wav(const char *path) {
	u32 n = 0, i;
	s16 *pcm;
	int peak = 0;

	pcm = wiispk_load_wav(path, 60, &n);
	if (!pcm) {
		printf("error=%d\n", errno);
		return 1;
	}
	for (i = 0; i < n; ++i)
		if (abs(pcm[i]) > peak)
			peak = abs(pcm[i]);
	printf("samples=%u\npeak=%d\n", n, peak);
	if (n < 2400)
		return 0;
	// Skip the filter's edges.
	printf("tone_1000=%.1f\n", level(pcm + 600, n - 1200, 1000, 6000));
	printf("alias_1400=%.1f\n", level(pcm + 600, n - 1200, 1400, 6000));
	printf("snr_ours_shiftadd=%.1f\nsnr_ours_ffmpeg=%.1f\n", snr(pcm, n, true, true), snr(pcm, n, true, false));
	printf("snr_libogc_shiftadd=%.1f\nsnr_libogc_ffmpeg=%.1f\n", snr(pcm, n, false, true), snr(pcm, n, false, false));
	free(pcm);
	return 0;
}

// Plays two sounds on remote 0 through wiispk_play, wiispk_update and the
// timer's tick, decodes every report that reached the remote as the speaker
// would, and prints whether the decoder ended where the encoder did.
static void tick_run(const char *name, u32 n1, u32 n2, int fail) {
	static struct wiimote_t fake;
	static struct wiimote_t *table[4];
	static s16 sound[2][400];
	u32 count[2] = { n1, n2 }, i;
	int pred = 0, step = 127, s, r, k, guard;

	memset(spk, 0, sizeof(spk));
	timer_on = false;
	n_sent = writes = 0;
	fail_at = fail;
	for (s = 0; s < 2; ++s)
		for (i = 0; i < count[s]; ++i)
			sound[s][i] = (s16) (9000 * sin(i * (s ? 0.31 : 0.17)) + 3000 * sin(i * 1.3));
	fake.unid = 0;
	fake.state = ST_CONNECTED;
	table[0] = &fake;
	remotes = NULL;
	wiispk_host_remotes = NULL;      // before WPAD_Init: nothing to find
	printf("%s_init_early=%d\n", name, wiispk_init());
	wiispk_host_remotes = table;     // WPAD_Init has run
	printf("%s_found_later=%d\n", name, wiispk_wiimote(0) == &fake);
	for (s = 0; s < 2; ++s) {
		wiispk_play(0, sound[s], count[s], WIISPK_ADPCM);
		wiispk_update();     // set-up acknowledged: "play"
		wiispk_update();     // ready: the sound starts
		for (guard = 0; wiispk_busy(0) && guard < 100; ++guard)
			tick(0, NULL);
	}
	for (r = 0; r < n_sent; ++r) {
		int bytes = sent[r][1] >> 3;

		for (k = 0; k < bytes; ++k) {
			decode(&pred, &step, sent[r][2 + k] >> 4, true);
			decode(&pred, &step, sent[r][2 + k] & 15, true);
		}
	}
	printf("%s_in_step=%d\n", name, pred == spk[0].co.predicted && step == spk[0].co.step);
	printf("%s_reports=%d\n%s_sent=%u\n%s_skipped=%u\n", name, n_sent, name, spk[0].stats.sent, name,
		   spk[0].stats.skipped);
}

// Each refused call: whether it returned NULL, and errno.
static void refused(const char *name, s16 *got) {
	printf("%s_null=%d\n%s_errno=%d\n", name, got == NULL, name, got ? 0 : errno);
	free(got);
}

// Bad arguments and running out of memory; argv[2] is a valid WAV.
static int test_errors(const char *wav) {
	static s16 in[20000];
	u32 n = 99;

	errno = 0;
	refused("rate0", wiispk_resample(in, 100, 0, 6000, &n));
	errno = 0;
	refused("max0", wiispk_load_wav(wav, 0, &n));
	errno = 0;
	refused("maxneg", wiispk_load_wav(wav, -1, &n));
	errno = 0;
	realloc_fails = true;     // past the first 6000 output samples
	refused("nomem", wiispk_resample(in, 20000, 6000, 6000, &n));
	realloc_fails = false;
	return 0;
}

int main(int argc, char **argv) {
	if (argc > 2 && !strcmp(argv[1], "wav"))
		return test_wav(argv[2]);
	if (argc > 2 && !strcmp(argv[1], "errors"))
		return test_errors(argv[2]);
	if (argc > 1 && !strcmp(argv[1], "tick")) {
		tick_run("odd", 101, 77, -1);     // odd counts: a padding nibble ends each sound
		tick_run("fail", 120, 80, 1);     // the second report's write fails
		printf("bad_chan=%d\n", wiispk_play(-1, (s16 *) sent, 2, 0) == -1 && wiispk_play(4, (s16 *) sent, 2, 0) == -1 &&
								 !wiispk_busy(-1) && !wiispk_busy(4) && wiispk_wiimote(4) == NULL);
		return 0;
	}
	return 2;
}

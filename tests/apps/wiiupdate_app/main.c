// Read-only test of sdk/wiiupdate's HTTPS on a Wii (tests/wii/wii_wiiupdate.py
// drives it). No update signature is checked (there is no signed release),
// nothing is installed, and nothing is written to the NAND.
//
// Steps, each timed with gettime() and reported as
//   RESULT <n> <name> PASS|FAIL ms=<ms> <detail>
//   1 net_init
//   2 entropy (what the random seed was made of; the gather itself runs
//     inside wiiupdate_open, so its time is step 3's)
//   3 wiiupdate_open on a MEM2 region
//   4 GET api.github.com releases/latest, parsed with release.c
//   5 GET SHA256SUMS of release v1.15.0 through the redirect chain
//   6 the RTC's year
//   7 a host off the allowlist is refused before any connect
//   8 wiiupdate_close
//   9 memory before and after
//
// Every line goes to the TV and to sd:/wiiupdate_test/result.txt, which ends
// in "done". The app returns to HBC's reload stub.

#include <gccore.h>
#include <fat.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "wiiupdate.h"

extern void __exception_setreload(int t);

#define RELEASE_URL "https://api.github.com/repos/Monsterray/hbc-reborn/releases/latest"
#define SUMS_URL "https://github.com/Monsterray/hbc-reborn/releases/download/v1.15.0/SHA256SUMS"
#define JSON_MAX (512 * 1024)
#define DOWNLOAD_MAX (64 * 1024)
#define REGION_SIZE (WIIUPDATE_HEAP_SIZE + JSON_MAX + DOWNLOAD_MAX + 64)

static FILE *report;

static void say(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	if (report) {
		va_start(ap, fmt);
		vfprintf(report, fmt, ap);
		va_end(ap);
		fflush(report);
	}
}

static u32 ms_since(u64 t0)
{
	return (u32)ticks_to_millisecs(gettime() - t0);
}

static void mem(const char *when)
{
	struct mallinfo mi = mallinfo();

	say("MEM %s: MEM1 arena free %u, MEM2 arena free %u, malloc in use %u free %u\n", when,
	    (unsigned)((u32)SYS_GetArena1Hi() - (u32)SYS_GetArena1Lo()),
	    (unsigned)((u32)SYS_GetArena2Hi() - (u32)SYS_GetArena2Lo()),
	    (unsigned)mi.uordblks, (unsigned)mi.fordblks);
}

static void result(int n, const char *name, bool ok, u32 ms, const char *fmt, ...)
{
	char detail[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(detail, sizeof detail, fmt, ap);
	va_end(ap);
	say("RESULT %d %s %s ms=%u %s\n", n, name, ok ? "PASS" : "FAIL", (unsigned)ms, detail);
}

typedef struct {
	u8 *data;
	u32 len, max;
	s64 length;	// what on_length was told
} buffer;

static int to_buffer(void *ctx, const u8 *data, size_t len)
{
	buffer *b = ctx;

	if (len >= b->max - b->len)
		return -1;
	memcpy(b->data + b->len, data, len);
	b->len += len;
	return 0;
}

static int on_length(void *ctx, s64 len)
{
	buffer *b = ctx;

	b->length = len;
	return 0;
}

// The assets of a GitHub release object: each "name" after "assets" and the
// "size" that follows it. The parse that matters is release.c's (it needs a
// signature asset beside the WAD, which no release has yet); this is only
// to show what the reply held.
static void list_assets(const char *json)
{
	const char *p = strstr(json, "\"assets\"");

	while (p && (p = strstr(p, "\"name\":\""))) {
		char name[96];
		const char *e, *s;
		size_t n;

		p += 8;
		e = strchr(p, '"');
		if (!e)
			break;
		n = (size_t)(e - p) < sizeof name - 1 ? (size_t)(e - p) : sizeof name - 1;
		memcpy(name, p, n);
		name[n] = 0;
		s = strstr(e, "\"size\":");
		say("  asset %s, size %lu\n", name, s ? strtoul(s + 7, NULL, 10) : 0ul);
		p = e;
	}
}

int main(void)
{
	static wiiupdate_release rel;
	buffer b;
	void *xfb;
	GXRModeObj *rmode;
	u64 t0;
	u8 *region = NULL;
	void *old_arena2hi = NULL;
	u32 ms;
	int r, fails = 0;
	char *json;

	__exception_setreload(5);
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	if (fatInitDefault()) {
		mkdir("sd:/wiiupdate_test", 0777);
		report = fopen("sd:/wiiupdate_test/result.txt", "w");
	}
	say("wiiupdate_app: IOS %d\n", IOS_GetVersion());
	mem("before");

	// 1. net_init
	t0 = gettime();
	r = net_init();
	ms = ms_since(t0);
	{
		u32 ip = net_gethostip();

		result(1, "net_init", r >= 0, ms, "r=%d ip=%u.%u.%u.%u", r, (unsigned)(ip >> 24),
		       (unsigned)((ip >> 16) & 255), (unsigned)((ip >> 8) & 255), (unsigned)(ip & 255));
	}
	if (r < 0) {
		fails++;
		goto finish;
	}

	// 3 first (the entropy gather is inside it); 2 reports what it made.
	// The top of MEM2, as channelapp's blob.c takes it; given back at the end.
	old_arena2hi = SYS_GetArena2Hi();
	region = (u8 *)(((u32)old_arena2hi - REGION_SIZE) & ~31u);
	SYS_SetArena2Hi(region);
	t0 = gettime();
	r = region ? wiiupdate_open(region, WIIUPDATE_HEAP_SIZE) : WIIUPDATE_ERR_MEMORY;
	ms = ms_since(t0);
	{
		const wiiupdate_entropy_stats *e = wiiupdate_entropy_stats_get();

		result(2, "entropy", e->gathers > 0 && !e->failed_closed && e->sources_ok >= 2, 0,
		       "gathers=%u samples=%u distinct_deltas=%u sources_ok=%u failed_closed=%u "
		       "nand_reads=%u isfs_init=%d isfs_err=%d device_id_res=%d id=%08x mac_res=%d mac_nonzero=%u es_sign=%d",
		       (unsigned)e->gathers, (unsigned)e->jitter_samples, (unsigned)e->distinct_deltas,
		       (unsigned)e->sources_ok, (unsigned)e->failed_closed,
		       (unsigned)e->isfs_reads_ok, (int)e->isfs_init_result, (int)e->isfs_last_error,
		       (int)e->device_id_result, (unsigned)e->device_id, (int)e->mac_result,
		       (unsigned)e->mac_nonzero, (int)e->es_sign_result);
	}
	result(3, "wiiupdate_open", r == 0, ms, "r=%d (%s) region %u bytes at %p", r,
	       wiiupdate_error_text(r), (unsigned)REGION_SIZE, region);
	if (r != 0) {
		fails++;
		goto finish;
	}

	// 4. releases/latest, parsed with release.c. It reads an array, so the
	// object is wrapped in [ ].
	json = (char *)region + WIIUPDATE_HEAP_SIZE;
	json[0] = '[';
	b.data = (u8 *)json + 1;
	b.len = 0;
	b.max = JSON_MAX - 2;
	b.length = -2;
	t0 = gettime();
	r = wiiupdate_https_get(RELEASE_URL, "application/vnd.github+json", to_buffer, on_length, &b,
				&(volatile int){ 0 });
	ms = ms_since(t0);
	result(4, "https_get releases/latest", r == 0 && b.len > 100 && ms < 8000, ms,
	       "r=%d (%s) mbedtls=%d flags=0x%x hops=%d status=%d host=%s bytes=%u content-length=%d", r,
	       wiiupdate_error_text(r), wiiupdate_last_mbedtls_error(), (unsigned)wiiupdate_last_verify_flags(),
	       wiiupdate_last_hops(), wiiupdate_last_status(), wiiupdate_last_host(), (unsigned)b.len, (int)b.length);
	if (r == 0) {
		char *t;

		b.data[b.len] = ']';
		b.data[b.len + 1] = 0;
		t = strstr(json, "\"tag_name\":\"");
		say("  tag_name %.*s\n", t ? (int)strcspn(t + 12, "\"") : 0, t ? t + 12 : "");
		list_assets(json);
		memset(&rel, 0, sizeof rel);
		r = wiiupdate_newest_release(json, "-OHBC.wad", &rel);
		say("  wiiupdate_newest_release: %d, tag %s, wad_size %u, wad_url %s, sig_url %s\n", r, rel.tag,
		    (unsigned)rel.wad_size, rel.wad_url, rel.sig_url);
		say("  (nonzero is expected until a release carries a .sig asset)\n");
	} else {
		fails++;
	}

	// 5. the redirect chain, into memory
	b.data = region + WIIUPDATE_HEAP_SIZE + JSON_MAX;
	b.len = 0;
	b.max = DOWNLOAD_MAX;
	b.length = -2;
	t0 = gettime();
	r = wiiupdate_https_get(SUMS_URL, "application/octet-stream", to_buffer, on_length, &b,
				&(volatile int){ 0 });
	ms = ms_since(t0);
	b.data[b.len < b.max ? b.len : b.max - 1] = 0;
	result(5, "https_get SHA256SUMS", r == 0 && b.len == 348 && b.length == 348 &&
	       strstr((char *)b.data, "hbc-reborn-1.15.0-OHBC.wad") && wiiupdate_last_hops() >= 1 && ms < 10000,
	       ms, "r=%d (%s) mbedtls=%d hops=%d status=%d final host=%s bytes=%u content-length=%d (348 expected)", r,
	       wiiupdate_error_text(r), wiiupdate_last_mbedtls_error(), wiiupdate_last_hops(),
	       wiiupdate_last_status(), wiiupdate_last_host(), (unsigned)b.len, (int)b.length);
	if (r == 0)
		say("  first line: %.80s\n", (char *)b.data);
	else
		fails++;

	// 6. the RTC
	{
		time_t now = time(NULL);
		struct tm *tm = gmtime(&now);

		result(6, "rtc year", now >= WIIUPDATE_CLOCK_MIN && now < WIIUPDATE_CLOCK_MAX, 0,
		       "unix %lld = %04d-%02d-%02d %02d:%02d:%02d UTC", (long long)now, tm->tm_year + 1900,
		       tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec);
	}

	// 7. off the allowlist: refused with no connect (last host stays empty)
	{
		static const char *const bad[] = {
			"https://example.com/",
			"https://api.github.com.evil.com/",
			"http://github.com/Monsterray/hbc-reborn",
			"https://github.com:8443/x",
		};
		unsigned i;
		bool ok = true;

		t0 = gettime();
		for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
			r = wiiupdate_https_get(bad[i], NULL, to_buffer, NULL, &b, &(volatile int){ 0 });
			say("  %s: %d (%s), host contacted: \"%s\"\n", bad[i], r, wiiupdate_error_text(r),
			    wiiupdate_last_host());
			ok = ok && r == WIIUPDATE_ERR_URL && !wiiupdate_last_host()[0];
		}
		ms = ms_since(t0);
		result(7, "allowlist refusal", ok && ms < 200, ms, "%u URLs", (unsigned)(sizeof bad / sizeof bad[0]));
		if (!ok)
			fails++;
	}

	// 8. close
	t0 = gettime();
	wiiupdate_close();
	result(8, "wiiupdate_close", true, ms_since(t0), "");

finish:
	if (old_arena2hi)
		SYS_SetArena2Hi(old_arena2hi);
	mem("after");
	say("fails: %d\n", fails);
	say("done\n");
	if (report) {
		fclose(report);
		fatUnmount("sd:");
	}
	return 0;
}

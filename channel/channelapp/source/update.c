// Updates of the installed channel from this project's GitHub releases,
// through sdk/wiiupdate (libwiiupdate, rewritten for HBC).
//
// Once the network is up, main.c starts a check: a thread asks GitHub for
// the latest releases and picks the highest-numbered one with a WAD for
// this channel's title ID (hbc-reborn-1.13.0-OHBC.wad, or -LULZ.wad for a build
// over the original channel). If it is newer than this build, main.c calls
// update_execute(), which asks, downloads the WAD into memory, checks it
// and installs it through ES, as RiftWii's channel installer does, with
// HBC's own dialogs: the question, then a progress bar for each step.
// Then HBC starts again, as the new version.
//
// Only the installed channel checks: a DOL started some other way is not
// what the WAD would replace. Options has a switch for the check
// (settings.check_updates; main.c).
//
// What is installed has to come from the project: the release carries a
// detached signature beside the WAD (hbc-reborn-1.13.0-OHBC.wad.sig), checked
// against UPDATE_PUBLIC_KEY, built into HBC, before anything is installed.
// The WAD's ticket and TMD must both be for this channel's title ID and its
// version newer than the installed one (wiiupdate_wad_install refuses
// otherwise). With the key all zeros no signature could pass: there is no
// check and no download. The servers' certificates are checked, dates
// included, so a Wii with a wrong clock gets an error, not an update. IOS's
// signature check, which ES needs lifted for a release's fakesigned WAD, is
// lifted only around the install and only through nandperm.c, which shares
// the lock with the play log and the Mii faces.

#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"

#ifdef ENABLE_UPDATES

#include "view.h"
#include "dialogs.h"
#include "i18n.h"
#include "nandperm.h"
#include "blob.h"
#include "title.h"
#include "controls.h"
#include "wiiupdate.h"

#include "update.h"

#define UPDATE_RELEASES "https://api.github.com/repos/" UPDATE_OWNER "/" UPDATE_REPO "/releases?per_page=10"
#define UPDATE_MAX_JSON (512 * 1024)
#define UPDATE_MAX_WAD (16 * 1024 * 1024)
#define UPDATE_SIG_SIZE WIIUPDATE_SIG_SIZE

static const u8 update_key[WIIUPDATE_KEY_SIZE] = UPDATE_PUBLIC_KEY;

// config.h leaves X and Y all zeros until the project has made its key; no
// signature could pass, so nothing is checked or downloaded.
#define key_is_set() wiiupdate_key_is_set(update_key)
#define UPDATE_MSG_SIZE 4096
#define UPDATE_CANCEL_WAIT_MS 500

// ---- MEM2 for a worker: one blob, taken on the main thread ----
//
// The TLS heap (wiiupdate_open) and the buffers the worker fills share one
// blob_alloc() region, so the big buffers are not in MEM1's heap. blob.c is a
// stack: the region is taken before a worker starts and given back, once it
// has been joined, before anything allocated after it.

static u8 *region;

static bool region_take(size_t size) {
	region = blob_alloc(size);
	return region != NULL;
}

static void region_give(void) {
	blob_free(region);
	region = NULL;
}

// ---- One worker thread at a time, its stack on the heap ----

static lwp_t worker = LWP_THREAD_NULL;
static u8 *worker_stack;
static volatile bool working;
static volatile int cancel;
// A worker that update_cancel gave up on: it is stuck in a DNS request, which
// can not be cancelled. Its stack, region and buffers stay as they are until
// it returns (reap_parked), as it still uses them.
static bool parked;

static void log_error(const char *what) {
	const wiiupdate_entropy_stats *e = wiiupdate_entropy_stats_get();
	int err = wiiupdate_last_error();

	hlog("%s: %s (%d, mbedTLS %d, verify flags 0x%x)\n", what, wiiupdate_error_text(err), err,
		 wiiupdate_last_mbedtls_error(), wiiupdate_last_verify_flags());
	hlog("Update: entropy: %u gathers, %u samples, %u distinct deltas, %u NAND reads; "
		 "device id %d, mac %d, es_sign %d\n", e->gathers, e->jitter_samples, e->distinct_deltas,
		 e->isfs_reads_ok, e->device_id_result, e->mac_result, e->es_sign_result);
}

static bool worker_start(void *(*func)(void *)) {
	worker_stack = memalign(32, UPDATE_THREAD_STACKSIZE);
	if (!worker_stack)
		return false;
	working = true;
	if (LWP_CreateThread(&worker, func, NULL, worker_stack, UPDATE_THREAD_STACKSIZE,
						 UPDATE_THREAD_PRIO) < 0) {
		working = false;
		free(worker_stack);
		worker_stack = NULL;
		return false;
	}
	return true;
}

// Once working has gone false.
static void worker_join(void) {
	LWP_JoinThread(worker, NULL);
	worker = LWP_THREAD_NULL;
	free(worker_stack);
	worker_stack = NULL;
}

// ---- The check ----

typedef enum {
	UPDATE_IDLE = 0,
	UPDATE_CHECKING,
	UPDATE_NONE,
	UPDATE_FOUND
} update_state;

static update_state us = UPDATE_IDLE;
static wiiupdate_release *found;
// The worker's answer; update_busy() moves it to us once the thread is done.
static volatile bool found_newer;

typedef struct {
	u8 *data;
	u32 len, max;
} buffer;

static int to_buffer(void *ctx, const u8 *data, size_t len) {
	buffer *b = ctx;

	// One byte stays free, for the JSON's terminating 0.
	if (!b->data || len >= b->max - b->len)
		return -1;
	memcpy(b->data + b->len, data, len);
	b->len += len;
	return 0;
}

// The WAD's name ends in the title's four characters: "-OHBC.wad".
static void wad_suffix(char *out) {
	u32 t = (u32) MY_TITLEID;

	sprintf(out, "-%c%c%c%c.wad", t >> 24, (t >> 16) & 0xff, (t >> 8) & 0xff, t & 0xff);
}

// The region: the TLS heap, then the JSON.
static void *check_func(void *arg) {
	buffer b = { region + WIIUPDATE_HEAP_SIZE, 0, UPDATE_MAX_JSON };
	char suffix[16];
	bool newer = false;

	wad_suffix(suffix);
	if (wiiupdate_open(region, WIIUPDATE_HEAP_SIZE) == 0) {
		if (wiiupdate_https_get(UPDATE_RELEASES, "application/vnd.github+json", to_buffer, NULL,
								&b, &cancel) == 0) {
			b.data[b.len] = 0;
			if (wiiupdate_newest_release((const char *) b.data, suffix, found) == 0) {
				hlog("Update check: newest release %s\n", found->tag);
				newer = wiiupdate_compare_versions(found->tag, CHANNEL_VERSION_STR) > 0;
			} else {
				hlog("Update check: no release with a %s\n", suffix);
			}
		} else if (wiiupdate_last_error() != WIIUPDATE_ERR_CANCELLED) {
			log_error("Update check: GitHub did not answer");
		}
		wiiupdate_close();
	} else {
		log_error("Update check: no TLS session");
	}
	found_newer = newer;
	working = false;
	return NULL;
}

// A parked worker that has since returned is joined and its memory given
// back. The region only if nothing newer holds MEM2 above it.
static void reap_parked(void) {
	if (!parked || working)
		return;
	worker_join();
	if (blob_try_free(region)) {
		region = NULL;
		free(found);
		found = NULL;
		parked = false;
	}
}

bool update_signal(void) {
	reap_parked();
	if (parked || us != UPDATE_IDLE || working || title_get_id() != MY_TITLEID || !key_is_set())
		return false;
	found = malloc(sizeof(*found));
	if (!found)
		return false;
	cancel = 0;
	found_newer = false;
	us = UPDATE_CHECKING;
	if (!region_take(WIIUPDATE_HEAP_SIZE + UPDATE_MAX_JSON + 1) || !worker_start(check_func)) {
		if (region)
			region_give();
		us = UPDATE_NONE;
		free(found);
		found = NULL;
		return false;
	}
	return true;
}

bool update_busy(bool *update_available) {
	if (us != UPDATE_CHECKING)
		return false;
	if (working)
		return true;
	worker_join();
	region_give();
	us = found_newer ? UPDATE_FOUND : UPDATE_NONE;
	*update_available = us == UPDATE_FOUND;
	if (!*update_available) {
		free(found);
		found = NULL;
	}
	return false;
}

// ---- Download and install ----

static buffer wad, sig;
static volatile u32 step_done, step_total;
static char install_error[128];

// The WAD's buffer was sized from the API's size (install()); a reply longer
// than that is refused here, before a byte is stored. A chunked reply (-1)
// has no size: to_buffer stops it at the end of the buffer.
static int on_length(void *ctx, s64 len) {
	if (len > 0 && len >= (s64) wad.max)
		return -1;
	if (len > 0)
		step_total = (u32) len;
	return 0;
}

static int to_wad(void *ctx, const u8 *data, size_t len) {
	if (to_buffer(ctx, data, len) < 0)
		return -1;
	step_done = wad.len;
	return 0;
}

static volatile bool download_ok;

// The signature first (64 bytes), then the WAD, whose progress is shown.
static void *download_func(void *arg) {
	download_ok = false;
	if (wiiupdate_open(region, WIIUPDATE_HEAP_SIZE) == 0) {
		download_ok = wiiupdate_https_get(found->sig_url, "application/octet-stream", to_buffer,
										  NULL, &sig, &cancel) == 0 && sig.len == UPDATE_SIG_SIZE &&
					  wiiupdate_https_get(found->wad_url, "application/octet-stream", to_wad,
										  on_length, &wad, &cancel) == 0;
		if (!download_ok && wiiupdate_last_error() != WIIUPDATE_ERR_CANCELLED)
			log_error("Update: download failed");
		wiiupdate_close();
	} else {
		log_error("Update: no TLS session");
	}
	working = false;
	return NULL;
}

static void on_install(void *ctx, u32 done, u32 total) {
	step_done = done;
	step_total = total;
}

static volatile bool install_ok;

// The signature is checked here and the WAD parsed and its version compared,
// all before IOS is touched; the lift is only around the install itself.
static void *install_func(void *arg) {
	int lifted;

	install_ok = false;
	if (wiiupdate_verify(update_key, sig.data, sig.len, wad.data, wad.len) < 0) {
		snprintf(install_error, sizeof(install_error), "%s", "the signature is not valid");
	} else if (wiiupdate_wad_check(wad.data, wad.len, MY_TITLEID, install_error,
								   sizeof(install_error)) < 0) {
		// Not newer than what is installed (or not for this channel): refused
		// before IOS is patched, with install_error saying why.
	} else if (!(lifted = nand_sigcheck_lift())) {
		snprintf(install_error, sizeof(install_error), "IOS can not be patched: %s", nand_sigcheck_refusal());
	} else {
		hlog("Update: %d signature check sites lifted\n", lifted);
		install_ok = wiiupdate_wad_install(wad.data, wad.len, MY_TITLEID, on_install, NULL,
										   install_error, sizeof(install_error)) == 0;
		nand_sigcheck_restore();
	}
	working = false;
	return NULL;
}

// Runs func on the worker while a progress bar shows its steps; the bar
// appears once step_total is known. A download's caption says its size.
// The power button or Reset stops a download; an install is let finish.
static void run_with_progress(view *sub_view, void *(*func)(void *), bool download) {
	static char caption[64];
	view *v = NULL;

	step_done = step_total = 0;
	if (!worker_start(func))
		return;
	while (working) {
		if (download && main_exit_asked())
			cancel = 1;
		if (!v && step_total) {
			if (download)
				snprintf(caption, sizeof(caption), _("Downloading Update (%u kB)"),
						 step_total / 1024);
			else
				snprintf(caption, sizeof(caption), "%s", _("Installing Update"));
			v = dialog_progress(sub_view, caption, NULL, step_total);
			dialog_fade(v, true);
		}
		if (v)
			dialog_set_progress(v, step_done);
		view_plot(v ? v : sub_view, DIALOG_MASK_COLOR, NULL, NULL, NULL);
	}
	worker_join();
	if (v)
		dialog_fade(v, false);
}

static volatile bool installing;

static bool update_failed(view *sub_view, const char *text) {
	show_message_timed(sub_view, DLGMT_ERROR, DLGB_OK, text, 0, NET_POPUP_TIMEOUT_S);
	return false;
}

static bool install(view *sub_view) {
	static char text[UPDATE_MSG_SIZE];
	wiiupdate_wad w;
	s32 installed;

	// One MEM2 region: the TLS heap, the signature, the WAD. The WAD's size is
	// the API's (found->wad_size), at most UPDATE_MAX_WAD; a release that says
	// none, or too much, is not downloaded. The reply's Content-Length has to
	// fit it (on_length).
	if (!found->wad_size || found->wad_size > UPDATE_MAX_WAD) {
		hlog("Update: the release gives a WAD size of %u\n", found->wad_size);
		return update_failed(sub_view, _("Download failed"));
	}
	if (!region_take(WIIUPDATE_HEAP_SIZE + 4096 + found->wad_size + 1))
		return update_failed(sub_view, _("Download failed"));
	sig.data = region + WIIUPDATE_HEAP_SIZE;
	sig.len = 0;
	sig.max = UPDATE_SIG_SIZE + 1;
	wad.data = region + WIIUPDATE_HEAP_SIZE + 4096;
	wad.len = 0;
	wad.max = found->wad_size + 1;
	download_ok = false;
	run_with_progress(sub_view, download_func, true);
	hlog("Update: downloaded %u bytes of %s\n", wad.len, found->wad_url);
	if (!download_ok || wad.len != found->wad_size) {
		snprintf(text, sizeof(text), "%s (%s)", _("Download failed"),
				 wiiupdate_error_text(wiiupdate_last_error()));
		return update_failed(sub_view, text);
	}

	// Not the install's own check of the signature (install_func), but
	// before the progress bar: a WAD that is not this channel is not worth
	// checking. That it is newer than what is installed is
	// wiiupdate_wad_install's check.
	installed = wiiupdate_title_version(MY_TITLEID);
	if (wiiupdate_wad_parse(wad.data, wad.len, &w) < 0 || w.title_id != MY_TITLEID) {
		hlog("Update: the WAD is not one to install (title %016llx, version %u, installed %d)\n",
			 w.title_id, w.version, installed);
		return update_failed(sub_view, _("The update is not for this channel."));
	}

	hlog("Update: installing version %u over %d\n", w.version, installed);
	install_error[0] = 0;
	run_with_progress(sub_view, install_func, false);
	if (!install_ok) {
		hlog("Update: install failed: %s\n", install_error);
		snprintf(text, sizeof(text), _("The update could not be installed (%s). "
									   "The Homebrew Channel is unchanged."), install_error);
		return update_failed(sub_view, text);
	}
	hlog("Update: installed %s\n", found->tag);
	snprintf(text, sizeof(text), _("The Homebrew Channel %s is installed. "
								   "It will now start again."), found->tag);
	show_message_timed(sub_view, DLGMT_INFO, DLGB_OK, text, 0, NET_POPUP_TIMEOUT_S);
	return true;
}

bool update_execute(view *sub_view) {
	static char text[UPDATE_MSG_SIZE];
	bool ok = false;

	if (us != UPDATE_FOUND || !found)
		return false;
	us = UPDATE_NONE;

	snprintf(text, sizeof(text), _("An update to the Homebrew Channel "
				"(version %s, replacing the installed version %s) "
				"is available for installation, do you want "
				"to update now?\n\n"
				"Release notes:\n\n%s"),
				found->tag, CHANNEL_VERSION_STR, found->notes);

	if (show_message_timed(sub_view, DLGMT_CONFIRM, DLGB_YESNO, text, 0,
						   NET_POPUP_TIMEOUT_S) == 0)
	{
		installing = true;
		ok = install(sub_view);
		installing = false;
	}

	wad.data = sig.data = NULL;
	if (region)
		region_give();
	free(found);
	found = NULL;
	return ok;
}

// Stops what the worker is doing, a request or a download (it notices
// within a quarter second), and waits for it. An install is not stopped:
// it goes on to its end, or to its failure, and leaves the channel as it
// was or as the new version.
void update_cancel(void) {
	u64 start = gettime();

	// install() runs on the main thread, which is also the only caller of
	// this; the check makes sure a cancel never reaches an install.
	if (installing)
		return;
	cancel = 1;
	us = UPDATE_NONE;
	if (parked) {
		reap_parked();
		return;
	}
	if (worker == LWP_THREAD_NULL)
		return;
	// Bounded: a worker in a DNS request does not look at cancel until the
	// answer comes. Then it is left, with its stack, region and buffers.
	while (working && ticks_to_millisecs(diff_ticks(start, gettime())) < UPDATE_CANCEL_WAIT_MS)
		usleep(5000);
	if (working) {
		hlog("Update: the worker did not stop; left to finish alone\n");
		parked = true;
		return;
	}
	worker_join();
	wad.data = sig.data = NULL;
	if (region)
		region_give();
	free(found);
	found = NULL;
}


#endif

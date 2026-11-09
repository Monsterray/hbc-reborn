// Updates from GitHub releases, installed as a WAD: a rewrite of libwiiupdate
// (github.com/quatric/libwiiupdate) for HBC's channel, which updates itself
// as a title rather than as files on the SD card. See README.md.
//
//  - https.c: an HTTPS GET over libogc's sockets, TLS 1.2 through the
//    mbedTLS in mbedtls/ (configured by hbc_mbedtls_config.h), the server checked
//    against the roots in certs.h
//  - release.c: GitHub's /releases reply: the newest release and its WAD
//  - verify.c: the detached signature on a release's WAD, against a key
//    the caller has built in
//  - wad.c: a WAD installed through ES, after RiftWii's channel installer
//
// Nothing here brings up the network or draws: the caller does both.

#ifndef _WIIUPDATE_H_
#define _WIIUPDATE_H_

#include <stdbool.h>
#include <stddef.h>
#include <gctypes.h>

// ---- Errors ----

enum {
	WIIUPDATE_OK = 0,
	WIIUPDATE_ERR_NO_SESSION = -1,
	WIIUPDATE_ERR_URL = -2,			// not https, or not a host an update may come from
	WIIUPDATE_ERR_MEMORY = -3,
	WIIUPDATE_ERR_DNS = -4,
	WIIUPDATE_ERR_CONNECT = -5,
	WIIUPDATE_ERR_TIMEOUT = -6,
	WIIUPDATE_ERR_IO = -7,
	WIIUPDATE_ERR_HANDSHAKE = -8,
	WIIUPDATE_ERR_CERT_UNTRUSTED = -9,
	WIIUPDATE_ERR_CERT_EXPIRED = -10,
	WIIUPDATE_ERR_CERT_NOT_YET = -11,
	WIIUPDATE_ERR_CERT_HOST = -12,
	WIIUPDATE_ERR_CERT_OTHER = -13,
	WIIUPDATE_ERR_CLOCK = -14,		// only the dates failed, and the Wii's clock is not plausible
	WIIUPDATE_ERR_ENTROPY = -15,
	WIIUPDATE_ERR_HTTP = -16,		// not a 200, or a broken reply
	WIIUPDATE_ERR_TOO_BIG = -17,	// on_length refused the size
	WIIUPDATE_ERR_REDIRECTS = -18,
	WIIUPDATE_ERR_CANCELLED = -19
};

// A Wii clock outside these (2026-01-01 and 2050-01-01, Unix time) is taken
// to be wrong when only certificate dates fail.
#define WIIUPDATE_CLOCK_MIN 1767225600
#define WIIUPDATE_CLOCK_MAX 2524608000

// (tlsverify.c, pure) The error for mbedTLS's X.509 verify flags, at Unix
// time now; WIIUPDATE_OK for no flags.
int wiiupdate_verify_error(u32 flags, s64 now);
const char *wiiupdate_error_text(int err);

// ---- URLs (url.c, pure) ----

#define WIIUPDATE_URL_MAX 2048

// https://HOST[:443]/PATH only. Lower-cases the host into host; *path is
// into url, at its "/". Refuses any other scheme, a port, user info,
// spaces and control characters.
int wiiupdate_url_split(const char *url, char *host, size_t host_len, const char **path);

// A redirect's Location against the URL it came from: an absolute https URL,
// //host/path, /path, or a relative path. Anything else ("http:", "ftp:")
// is refused. out is WIIUPDATE_URL_MAX or what you give.
int wiiupdate_url_resolve(const char *base, const char *location, char *out, size_t out_len);

// github.com, api.github.com and *.githubusercontent.com: where a release
// and its assets live. https.c asks this of every hop.
bool wiiupdate_host_allowed(const char *host);

// ---- HTTPS (https.c) ----

// What wiiupdate_open needs of its heap: TLS state and a handshake.
#define WIIUPDATE_HEAP_SIZE (256 * 1024)

// Starts a session: seeds the random generator (entropy.c) and parses the
// roots once, and gives mbedTLS heap[0..size) (32-byte aligned; MEM2 is
// fine) to allocate from. One session at a time, used from one thread.
// Returns 0, or a WIIUPDATE_ERR_*.
int wiiupdate_open(void *heap, size_t size);
void wiiupdate_close(void);

// Sockets are non-blocking and polled in 10 ms slices, which a real Wii's
// IOS needs. DNS is blocking, and skipped for an IP address.

// Gets the body as it arrives; returning < 0 stops the transfer.
typedef int (*wiiupdate_sink)(void *ctx, const u8 *data, size_t len);

// GET url (https:// only, on an allowed host: every redirect is checked the
// same), following up to five redirects. on_length (may be NULL) gets the
// body's size, -1 if unknown, before the first sink call, and returns < 0 to
// refuse it. *cancel set from another thread stops it within about 50 ms
// (not inside DNS). Returns 0 once the whole body of a 200 reply has gone to
// the sink, else a WIIUPDATE_ERR_* (also in wiiupdate_last_error()).
int wiiupdate_https_get(const char *url, const char *accept, wiiupdate_sink sink,
						int (*on_length)(void *ctx, s64 len), void *ctx,
						volatile int *cancel);
int wiiupdate_last_error(void);
// The mbedTLS code and X.509 flags behind the last error, for the log.
int wiiupdate_last_mbedtls_error(void);
u32 wiiupdate_last_verify_flags(void);
// Redirects followed by the last GET, and the host of its last request.
int wiiupdate_last_hops(void);
int wiiupdate_last_status(void);	// the HTTP status of the last reply
const char *wiiupdate_last_host(void);

// What the random seed was made of (entropy.c), for the log.
// A gather fails (wiiupdate_open: WIIUPDATE_ERR_ENTROPY) when fewer than 2
// sources worked and its IOS timings have fewer distinct low bytes than this.
// Chosen from the dev Wii (see entropy.c).
#define WIIUPDATE_ENTROPY_MIN_DISTINCT 64
// Results are libogc codes: 0 is success for device_id_result and mac_result.
// distinct_deltas counts the IOS-call timings only, per gather (max 256).
typedef struct {
	u32 gathers, jitter_samples, distinct_deltas, isfs_reads_ok;
	s32 device_id_result, mac_result, es_sign_result;
	s32 isfs_init_result, isfs_last_error;
	u32 device_id, mac_nonzero, sources_ok, failed_closed;
} wiiupdate_entropy_stats;
const wiiupdate_entropy_stats *wiiupdate_entropy_stats_get(void);

// ---- Releases (release.c) ----

typedef struct {
	char tag[48];		// e.g. "v1.13.0"
	char wad_url[512];	// the release asset ending in the suffix asked for
	char sig_url[512];	// its detached signature, the same name and ".sig"
	char notes[2048];	// the release's text, unescaped, cut to fit
	u32 wad_size;		// the API's size of the WAD asset, 0 when it gave none
} wiiupdate_release;

// Compares two versions numerically ("v1.10" > "1.9.2"); text before the
// first digit is skipped. Returns < 0, 0 or > 0.
int wiiupdate_compare_versions(const char *a, const char *b);

// From the JSON of GET /repos/OWNER/REPO/releases: the highest-numbered
// release that is not a draft or prerelease and has an asset whose name
// ends in wad_suffix (e.g. "-OHBC.wad") and one beside it named like it
// plus ".sig". Rolling tags with no digits
// ("latest") are skipped. Returns 0 when one was found.
int wiiupdate_newest_release(const char *json, const char *wad_suffix,
							 wiiupdate_release *out);

// ---- Signatures (verify.c) ----

#define WIIUPDATE_KEY_SIZE 65	// an uncompressed NIST P-256 point, 04 || X || Y
#define WIIUPDATE_SIG_SIZE 64	// ECDSA r || s, each 32 bytes, big-endian

// Checks the detached signature of a WAD: ECDSA on P-256 over the SHA-256
// of "HBC-WAD-SIGNATURE-1" and a 0 byte, then the WAD's bytes. The prefix
// keeps a signature made for this from being good for anything else the
// key signs. Returns 0 only for a good signature by key; a key that is not
// a point on the curve (an unset key, all zeros) is refused too.
// A key whose X and Y are all zeros (the unset key) is no key: no check is
// worth making with it. True when the key could be one.
bool wiiupdate_key_is_set(const u8 *key);

int wiiupdate_verify(const u8 *key, const u8 *sig, size_t sig_len, const u8 *wad, u32 size);

// ---- WADs (wad.c) ----

typedef struct {
	u64 title_id;
	u16 version;		// the TMD's title version
	u16 contents;
	u32 size;			// of the WAD, all its parts checked to lie inside it
} wiiupdate_wad;

// Checks a WAD held in memory: its header, every part inside the buffer,
// every content inside the data part, and that its ticket and its TMD are
// for the same title. Returns 0 if it is one to install.
int wiiupdate_wad_parse(const u8 *wad, u32 size, wiiupdate_wad *out);

// The installed version of a title, or -1 when it is not installed.
s32 wiiupdate_title_version(u64 title_id);

// Installs a WAD held in memory through ES: its ticket, its TMD, then each
// content in 32 KiB pieces, as RiftWii's channel installer and
// tests/apps/wadinstall do. Any failure before the last step cancels the
// install, so the title already on the console stays as it was; a failed
// first install also takes its new ticket away again. The stored TMD is
// read back at the end and must carry the WAD's version. progress (may be
// NULL) gets bytes written so far and the total. ES must accept the WAD's
// signatures (see nand_sigcheck_lift() in channel/channelapp/source/nandperm.c).
// Only a WAD whose ticket and TMD both carry title_id is installed, so a
// WAD can not add or replace the ticket of any other title. The caller has
// already checked the WAD's signature (wiiupdate_verify). A WAD whose
// version is not newer than the one installed is refused before ES sees it.
// Returns 0 on success; err gets a short reason otherwise.
// The checks of wiiupdate_wad_install that need no IOS patch: the WAD
// parses, is for title_id, and is newer than the installed version. The
// updater calls it before it lifts IOS's signature check, so that a WAD
// that would be refused anyway never touches IOS. Returns 0 or -1, with a
// short reason in err.
int wiiupdate_wad_check(const u8 *wad, u32 size, u64 title_id, char *err, size_t err_len);

int wiiupdate_wad_install(const u8 *wad, u32 size, u64 title_id,
						  void (*progress)(void *ctx, u32 done, u32 total), void *ctx,
						  char *err, size_t err_len);

#endif

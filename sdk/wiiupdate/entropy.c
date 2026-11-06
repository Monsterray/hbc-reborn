// The random seed for the TLS session's CTR_DRBG, on a console with no
// hardware random number generator the PPC can reach. Taken from
// priiloader-reborn's tls_entropy.c, then fixed after a run on the dev Wii
// (bench job 20261105-130603-fedf49) showed two faults:
//  - no NAND read ever worked: ISFS_Initialize was never called (priiloader
//    has it done earlier). It is called here, once.
//  - the jitter had 7 distinct low-byte deltas in 256 samples, because only
//    every 4th sample was an IOS call, and those failed. The stats had also
//    been read wrongly: device_id_result and mac_result are libogc return
//    codes, where 0 is success, so those two sources had worked all along.
//
// Each 32-byte gather is a SHA-256, chained with the one before, over:
//  - time base jitter: JITTER_ROUNDS samples of the clock around calls into
//    IOS (NAND reads, ES calls, a net call), each an IPC round trip whose
//    latency depends on IOS's other tasks, plus a vsync wait now and then and
//    a walk over memory. Only the IOS samples are counted for the check below;
//  - per console data: device ID, Wi-Fi MAC, the start of SYSCONF;
//  - the RTC, the time base, a few addresses;
//  - ES_Sign's 60-byte signature, whose nonce IOS makes at random. It needs
//    an identified title and gives an error elsewhere (-1017 from a DOL, and
//    Dolphin says the same); then it is left out.
//
// Fail closed. A gather counts its independent sources (a SYSCONF read, a
// non-zero device ID, a non-zero MAC, an ES_Sign) and the distinct low bytes
// of its IOS-call timings over the whole gather. It fails (and so does
// wiiupdate_open, with WIIUPDATE_ERR_ENTROPY) when fewer than MIN_SOURCES
// sources worked AND the distinct count is under MIN_DISTINCT. The numbers
// come from the dev Wii: see MIN_DISTINCT.
//
// Weakness: there is no measured min-entropy, as no physical noise source
// can be tested here. The secret this protects is the TLS session of an
// update check, not a signing key: a break lets an on-path attacker read
// the session, not forge a release (certificates are checked without the
// RNG, and the WAD is checked against the built-in key). The device ID and
// the MAC are not secret. The stats say what each source gave on a run.

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <network.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <mbedtls/sha256.h>
#include <mbedtls/entropy.h>

#include "wiiupdate.h"

#define JITTER_ROUNDS     1024
#define VSYNC_EVERY       256    /* a vsync wait every 256th sample */
#define SYSCONF_PATH      "/shared2/sys/SYSCONF"
#define ES_IOCTL_SIGN     0x30
#define SOURCE_THRESHOLD  64     /* bytes of "entropy" the entropy context wants from us per seeding */

// Fail-closed limits (see the head of the file).
#define MIN_SOURCES       2
#define MIN_DISTINCT      WIIUPDATE_ENTROPY_MIN_DISTINCT

static wiiupdate_entropy_stats stats;
static bool isfs_ready;
static unsigned char chain[32];   /* previous output, so the gathers are not independent restarts */
static uint32_t counter;
static unsigned char walk[4096];  /* a buffer to walk for cache-miss jitter */

static unsigned char sample_buf[64] __attribute__((aligned(32)));
static unsigned char es_data[32] __attribute__((aligned(32)));
static unsigned char es_sig[64] __attribute__((aligned(32)));      /* 60 used */
static unsigned char es_cert[0x180] __attribute__((aligned(32)));
static ioctlv es_vec[3] __attribute__((aligned(32)));

static void mix(mbedtls_sha256_context* h, const void* data, size_t len)
{
	mbedtls_sha256_update(h, (const unsigned char*)data, len);
}

static void mix_u64(mbedtls_sha256_context* h, uint64_t v)
{
	mix(h, &v, sizeof(v));
}

//read the first bytes of SYSCONF through IOS. returns the byte count or a negative error.
static int read_sysconf(void)
{
	s32 fd = ISFS_Open(SYSCONF_PATH, ISFS_OPEN_READ);
	if (fd < 0)
		return fd;
	s32 r = ISFS_Read(fd, sample_buf, sizeof(sample_buf));
	ISFS_Close(fd);
	return r;
}

//ES_Sign over some data: the signature has a random nonce. 0 on success.
static s32 es_sign(const unsigned char* seed, size_t seed_len, size_t* sig_len)
{
	s32 fd = IOS_Open("/dev/es", 0);
	if (fd < 0)
		return fd;

	memset(es_data, 0, sizeof(es_data));
	memcpy(es_data, seed, seed_len > sizeof(es_data) ? sizeof(es_data) : seed_len);
	memset(es_sig, 0, sizeof(es_sig));
	memset(es_cert, 0, sizeof(es_cert));
	es_vec[0].data = es_data;
	es_vec[0].len = sizeof(es_data);
	es_vec[1].data = es_sig;
	es_vec[1].len = 60;
	es_vec[2].data = es_cert;
	es_vec[2].len = sizeof(es_cert);
	DCFlushRange(es_data, sizeof(es_data));
	DCFlushRange(es_vec, sizeof(es_vec));
	DCFlushRange(es_sig, sizeof(es_sig));
	DCFlushRange(es_cert, sizeof(es_cert));

	s32 r = IOS_Ioctlv(fd, ES_IOCTL_SIGN, 1, 2, es_vec);
	IOS_Close(fd);
	DCInvalidateRange(es_sig, sizeof(es_sig));
	DCInvalidateRange(es_cert, sizeof(es_cert));
	*sig_len = 60;
	return r;
}

//one gather: 32 bytes into out. 0, or -1 when it fails closed.
static int gather(unsigned char out[32])
{
	mbedtls_sha256_context h;
	unsigned char seen[256];
	uint32_t distinct = 0, isfs_ok = 0, samples = 0, sources = 0;
	unsigned char mac[8] = {0};
	u32 device_id = 0, tmp = 0;
	volatile unsigned char sink = 0;
	uint32_t pos = 0;
	size_t sig_len = 0;

	memset(seen, 0, sizeof(seen));
	mbedtls_sha256_init(&h);
	mbedtls_sha256_starts(&h, 0);

	mix(&h, chain, sizeof(chain));
	mix(&h, &counter, sizeof(counter));
	counter++;

	//the clock and a few addresses
	mix_u64(&h, gettime());
	mix_u64(&h, (uint64_t)time(NULL));
	void* heap_probe = malloc(1);
	mix_u64(&h, (uint64_t)(uintptr_t)heap_probe);
	free(heap_probe);
	mix_u64(&h, (uint64_t)(uintptr_t)&h);

	//the NAND filesystem needs its own initialise; once is enough
	if (!isfs_ready)
	{
		stats.isfs_init_result = ISFS_Initialize();
		isfs_ready = stats.isfs_init_result >= 0;
	}

	//per console data. libogc returns 0 for success.
	stats.device_id_result = ES_GetDeviceID(&device_id);
	if (stats.device_id_result == 0)
	{
		mix(&h, &device_id, sizeof(device_id));
		stats.device_id = device_id;
		if (device_id != 0)
			sources++;
	}
	stats.mac_result = net_get_mac_address(mac);
	if (stats.mac_result == 0)
	{
		mix(&h, mac, sizeof(mac));
		stats.mac_nonzero = (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) != 0;
		if (stats.mac_nonzero)
			sources++;
	}

	//jitter around IOS calls: eight kinds in turn
	for (uint32_t i = 0; i < JITTER_ROUNDS; i++)
	{
		uint64_t t0 = gettime();
		bool ios_call = true;
		if (i % VSYNC_EVERY == VSYNC_EVERY - 1)
		{
			VIDEO_WaitVSync();
			ios_call = false;
		}
		else
		{
			switch (i & 7)
			{
			case 0: case 1: case 2:	//a NAND read, the slowest and the most variable
				memset(sample_buf, 0, sizeof(sample_buf));
				DCFlushRange(sample_buf, sizeof(sample_buf));
				if (isfs_ready)
				{
					int r = read_sysconf();
					if (r > 0)
					{
						isfs_ok++;
						DCInvalidateRange(sample_buf, sizeof(sample_buf));
						mix(&h, sample_buf, sizeof(sample_buf));
					}
					else
						stats.isfs_last_error = r;
				}
				break;
			case 3:
				tmp = 0;
				mix_u64(&h, (uint64_t)(uint32_t)ES_GetDeviceID(&tmp));
				mix(&h, &tmp, sizeof(tmp));
				break;
			case 4:
				tmp = 0;
				mix_u64(&h, (uint64_t)(uint32_t)ES_GetNumTitles(&tmp));
				mix(&h, &tmp, sizeof(tmp));
				break;
			case 5:
				mix_u64(&h, (uint64_t)(uint32_t)net_get_mac_address(mac));
				break;
			case 6:
				tmp = 0;
				mix_u64(&h, (uint64_t)(uint32_t)ES_GetNumOwnedTitles(&tmp));
				mix(&h, &tmp, sizeof(tmp));
				break;
			default:
				//a data dependent walk over a buffer bigger than the L1: the loads miss in varying ways
				ios_call = false;
				for (int k = 0; k < 16; k++)
				{
					pos = (pos * 1103515245u + 12345u + (uint32_t)(t0 & 0xff)) % sizeof(walk);
					walk[pos] = (unsigned char)(walk[pos] + (unsigned char)k);
					sink ^= walk[pos];
				}
				break;
			}
		}
		uint64_t t1 = gettime();
		uint32_t delta = (uint32_t)(t1 - t0);
		mix(&h, &delta, sizeof(delta));
		mix(&h, &t1, sizeof(t1));
		if (ios_call)
		{
			unsigned char low = (unsigned char)delta;
			if (!seen[low])
			{
				seen[low] = 1;
				distinct++;
			}
		}
		samples++;
	}
	mix(&h, (const void*)&sink, 1);
	if (isfs_ok > 0)
		sources++;

	//IOS's own random nonce, if it signs for us
	unsigned char so_far[32];
	mbedtls_sha256_context hc;
	mbedtls_sha256_init(&hc);
	mbedtls_sha256_clone(&hc, &h);
	mbedtls_sha256_finish(&hc, so_far);
	mbedtls_sha256_free(&hc);
	stats.es_sign_result = es_sign(so_far, sizeof(so_far), &sig_len);
	if (stats.es_sign_result == 0)
	{
		mix(&h, es_sig, sig_len);
		sources++;
	}
	mix_u64(&h, gettime());

	mbedtls_sha256_finish(&h, out);
	mbedtls_sha256_free(&h);
	memcpy(chain, out, sizeof(chain));

	stats.gathers++;
	stats.jitter_samples = samples;
	stats.distinct_deltas = distinct;
	stats.isfs_reads_ok = isfs_ok;
	stats.sources_ok = sources;

	if (sources < MIN_SOURCES && distinct < MIN_DISTINCT)
	{
		stats.failed_closed = 1;
		memset(out, 0, 32);
		return -1;
	}
	return 0;
}

//mbedtls_entropy_f_source_ptr
static int poll_source(void* data, unsigned char* output, size_t len, size_t* olen)
{
	(void)data;
	unsigned char block[32];
	if (gather(block) != 0)
	{
		*olen = 0;
		return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
	}
	size_t n = len < sizeof(block) ? len : sizeof(block);
	memcpy(output, block, n);
	*olen = n;
	memset(block, 0, sizeof(block));
	return 0;
}

// Declared strong: with no platform entropy mbedTLS refuses to run without
// one strong source (see the weakness above).
int wiiupdate_entropy_register(mbedtls_entropy_context *ctx) {
	return mbedtls_entropy_add_source(ctx, poll_source, NULL, SOURCE_THRESHOLD,
									  MBEDTLS_ENTROPY_SOURCE_STRONG);
}

const wiiupdate_entropy_stats *wiiupdate_entropy_stats_get(void) {
	return &stats;
}

// An HTTPS GET (wiiupdate.h): TLS 1.2 through the mbedTLS in mbedtls/,
// following redirects and streaming the body to a callback, so a download
// of any size never has to be held twice. From libwiiupdate's
// wiiupdate_http.c.
//
// Certificates are checked against the roots in certs.h, their dates against
// the Wii's clock, and the host name; a wrong clock is told apart from a bad
// certificate (tlsverify.c). Every hop of a redirect chain has to be https on
// a GitHub host (url.c).
//
// The sockets are non-blocking and polled in 10 ms slices: a real Wii's IOS
// answers a poll for POLLOUT only when its timeout ends, even for a socket
// that was ready, so one long poll costs the whole wait at every send.
// (Dolphin does not do this.) A session (wiiupdate_open) seeds the random
// generator and parses the roots once, and mbedTLS allocates from a heap the
// caller gives it, in MEM2 and apart from the rest of HBC.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#include <gccore.h>
#include <network.h>
#include <poll.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/lwp_heap.h>

#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_time.h>

#include "wiiupdate.h"
#include "certs.h"

// entropy.c
int wiiupdate_entropy_register(mbedtls_entropy_context *ctx);

#define TIMEOUT_MS 15000	// with no data
#define POLL_SLICE_MS 10
#define MAX_REDIRECTS 5
#define URL_MAX WIIUPDATE_URL_MAX
#define IOS_O_NONBLOCK 0x04
#define FCNTL_SETFL 4

// mbedTLS's clock (MBEDTLS_PLATFORM_MS_TIME_ALT): only for its timeouts.
mbedtls_ms_time_t mbedtls_ms_time(void) {
	return (mbedtls_ms_time_t) ticks_to_millisecs(gettime());
}

// ---- The session ----

static struct {
	bool open;
	heap_cntrl heap;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context drbg;
	mbedtls_x509_crt cas;
	mbedtls_ssl_config conf;
} tls;

static int last_error, last_mbedtls_error;
static u32 last_verify_flags;
static int last_hops, last_status;
static char last_host[128];

int wiiupdate_last_status(void) {
	return last_status;
}

int wiiupdate_last_hops(void) {
	return last_hops;
}

const char *wiiupdate_last_host(void) {
	return last_host;
}

int wiiupdate_last_error(void) {
	return last_error;
}

int wiiupdate_last_mbedtls_error(void) {
	return last_mbedtls_error;
}

u32 wiiupdate_last_verify_flags(void) {
	return last_verify_flags;
}

// Records the first error (a cancel always wins) and returns it.
static int fail(int err) {
	if (!last_error || err == WIIUPDATE_ERR_CANCELLED)
		last_error = err;
	return last_error;
}

static void *heap_calloc(size_t n, size_t size) {
	void *p;

	if (size && n > 0xffffffffu / size)
		return NULL;
	p = __lwp_heap_allocate(&tls.heap, (u32) (n * size));
	if (p)
		memset(p, 0, n * size);
	return p;
}

static void heap_free(void *p) {
	if (p)
		__lwp_heap_free(&tls.heap, p);
}

void wiiupdate_close(void) {
	if (!tls.open)
		return;
	mbedtls_ssl_config_free(&tls.conf);
	mbedtls_x509_crt_free(&tls.cas);
	mbedtls_ctr_drbg_free(&tls.drbg);
	mbedtls_entropy_free(&tls.entropy);
	// Between sessions mbedTLS (the signature check) is the C library's.
	mbedtls_platform_set_calloc_free(calloc, free);
	tls.open = false;
}

int wiiupdate_open(void *heap, size_t size) {
	size_t i, at;
	int ret;

	if (tls.open)
		return WIIUPDATE_ERR_NO_SESSION;
	last_error = last_mbedtls_error = 0;
	last_verify_flags = 0;
	if (!heap || size < 64 * 1024 || !__lwp_heap_init(&tls.heap, heap, (u32) (size & ~31u), 32))
		return fail(WIIUPDATE_ERR_MEMORY);
	mbedtls_platform_set_calloc_free(heap_calloc, heap_free);
	tls.open = true;

	mbedtls_entropy_init(&tls.entropy);
	mbedtls_ctr_drbg_init(&tls.drbg);
	mbedtls_x509_crt_init(&tls.cas);
	mbedtls_ssl_config_init(&tls.conf);

	if ((ret = wiiupdate_entropy_register(&tls.entropy)) ||
			(ret = mbedtls_ctr_drbg_seed(&tls.drbg, mbedtls_entropy_func, &tls.entropy,
										 (const u8 *) "hbc-update", 10))) {
		last_mbedtls_error = ret;
		wiiupdate_close();
		return fail(WIIUPDATE_ERR_ENTROPY);
	}
	for (i = 0, at = 0; i < sizeof(WIIUPDATE_CA_SIZES) / sizeof(WIIUPDATE_CA_SIZES[0]); ++i) {
		if ((ret = mbedtls_x509_crt_parse_der_nocopy(&tls.cas, WIIUPDATE_CA_DER + at,
													 WIIUPDATE_CA_SIZES[i])) < 0) {
			// A root that does not parse is a broken build: no partial set.
			last_mbedtls_error = ret;
			wiiupdate_close();
			return fail(WIIUPDATE_ERR_CERT_OTHER);
		}
		at += WIIUPDATE_CA_SIZES[i];
	}
	if ((ret = mbedtls_ssl_config_defaults(&tls.conf, MBEDTLS_SSL_IS_CLIENT,
										   MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))) {
		last_mbedtls_error = ret;
		wiiupdate_close();
		return fail(WIIUPDATE_ERR_MEMORY);
	}
	mbedtls_ssl_conf_min_tls_version(&tls.conf, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_authmode(&tls.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&tls.conf, &tls.cas, NULL);
	mbedtls_ssl_conf_rng(&tls.conf, mbedtls_ctr_drbg_random, &tls.drbg);
	return 0;
}

// ---- A connection ----

typedef struct {
	s32 fd;
	volatile int *cancel;
	bool cancelled;
	mbedtls_ssl_context ssl;
	u8 buf[4096];
	size_t pos, len;
	bool eof;
} conn;

// Waits for the socket (events: POLLIN or POLLOUT) in short slices, so a
// cancel is noticed quickly. 0 when ready, -1 timed out, -2 cancelled, -3
// socket error.
static int wait_fd(conn *c, int events) {
	u64 start = gettime();

	for (;;) {
		struct pollsd p = { .socket = c->fd, .events = events, .revents = 0 };
		s32 r;

		if (*c->cancel) {
			c->cancelled = true;
			return -2;
		}
		if (ticks_to_millisecs(diff_ticks(start, gettime())) >= TIMEOUT_MS)
			return -1;
		r = net_poll(&p, 1, POLL_SLICE_MS);
		if (r < 0 || (r > 0 && (p.revents & (POLLERR | POLLNVAL))))
			return -3;
		if (r > 0)
			return 0;
	}
}

static int sock_send(void *ctx, const unsigned char *buf, size_t len) {
	conn *c = ctx;

	for (;;) {
		int r = net_send(c->fd, buf, len > 16384 ? 16384 : len, 0), w;

		if (r >= 0)
			return r;
		if (r != -EAGAIN)
			return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
		if ((w = wait_fd(c, POLLOUT)) == -1)
			return MBEDTLS_ERR_SSL_TIMEOUT;
		if (w < 0)
			return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	}
}

static int sock_recv(void *ctx, unsigned char *buf, size_t len) {
	conn *c = ctx;

	for (;;) {
		int r = net_recv(c->fd, buf, len, 0), w;

		if (r > 0)
			return r;
		if (r == 0)
			return MBEDTLS_ERR_SSL_CONN_EOF;
		if (r != -EAGAIN)
			return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
		if ((w = wait_fd(c, POLLIN)) == -1)
			return MBEDTLS_ERR_SSL_TIMEOUT;
		if (w < 0)
			return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	}
}

// A non-blocking connect answers at once with an IOS error number ("in
// progress": -119 in Dolphin, which is nothing in libogc's headers); the poll
// and SO_ERROR decide. Dolphin answers SO_ERROR with -22: then the poll is
// all there is, and a connection that is not up fails in the handshake.
static int tcp_connect(conn *c, const char *host) {
	struct sockaddr_in sa;
	u32 ip = inet_addr(host);
	s32 r;

	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_len = 8;
	sa.sin_port = htons(443);
	if (ip != 0 && ip != 0xffffffffu) {
		sa.sin_addr.s_addr = ip;	// an address: no DNS
	} else {
		// Blocking, with no way to cancel it: net_gethostbyname.
		struct hostent *he = net_gethostbyname(host);

		if (*c->cancel)
			return fail(WIIUPDATE_ERR_CANCELLED);
		if (!he || he->h_addrtype != AF_INET || he->h_length != 4 || !he->h_addr_list ||
				!he->h_addr_list[0])
			return fail(WIIUPDATE_ERR_DNS);
		memcpy(&sa.sin_addr, he->h_addr_list[0], 4);
	}
	c->fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (c->fd < 0) {
		c->fd = -1;
		return fail(WIIUPDATE_ERR_CONNECT);
	}
	if (net_fcntl(c->fd, FCNTL_SETFL, IOS_O_NONBLOCK) < 0) {
		net_close(c->fd);
		c->fd = -1;
		return fail(WIIUPDATE_ERR_IO);
	}
	r = net_connect(c->fd, (struct sockaddr *) &sa, sizeof(sa));
	if (r < 0 && r != -EISCONN) {
		s32 soerr = 0;
		socklen_t len = sizeof(soerr);
		int w = wait_fd(c, POLLOUT);

		if (w == 0 && net_getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &soerr, &len) >= 0 && soerr)
			w = -3;
		if (w) {
			net_close(c->fd);
			c->fd = -1;
			return fail(w == -2 ? WIIUPDATE_ERR_CANCELLED :
						w == -1 ? WIIUPDATE_ERR_CONNECT : WIIUPDATE_ERR_IO);
		}
	}
	return 0;
}

static int tls_error(conn *c, int ret) {
	last_mbedtls_error = ret;
	if (c->cancelled)
		return fail(WIIUPDATE_ERR_CANCELLED);
	if (ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
		int e;

		last_verify_flags = mbedtls_ssl_get_verify_result(&c->ssl);
		e = wiiupdate_verify_error(last_verify_flags, (s64) time(NULL));
		return fail(e == WIIUPDATE_OK ? WIIUPDATE_ERR_CERT_OTHER : e);
	}
	switch (ret) {
	case MBEDTLS_ERR_SSL_TIMEOUT:
		return fail(WIIUPDATE_ERR_TIMEOUT);
	case MBEDTLS_ERR_SSL_CONN_EOF:
	case MBEDTLS_ERR_SSL_INTERNAL_ERROR:
		return fail(WIIUPDATE_ERR_IO);
	case MBEDTLS_ERR_SSL_ALLOC_FAILED:
		return fail(WIIUPDATE_ERR_MEMORY);
	default:
		return fail(WIIUPDATE_ERR_HANDSHAKE);
	}
}

static int conn_open(conn *c, const char *host) {
	int r;

	c->fd = -1;
	c->pos = c->len = 0;
	c->eof = false;
	c->cancelled = false;
	mbedtls_ssl_init(&c->ssl);
	if ((r = mbedtls_ssl_setup(&c->ssl, &tls.conf)) || (r = mbedtls_ssl_set_hostname(&c->ssl, host))) {
		last_mbedtls_error = r;
		return fail(WIIUPDATE_ERR_MEMORY);
	}
	if (tcp_connect(c, host) < 0)
		return last_error;
	mbedtls_ssl_set_bio(&c->ssl, c, sock_send, sock_recv, NULL);
	while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0)
		if (*c->cancel || (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE))
			return tls_error(c, r);
	return 0;
}

static void conn_close(conn *c) {
	if (c->fd >= 0) {
		// A close_notify is a courtesy: not after a cancel or a failure.
		if (!*c->cancel && !last_error)
			mbedtls_ssl_close_notify(&c->ssl);
		net_close(c->fd);
		c->fd = -1;
	}
	mbedtls_ssl_free(&c->ssl);
}

static int conn_write(conn *c, const char *data, size_t len) {
	size_t sent = 0;

	while (sent < len) {
		int r = mbedtls_ssl_write(&c->ssl, (const u8 *) data + sent, len - sent);

		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
			if (*c->cancel)
				return fail(WIIUPDATE_ERR_CANCELLED);
			continue;
		}
		if (r <= 0)
			return tls_error(c, r);
		sent += r;
	}
	return 0;
}

// Bytes in the buffer, refilled when empty; 0 at the end, < 0 on error.
static int conn_fill(conn *c) {
	if (c->pos < c->len)
		return (int) (c->len - c->pos);
	if (c->eof)
		return 0;
	for (;;) {
		int r;

		if (*c->cancel) {
			fail(WIIUPDATE_ERR_CANCELLED);
			return -1;
		}
		r = mbedtls_ssl_read(&c->ssl, c->buf, sizeof(c->buf));
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
			c->eof = true;
			return 0;
		}
		if (r < 0) {
			tls_error(c, r);
			return -1;
		}
		c->pos = 0;
		c->len = r;
		return r;
	}
}

// One line without its CR LF. A longer line than fits is cut and *cut set
// (github.com's Content-Security-Policy is 4 KB); the caller refuses it if it
// is a header it uses: a cut Location could be another address. cut may be NULL
// when a long line is an error.
static int conn_line(conn *c, char *out, size_t max, bool *cut) {
	size_t n = 0;

	if (cut)
		*cut = false;
	for (;;) {
		char ch;

		if (conn_fill(c) <= 0)
			return -1;
		ch = (char) c->buf[c->pos++];
		if (ch == '\n')
			break;
		if (n + 1 >= max) {
			if (!cut)
				return -1;
			*cut = true;
			continue;
		}
		out[n++] = ch;
	}
	if (n && out[n - 1] == '\r')
		n--;
	out[n] = 0;
	return (int) n;
}

// Exactly len bytes to the sink, or up to the end when len < 0.
static int conn_body(conn *c, s64 len, wiiupdate_sink sink, void *ctx) {
	while (len != 0) {
		int avail = conn_fill(c);
		size_t n;

		if (avail < 0)
			return -1;
		if (avail == 0)
			return len < 0 ? 0 : -1;
		n = (size_t) avail;
		if (len > 0 && (s64) n > len)
			n = (size_t) len;
		if (sink(ctx, c->buf + c->pos, n) < 0) {
			fail(WIIUPDATE_ERR_TOO_BIG);
			return -1;
		}
		c->pos += n;
		if (len > 0)
			len -= n;
	}
	return 0;
}

// ---- GET ----

static char lower(char c) {
	return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

// s starts with prefix (lower case), ignoring case.
static bool has_prefix(const char *s, const char *prefix) {
	for (; *prefix; s++, prefix++)
		if (lower(*s) != *prefix)
			return false;
	return true;
}

static bool contains_chunked(const char *s) {
	for (; *s; s++)
		if (has_prefix(s, "chunked"))
			return true;
	return false;
}

int wiiupdate_https_get(const char *start_url, const char *accept, wiiupdate_sink sink,
						int (*on_length)(void *ctx, s64 len), void *ctx,
						volatile int *cancel) {
	char *url = malloc(URL_MAX), *line = malloc(URL_MAX), *location = malloc(URL_MAX);
	conn *c = malloc(sizeof(*c));
	int result = WIIUPDATE_ERR_REDIRECTS, hop;

	last_error = last_mbedtls_error = 0;
	last_verify_flags = 0;
	last_hops = last_status = 0;
	last_host[0] = 0;
	if (!tls.open) {
		result = fail(WIIUPDATE_ERR_NO_SESSION);
		goto out;
	}
	if (!url || !line || !location || !c) {
		result = fail(WIIUPDATE_ERR_MEMORY);
		goto out;
	}
	if (snprintf(url, URL_MAX, "%s", start_url) >= URL_MAX) {
		result = fail(WIIUPDATE_ERR_URL);
		goto out;
	}
	c->cancel = cancel;
	c->fd = -1;

	for (hop = 0; hop <= MAX_REDIRECTS; hop++) {
		char host[128];
		const char *path;
		int req, status = 0, n;
		bool chunked = false;
		s64 length = -1;

		if (*cancel) {
			result = fail(WIIUPDATE_ERR_CANCELLED);
			goto out;
		}
		if (wiiupdate_url_split(url, host, sizeof(host), &path) < 0 || !wiiupdate_host_allowed(host)) {
			result = fail(WIIUPDATE_ERR_URL);
			goto out;
		}
		last_hops = hop;
		snprintf(last_host, sizeof(last_host), "%s", host);
		if (conn_open(c, host) < 0) {
			conn_close(c);
			result = last_error;
			goto out;
		}

		req = snprintf(line, URL_MAX,
					   "GET %s HTTP/1.1\r\n"
					   "Host: %s\r\n"
					   "User-Agent: TheHomebrewChannel\r\n"
					   "Accept: %s\r\n"
					   "Accept-Encoding: identity\r\n"
					   "Connection: close\r\n\r\n",
					   path, host, accept ? accept : "*/*");
		location[0] = 0;
		if (req >= URL_MAX) {
			conn_close(c);
			result = fail(WIIUPDATE_ERR_URL);
			goto out;
		}
		if (conn_write(c, line, req) < 0 || conn_line(c, line, URL_MAX, NULL) < 0 ||
				strncmp(line, "HTTP/1.", 7) || (status = atoi(line + 9)) < 100) {
			conn_close(c);
			result = fail(WIIUPDATE_ERR_HTTP);
			goto out;
		}
		for (;;) {
			bool cut;

			n = conn_line(c, line, URL_MAX, &cut);
			if (n < 0) {
				conn_close(c);
				result = fail(WIIUPDATE_ERR_HTTP);
				goto out;
			}
			if (n == 0)
				break;
			if (cut && (has_prefix(line, "content-length:") || has_prefix(line, "transfer-encoding:") ||
					has_prefix(line, "location:"))) {
				conn_close(c);
				result = fail(WIIUPDATE_ERR_HTTP);
				goto out;
			}
			if (has_prefix(line, "content-length:")) {
				char *end;

				length = strtoll(line + 15, &end, 10);
				if (end == line + 15 || length < 0)
					length = -2;	// refused below
			} else if (has_prefix(line, "transfer-encoding:") && contains_chunked(line + 18)) {
				chunked = true;
			} else if (has_prefix(line, "location:")) {
				const char *v = line + 9;

				while (*v == ' ')
					v++;
				snprintf(location, URL_MAX, "%s", v);
			}
		}

		last_status = status;
		if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
			conn_close(c);
			if (!location[0] || wiiupdate_url_resolve(url, location, line, URL_MAX) < 0) {
				// Not https, or a bad address: never followed.
				result = fail(WIIUPDATE_ERR_URL);
				goto out;
			}
			memcpy(url, line, strlen(line) + 1);
			continue;
		}
		if (status != 200 || length == -2) {
			conn_close(c);
			result = fail(WIIUPDATE_ERR_HTTP);
			goto out;
		}

		if (on_length && on_length(ctx, chunked ? -1 : length) < 0) {
			conn_close(c);
			result = fail(WIIUPDATE_ERR_TOO_BIG);
			goto out;
		}
		result = 0;
		if (chunked) {
			for (;;) {
				char *end;
				long long size;

				if (conn_line(c, line, URL_MAX, NULL) < 0) {
					result = fail(WIIUPDATE_ERR_HTTP);
					break;
				}
				size = strtoll(line, &end, 16);
				if (end == line || size < 0) {
					result = fail(WIIUPDATE_ERR_HTTP);
					break;
				}
				if (size == 0)
					break;
				if (conn_body(c, size, sink, ctx) < 0 || conn_line(c, line, URL_MAX, NULL) < 0) {
					result = fail(WIIUPDATE_ERR_HTTP);
					break;
				}
			}
		} else if (conn_body(c, length, sink, ctx) < 0) {
			result = fail(WIIUPDATE_ERR_HTTP);
		}
		conn_close(c);
		goto out;
	}
	result = fail(WIIUPDATE_ERR_REDIRECTS);

out:
	free(c);
	free(location);
	free(line);
	free(url);
	return cancel && *cancel ? fail(WIIUPDATE_ERR_CANCELLED) : result;
}

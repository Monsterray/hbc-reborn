// What went wrong in a TLS connection, as words for the screen and the log.
// Pure (no libogc, no network), so a host test builds it as it is.

#include <mbedtls/x509.h>

#include "wiiupdate.h"

int wiiupdate_verify_error(u32 flags, s64 now) {
	const u32 time_flags = MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE;
	u32 other = flags & ~time_flags;

	if (flags == 0)
		return WIIUPDATE_OK;
	if (other == 0) {
		// Only the dates failed: is it the Wii's clock, set wrong or
		// never set, rather than the certificate?
		if (now < WIIUPDATE_CLOCK_MIN || now >= WIIUPDATE_CLOCK_MAX)
			return WIIUPDATE_ERR_CLOCK;
		return flags & MBEDTLS_X509_BADCERT_FUTURE ? WIIUPDATE_ERR_CERT_NOT_YET
												   : WIIUPDATE_ERR_CERT_EXPIRED;
	}
	// A wrong clock with a chain that is not trusted is a chain that is not
	// trusted: report the worse.
	if (other & MBEDTLS_X509_BADCERT_CN_MISMATCH)
		return WIIUPDATE_ERR_CERT_HOST;
	if (other & MBEDTLS_X509_BADCERT_NOT_TRUSTED)
		return WIIUPDATE_ERR_CERT_UNTRUSTED;
	return WIIUPDATE_ERR_CERT_OTHER;
}

const char *wiiupdate_error_text(int err) {
	switch (err) {
	case WIIUPDATE_OK:				return "ok";
	case WIIUPDATE_ERR_NO_SESSION:	return "no TLS session";
	case WIIUPDATE_ERR_URL:			return "the address is not an allowed https address";
	case WIIUPDATE_ERR_MEMORY:		return "out of memory";
	case WIIUPDATE_ERR_DNS:			return "the host name did not resolve";
	case WIIUPDATE_ERR_CONNECT:		return "could not connect to the server";
	case WIIUPDATE_ERR_TIMEOUT:		return "the server did not answer in time";
	case WIIUPDATE_ERR_IO:			return "network error";
	case WIIUPDATE_ERR_HANDSHAKE:	return "TLS handshake failed";
	case WIIUPDATE_ERR_CERT_UNTRUSTED:	return "certificate not trusted";
	case WIIUPDATE_ERR_CERT_EXPIRED:	return "certificate expired";
	case WIIUPDATE_ERR_CERT_NOT_YET:	return "certificate not valid yet";
	case WIIUPDATE_ERR_CERT_HOST:	return "certificate is for another host";
	case WIIUPDATE_ERR_CERT_OTHER:	return "certificate rejected";
	case WIIUPDATE_ERR_CLOCK:		return "the Wii's clock is wrong (certificate dates do not fit)";
	case WIIUPDATE_ERR_ENTROPY:		return "could not seed the random generator";
	case WIIUPDATE_ERR_HTTP:		return "the server's answer was not a download";
	case WIIUPDATE_ERR_TOO_BIG:		return "the download is bigger than allowed";
	case WIIUPDATE_ERR_REDIRECTS:	return "too many redirects";
	case WIIUPDATE_ERR_CANCELLED:	return "cancelled";
	default:						return "unknown error";
	}
}

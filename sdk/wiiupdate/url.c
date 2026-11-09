// URLs for https.c, apart from the network so a host test can run them: split
// an https:// URL, resolve a redirect's Location against the URL it came
// from, and say which hosts an update may be fetched from. Every hop of a
// redirect chain goes through all three, so a redirect can not send the
// download anywhere but GitHub's own hosts, nor off TLS.

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "wiiupdate.h"

static char lower(char c) {
	return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static bool starts_with_nocase(const char *s, const char *prefix) {
	for (; *prefix; s++, prefix++)
		if (lower(*s) != *prefix)
			return false;
	return true;
}

static bool eq_nocase(const char *a, const char *b) {
	while (*a && lower(*a) == lower(*b))
		a++, b++;
	return !*a && !*b;
}

// No control characters or spaces: a URL goes into a request line as it is.
static bool plain(const char *s) {
	for (; *s; s++)
		if ((unsigned char) *s <= 0x20 || (unsigned char) *s >= 0x7f)
			return false;
	return true;
}

int wiiupdate_url_split(const char *url, char *host, size_t host_len, const char **path) {
	size_t n, i;
	char *port;

	if (!url || !plain(url) || !starts_with_nocase(url, "https://"))
		return -1;
	url += 8;
	n = strcspn(url, "/?#");
	// A path is needed: "https://host?x" is not sent as it stands.
	if (n == 0 || n >= host_len || url[n] != '/')
		return -1;
	memcpy(host, url, n);
	host[n] = 0;
	port = strchr(host, ':');
	if (port) {
		if (strcmp(port, ":443"))
			return -1;
		*port = 0;
	}
	// A name, not "user@host" or a bracketed address.
	for (i = 0; host[i]; i++) {
		char c = lower(host[i]);

		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'))
			return -1;
		host[i] = c;
	}
	if (!host[0] || host[0] == '.' || host[0] == '-')
		return -1;
	*path = url + n;
	return 0;
}

int wiiupdate_url_resolve(const char *base, const char *location, char *out, size_t out_len) {
	char host[128];
	const char *path, *p;
	size_t n, dir;

	if (!location || !*location || !plain(location) || wiiupdate_url_split(base, host, sizeof(host), &path) < 0)
		return -1;

	if (starts_with_nocase(location, "https://")) {
		n = snprintf(out, out_len, "%s", location);
	} else if (location[0] == '/' && location[1] == '/') {
		n = snprintf(out, out_len, "https:%s", location);
	} else if (location[0] == '/') {
		n = snprintf(out, out_len, "https://%s%s", host, location);
	} else {
		// Any other scheme ("http:", "ftp:", "data:") is refused; what is
		// left is a path relative to the base's directory.
		for (p = location; *p && *p != '/' && *p != '?' && *p != '#'; p++)
			if (*p == ':')
				return -1;
		dir = (size_t) (strrchr(path, '/') - path) + 1;
		if (location[0] == '?' || location[0] == '#') {
			n = snprintf(out, out_len, "https://%s%s%s", host, path, location);
		} else {
			n = snprintf(out, out_len, "https://%s%.*s%s", host, (int) dir, path, location);
		}
	}
	return n < out_len ? 0 : -1;
}

bool wiiupdate_host_allowed(const char *host) {
	static const char suffix[] = ".githubusercontent.com";
	size_t n = host ? strlen(host) : 0, s = sizeof(suffix) - 1;

	if (eq_nocase(host ? host : "", "github.com") || eq_nocase(host ? host : "", "api.github.com"))
		return true;
	// release-assets.githubusercontent.com, objects.githubusercontent.com: a
	// name under the suffix, not the suffix alone.
	return n > s + 1 && host[n - s - 1] != '.' && eq_nocase(host + n - s, suffix);
}

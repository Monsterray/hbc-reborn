/* The agent's code that needs no libogc (portable.h). */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "portable.h"

int agent_jcat(char *buf, int *n, int size, const char *fmt, ...) {
	va_list ap;
	int r;

	if (size <= 0)
		return *n = 0;
	if (*n < 0 || *n > size - 1)
		*n = *n < 0 ? 0 : size - 1;
	va_start(ap, fmt);
	r = vsnprintf(buf + *n, size - *n, fmt, ap);
	va_end(ap);
	if (r < 0)
		buf[*n] = 0;
	else
		*n = r < size - *n ? *n + r : size - 1;
	return *n;
}

int agent_json_end(char *buf, int n, int size, int mark) {
	if (size < AGENT_JSON_TAIL) {   // no room even for the marker
		if (size > 0)
			buf[0] = 0;
		return 0;
	}
	if (n < size - AGENT_JSON_TAIL - 1)
		return n;   // the parts fit: nothing was cut
	n = mark;
	buf[n] = 0;
	return agent_jcat(buf, &n, size, "%s", mark ? ",\"truncated\":true}" : "{\"truncated\":true}");
}

unsigned agent_ring_put(char *ring, unsigned size, unsigned head, const char *p, unsigned len) {
	unsigned first;

	if (len >= size) {   // the bytes before the last size would be written over
		head = (head + (len - size)) % size;
		p += len - size;
		len = size;
	}
	first = size - head < len ? size - head : len;
	memcpy(ring + head, p, first);
	memcpy(ring, p + first, len - first);
	return (head + len) % size;
}

int agent_stick_step(agent_stick *s, int x, int y, int frames) {
	int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;

	if (s->dir < 0) {   // held when the overlay opened: wait for the centre
		if (ax <= AGENT_STICK_OFF && ay <= AGENT_STICK_OFF)
			s->dir = AGENT_STICK_NONE;
		return AGENT_STICK_NONE;
	}
	if (s->dir) {
		int along = s->dir == AGENT_STICK_UP ? y : s->dir == AGENT_STICK_DOWN ? -y :
				s->dir == AGENT_STICK_LEFT ? -x : x;

		if (along > AGENT_STICK_OFF) {
			s->wait -= frames;
			if (s->wait > 0)
				return AGENT_STICK_NONE;
			s->wait = AGENT_STICK_REPEAT;
			return s->dir;
		}
		s->dir = AGENT_STICK_NONE;
	}
	if (ax < AGENT_STICK_ON && ay < AGENT_STICK_ON)
		return AGENT_STICK_NONE;
	s->dir = ay >= ax ? (y > 0 ? AGENT_STICK_UP : AGENT_STICK_DOWN) :
			(x > 0 ? AGENT_STICK_RIGHT : AGENT_STICK_LEFT);
	s->wait = AGENT_STICK_DELAY;
	return s->dir;
}

int agent_hbcl_header(char *out, unsigned uptime_ms, const char *name) {
	int n = 0;

	agent_jcat(out, &n, AGENT_HBCL_HEADER - 1, "HBCL 1 live %u ", uptime_ms);
	for (; name && *name && n < AGENT_HBCL_HEADER - 2; ++name)
		out[n++] = (unsigned char) *name < 0x20 || *name == 0x7f ? '?' : *name;
	out[n++] = '\n';
	out[n] = 0;
	return n;
}

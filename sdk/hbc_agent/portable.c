/* The agent's code that needs no libogc (portable.h). */

#include <stdarg.h>
#include <stdio.h>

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

int agent_hbcl_header(char *out, unsigned uptime_ms, const char *name) {
	int n = 0;

	agent_jcat(out, &n, AGENT_HBCL_HEADER - 1, "HBCL 1 live %u ", uptime_ms);
	for (; name && *name && n < AGENT_HBCL_HEADER - 2; ++name)
		out[n++] = (unsigned char) *name < 0x20 || *name == 0x7f ? '?' : *name;
	out[n++] = '\n';
	out[n] = 0;
	return n;
}

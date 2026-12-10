/* Host stand-in for unistd.h on Windows, where there is none (gfx.c names
 * it for usleep). Elsewhere the system's (tests/host/gfx_host). */
#ifndef GFX_HOST_UNISTD_H
#define GFX_HOST_UNISTD_H
#ifdef _WIN32
int usleep(unsigned us);
#else
#include_next <unistd.h>
#endif
#endif

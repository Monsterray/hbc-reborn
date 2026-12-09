// Host stand-in for unistd.h on Windows, where there is none: usleep, which
// avatar.c's loader waits with (main.c's does nothing). Elsewhere the
// system's (tests/host/avatar_host).
#ifndef AVATAR_HOST_UNISTD_H
#define AVATAR_HOST_UNISTD_H
#ifdef _WIN32
int usleep(unsigned us);
#else
#include_next <unistd.h>
#endif
#endif

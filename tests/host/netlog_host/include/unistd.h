// Host stand-in for unistd.h: usleep (test.c's, which moves the fake clock)
// and ssize_t.
#ifndef NETLOG_HOST_UNISTD_H
#define NETLOG_HOST_UNISTD_H
#ifdef _WIN32
typedef long long ssize_t;
#else
#include <sys/types.h>
#endif
int usleep(unsigned us);
#endif

// Host stand-in for newlib's sys/iosupport.h: the devoptab table that
// stdout and stderr go through on the Wii.
#ifndef NETLOG_HOST_IOSUPPORT_H
#define NETLOG_HOST_IOSUPPORT_H
#include <stddef.h>
#include <unistd.h>

struct _reent;
enum { STD_IN, STD_OUT, STD_ERR };

typedef struct {
	const char *name;
	int structSize;   // newlib has many more fields; one between keeps a C++ check honest
	ssize_t (*write_r)(struct _reent *r, void *fd, const char *ptr, size_t len);
} devoptab_t;

extern const devoptab_t *devoptab_list[];
#endif

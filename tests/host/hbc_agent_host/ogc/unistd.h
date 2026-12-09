/* The PC's own where it has one; the harness's prelude (ogc_host.h) sends
 * usleep and access to the stub either way. */
#if __has_include_next(<unistd.h>)
#include_next <unistd.h>
#else
#include "ogc_stub.h"
#define F_OK 0
#endif

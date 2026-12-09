/* The PC's own where it has one; the harness's prelude (ogc_host.h) sends
 * statvfs() to the stub either way. */
#if __has_include_next(<sys/statvfs.h>)
#include_next <sys/statvfs.h>
#elif !defined(HBC_AGENT_STUB_STATVFS)
#define HBC_AGENT_STUB_STATVFS
struct statvfs { unsigned long f_frsize, f_blocks, f_bavail; };
#endif

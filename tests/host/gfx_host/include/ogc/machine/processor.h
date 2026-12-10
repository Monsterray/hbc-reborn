/* Host stand-in for libogc's processor.h (tests/host/gfx_host): gfx.c's
 * vWii pillarbox pokes do nothing. */
#define write32(a, v) ((void) (a), (void) (v))
#define mask32(a, c, s) ((void) (a), (void) (c), (void) (s))

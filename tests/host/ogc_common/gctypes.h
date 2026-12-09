/* Host stand-in for libogc's gctypes.h, shared by the host harnesses
 * (tests/host/<name>_host): put "-I tests/host/ogc_common" after a harness's own
 * include folder. */
#ifndef __GCTYPES_H__
#define __GCTYPES_H__

#include <stdbool.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef volatile uint8_t vu8;
typedef volatile uint16_t vu16;
typedef volatile uint32_t vu32;
typedef float f32;
typedef double f64;

/* As libogc and the other host stubs define it (the same text, so a second
 * definition is not an error). */
#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))

#endif

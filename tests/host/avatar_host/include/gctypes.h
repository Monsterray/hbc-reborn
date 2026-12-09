// Host stand-in for libogc's gctypes.h (tests/host/avatar_host).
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
typedef float f32;
typedef double f64;

#define ATTRIBUTE_ALIGN(v) __attribute__((aligned(v)))

#endif

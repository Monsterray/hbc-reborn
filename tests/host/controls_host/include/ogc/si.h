// Host stand-in for libogc's si.h: the type bits controls.c reads, with
// libogc's values (tests/host/controls_host).
#ifndef __SI_H__
#define __SI_H__

#include <gctypes.h>

#define SI_ERROR_NO_RESPONSE 0x0008
#define SI_ERROR_BUSY 0x0080
#define SI_TYPE_MASK 0x18000000u
#define SI_TYPE_N64 0x00000000u
#define SI_TYPE_DOLPHIN 0x08000000u
#define SI_TYPE_GC SI_TYPE_DOLPHIN
#define SI_GC_WIRELESS 0x80000000u
#define SI_GC_NOMOTOR 0x20000000u
#define SI_GC_STANDARD 0x01000000u
#define SI_GC_CONTROLLER (SI_TYPE_GC | SI_GC_STANDARD)
#define SI_GC_RECEIVER (SI_TYPE_GC | SI_GC_WIRELESS)
#define SI_GBA (SI_TYPE_N64 | 0x00040000)

u32 SI_GetType(s32 chan);

#endif

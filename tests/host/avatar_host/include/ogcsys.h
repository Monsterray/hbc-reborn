// Host stand-in for what HBC's avatar.c takes from ogcsys.h: its threads
// and mutex (main.c runs the loader thread at once, in the caller) and the
// three GX calls avatar_draw makes (tests/host/avatar_host).
#ifndef __OGCSYS_H__
#define __OGCSYS_H__

#include <gctypes.h>

typedef u32 lwp_t;
typedef u32 mutex_t;
#define LWP_THREAD_NULL 0xffffffff
#define LWP_MUTEX_NULL 0xffffffff

s32 LWP_CreateThread(lwp_t *thread, void *(*entry)(void *), void *arg, void *stackbase, u32 stack_size, u8 prio);
s32 LWP_JoinThread(lwp_t thread, void **value);
s32 LWP_MutexInit(mutex_t *mutex, bool use_recursive);
s32 LWP_MutexLock(mutex_t mutex);
s32 LWP_MutexUnlock(mutex_t mutex);

#define GX_PERSPECTIVE 0
void GX_SetViewport(f32 x, f32 y, f32 w, f32 h, f32 near, f32 far);
void GX_SetScissor(u32 x, u32 y, u32 w, u32 h);
void GX_LoadProjectionMtx(f32 mt[4][4], u8 type);

#endif

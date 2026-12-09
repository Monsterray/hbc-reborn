/* Host stand-in for libogc's gu.h (tests/host/miigx_host): the matrix calls
 * sdk/mii makes, as libogc's C versions (gxrec.c). */
#ifndef __GU_H__
#define __GU_H__

#include <gctypes.h>

typedef struct {
	f32 x, y, z;
} guVector;

typedef f32 Mtx[3][4];
typedef f32 (*MtxP)[4];
typedef f32 Mtx44[4][4];
typedef f32 (*Mtx44P)[4];

void guPerspective(Mtx44 mt, f32 fovy, f32 aspect, f32 n, f32 f);
void guOrtho(Mtx44 mt, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f);
void guLookAt(Mtx mt, const guVector *camPos, const guVector *camUp, const guVector *target);
void guVecMultiply(const Mtx mt, const guVector *src, guVector *dst);

void c_guMtxIdentity(Mtx mt);
void c_guMtxCopy(const Mtx src, Mtx dst);
void c_guMtxConcat(const Mtx a, const Mtx b, Mtx ab);
void c_guMtxScale(Mtx mt, f32 xS, f32 yS, f32 zS);
void c_guMtxApplyScale(const Mtx src, Mtx dst, f32 xS, f32 yS, f32 zS);
void c_guMtxTrans(Mtx mt, f32 xT, f32 yT, f32 zT);
void c_guMtxTransApply(const Mtx src, Mtx dst, f32 xT, f32 yT, f32 zT);
u32 c_guMtxInverse(const Mtx src, Mtx inv);
void c_guMtxTranspose(const Mtx src, Mtx xPose);
void c_guMtxRotRad(Mtx mt, const char axis, f32 rad);

#define guMtxIdentity c_guMtxIdentity
#define guMtxCopy c_guMtxCopy
#define guMtxConcat c_guMtxConcat
#define guMtxScale c_guMtxScale
#define guMtxApplyScale c_guMtxApplyScale
#define guMtxTrans c_guMtxTrans
#define guMtxTransApply c_guMtxTransApply
#define guMtxInverse c_guMtxInverse
#define guMtxTranspose c_guMtxTranspose
#define guMtxRotRad c_guMtxRotRad

#endif

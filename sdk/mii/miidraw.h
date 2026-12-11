/*
 * miidraw.h - drawing Miis on a Wii (libogc, GX): a Mii's head as the Wii
 * draws it, from the console's own face models, and a body to go with it.
 * sdk/mii, with mii.h. MIIDRAW_VERSION below.
 *
 *   mii_res_load(&res, NULL)      the face models: RFL_Res.dat, which the
 *                                 user saves to sd:/wiimenu/mii with HBC's HOME >
 *                                 HBC > Save Wii Menu art (never ship it)
 *   mii_model_make(&res, &m, ...) one Mii, built: its head's shapes placed
 *                                 as the Wii places them, its face drawn for
 *                                 each expression, a body in its colours
 *   mii_capture(model, ...)       draw it, posed, into a texture with alpha
 *                                 (the head alone: mii_icon)
 *   mii_draw(model, ...)          or draw it straight into your 3D scene
 *   mii_fx_load(&fx, NULL, NULL)  the Mii Channel's particle effects (a
 *                                 sneeze, speech balloons, dust, Zzz),
 *                                 played by mii_fx_step, drawn by
 *                                 mii_fx_draw (miifx.c)
 *
 * Many Miis (a crowd, a plaza): build them with mii_model_build and
 * mii_model_opts: one mii_cache for all of them (identical parts are kept
 * once), only the expressions you draw, levels of detail (opts.lods with
 * mii_body_make_lods; each frame pose.lod = mii_body_lod_for), and the
 * faces drawn by the GPU (opts.gpu_faces, then mii_model_make_faces between
 * frames). sdk/mii/README.md, "Many Miis", has the numbers.
 *
 * How it draws (docs/mii/rendering.md has the sources):
 *   - The head is RFL's (the Wii's face library): each part's shape from
 *     RFL_Res.dat, placed by the faceline's nose, beard and hair anchors and
 *     the Mii's sizes and positions, coloured from RFL's tables.
 *   - The face (eyes, eyebrows, mouth, mustache, mole) is one texture per
 *     expression, laid out as RFL lays them out: composited on the CPU, or
 *     drawn by the GPU (gpu_faces) as RFL does, with smaller levels
 *     (mipmaps) down to 32 px as RFL's "M" resolutions. The parts are
 *     coloured by TEV as RFLDrawOpaCore and RFLDrawXluCore colour them:
 *     each part's colour a konstant (skin under make-up, the cap, glasses,
 *     hair), its texture in RFL_Res.dat's own format, then the light: two
 *     TEV stages, no EFB format change.
 *   - The body: RFL has none. With the Mii Channel's own (maleBody.brres,
 *     femaleBody.brres, which Save Wii Menu art copies beside RFL_Res.dat:
 *     mii_body_load, mii_model_set_body) it is the Wii's, posed by the Mii
 *     Channel's animations; without, this library's own. Either way a shirt
 *     in the favourite colour, trousers grey (gold for a special Mii), and
 *     scaled by height and build.
 *   - Units: the head's (a faceline is about 50 tall). Y is up, +Z is the
 *     way the Mii faces, the feet stand on Y = 0.
 *
 * Calling:
 *   - Every call that can fail returns >= 0 or a negative MII_E_* (mii.h).
 *   - mii_model_make takes about 0.1 s and, with all seven expressions at
 *     128 px, about 343 KiB with their levels (one expression: about 73 KB; with a cache
 *     shared by many Miis, 12 to 31 KB each). Call it outside the frame
 *     loop, from any thread (it writes no GX commands; Miis sharing a
 *     cache are built and freed on one thread at a time). Drawing replays
 *     display lists: a Mii puts under 2 KB into the GX FIFO a frame (the
 *     body's matrix palette), not its vertices, and costs the CPU about
 *     16 us when it shares a pose, about 70 us posing its own (measured on
 *     the Wii: docs/mii/README.md, "The body"; a frame's commands should
 *     stay well under the FIFO).
 *   - mii_capture and mii_draw leave GX state changed (see each): restore
 *     yours after them.
 *
 * Building: on the Wii, drawing needs all six files: mii.h, mii.c,
 * miidraw.h, miidraw.c, miibody.c and miifx.c (drawing calls the body and
 * effects code: without the last two the link misses mii_body_world,
 * mii_body_shadow and mii_fx_draw). Link -lwiiuse -lbte -logc -lm, in that
 * order. With -DMII_NO_OGC the parts that touch only
 * bytes (the resource, meshes, the composited face, the effects' simulation)
 * build on a PC, for tools and tests. This file and miidraw.c are in the public domain.
 */

#ifndef MIIDRAW_H
#define MIIDRAW_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mii.h"

#ifndef MII_NO_OGC
#include <ogc/gx.h>
#include <ogc/gu.h>
#else
typedef float Mtx[3][4];      /* libogc's, for mii_view and mii_pixels_tall on a PC */
typedef float Mtx44[4][4];
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MIIDRAW_VERSION "2.6.0"   /* 2.6.0: effects keep their alpha in an icon (mii_fx_draw_alpha); mii_gpu_begin chains the app's draw-sync callback; the body's shadow keeps its alpha in captures; CPU faces sampled 1/32 px off the pixel centre, as the GPU; GPU faces invalidate the texture cache for each expression; builds with libogc2; 2.5.0: smooth edges for a Mii drawn each frame, opt-in (mii_smooth_init, mii_smooth_capture, mii_smooth_draw, mii_smooth_free); the face size for a Mii's size on screen (mii_mask_size_for, mii_face_pixels); CPU faces and mii_tex_rgb5a3 cut each channel as the GPU's copy does; 2.4.0: as RFL colours: konstant colours, the shape textures in RFL_Res.dat's own format (mii_tex.fmt, mii_tex_size), s16 normals, two TEV stages; faces with RFL's levels down to 32 px, each drawn afresh (mii_tex.levels, mii_tex_rgb5a3_size takes levels); icons keep the translucent layers' alpha; 2.3.0: the light a choice (mii_light, pose.light: MII_LIGHT_ICON, _MID, _SOFT); the GPU's time (mii_gpu_begin, mii_gpu_end, mii_gpu_ticks); 2.2.0:mii_view takes fovy (MII_VIEW_FOVY, MII_ICON_FOVY); as RFL: straight face-mask colour, its icon light, late Z after mii_fx_draw, no dither in the offscreen passes; 2.1.1 (HBC 1.16.6): mii_anim_cues_from, where each frame's cues start (a loop begun again as a one-shot, no lap back); 2.1.0 (HBC 1.16.6): the Mii Channel's timing: mii_fade_weight its 10-frame fade (the eased one is mii_fade_smooth), mii_anim_rate, mii_anim_speed, mii_anim_cues, mii_face (mii_anim_face in place of mii_anim_expression), mii_body.empty; 2.0.1: the declarations in the order an app calls them (resource, build, faces, body, pose, camera, draw, icons, effects), mii_view and mii_pixels_tall build on a PC; 2.0.0 (HBC 1.16.5): mii_body_attach refers to the caller's copy, mii_art_read, the TEV stage-1 order sent back, mii_anim_frame(NULL); 1.6.0 (HBC 1.16.2): the files in sd:/wiimenu/mii, with sd:/mii as the fallback (mii_art_fopen); 1.1.0 (HBC 1.11.0): the Wii's body, mii_view; 1.1.1: its depth; 1.2.0 (HBC 1.12.0): crowds; 1.2.1: levels by eye, hair whole; 1.3.0: animations loop or play once (mii_anim_frame), 4-byte rotation keys (bodyWallow); 1.4.0: the Mii Channel's look (env shading, the shadow, faces for the animations); 1.4.1: the C matrix product, not libogc's paired-single one; 1.5.0: Z writes left on (the effects, GPU faces: a crowd in the clear colour), mii_fx_place_in, mii_fx_state.replaced, pose.reuse for mii_body_pose and mii_fx_place; 1.5.1: the shadow on the floor at every height and build, not lifted with the feet */
/* Where HBC's HOME > HBC > Save Wii Menu art puts the Wii's own Mii files
 * (HBC 1.16.2 on). Older HBCs used MII_OLD_DIR: mii_art_fopen falls back to
 * it, so a card saved before still works. */
#define MII_ART_DIR "sd:/wiimenu/mii"
#define MII_OLD_DIR "sd:/mii"
#define MII_RES_PATH MII_ART_DIR "/RFL_Res.dat"

/* fopen(path, "rb"); a file in MII_ART_DIR that is not there is looked for
 * under the same name in MII_OLD_DIR. NULL with errno set when neither is. */
static inline FILE *mii_art_fopen(const char *path) {
	static const char dir[] = MII_ART_DIR "/";
	char old[160];
	FILE *f = fopen(path, "rb");

	if (f || (errno != ENOENT && errno != ENOTDIR) || strncmp(path, dir, sizeof(dir) - 1) ||
			strlen(path) - (sizeof(dir) - 1) >= sizeof(old) - sizeof(MII_OLD_DIR "/"))
		return f;
	snprintf(old, sizeof(old), MII_OLD_DIR "/%s", path + sizeof(dir) - 1);
	return fopen(old, "rb");
}

/* A whole file (mii_art_fopen's fallback included) into *data, malloc'd,
 * for you to free; at most 16 MB. MII_E_NO_FILE when it is not there,
 * MII_E_FORMAT when it is empty or larger, MII_E_IO, MII_E_MEM. */
int mii_art_read(const char *path, void **data, size_t *size);

/* ---- The face models ----------------------------------------------------- */

/* RFL_Res.dat, checked: 18 archives, a version RFL accepts (0x39D on), every
 * archive and file inside the file. */
typedef struct {
	const uint8_t *data;
	uint32_t size;
	uint16_t version;
	uint32_t arc[18];      /* each archive's offset */
	uint16_t count[18];    /* its file count */
	void *owned;           /* what mii_res_load allocated */
} mii_res;

/* Checks a copy in memory and refers to it (keep it alive). */
int mii_res_attach(mii_res *res, const void *data, size_t size);
/* Reads and checks a file (path NULL: MII_RES_PATH). MII_E_NO_FILE when it
 * is not there: ask the user to save it from HBC's HOME menu. */
int mii_res_load(mii_res *res, const char *path);
void mii_res_free(mii_res *res);

/* Declared here for the model and the icons; defined below with the
 * bodies (miibody.c) and the effects (miifx.c). */
typedef struct mii_body mii_body;
typedef struct mii_fx_state mii_fx_state;
#define MII_BODY_BONES 32

/* ---- A Mii, built -------------------------------------------------------- */

enum {
	MII_EXPR_NORMAL,
	MII_EXPR_SMILE,
	MII_EXPR_ANGER,
	MII_EXPR_SORROW,
	MII_EXPR_SURPRISE,
	MII_EXPR_BLINK,
	MII_EXPR_OPEN_MOUTH,
	MII_EXPR_COUNT
};

typedef struct mii_cache mii_cache;   /* below: parts shared between Miis */

#define MII_HEAD_LODS 4        /* coarser heads mii_model_opts.lods can ask for */

/* One part's triangles, each vertex x y z, nx ny nz, s t. */
typedef struct {
	int count;             /* vertices, three to a triangle */
	float *v;              /* as floats (on the Wii, freed once packed) */
	uint32_t color;        /* 0xRRGGBBAA: the konstant its texture is coloured with (RFL's table) */
	int tex;               /* MII_TEX_*, MII_TEX_COUNT for the face (mask), or -1: the colour alone */
	int flip;              /* mirrored: its triangles wind the other way */
	/* Packed, as the GPU draws it (RFL keeps its shapes as s16 too): the
	 * distinct vertices, each array 32-byte aligned in one block: positions
	 * s16 x 3 with pos_frac fraction bits, normals s16 x 3 (14, as RFL's),
	 * texture coordinates s16 x 2 (st_frac); and each corner's vertex. */
	int nverts;
	int pos_frac, st_frac;
	uint8_t *pack;
	uint32_t pack_nrm, pack_st;   /* where the normals and coordinates start */
	uint16_t *idx;         /* count corners (on the Wii, in the display list instead) */
	void *dl;              /* on the Wii: the triangles as a GX display list */
	uint32_t dl_size;
	/* Coarser levels (mii_model_opts.lods): fewer triangles over the same
	 * vertices. On a PC each level's corners follow the full list in idx
	 * (lod_first); on the Wii its own list follows in dl (lod_at, lod_size). */
	int lods;
	int lod_count[MII_HEAD_LODS];
	uint32_t lod_first[MII_HEAD_LODS];
	uint32_t lod_at[MII_HEAD_LODS], lod_size[MII_HEAD_LODS];
	void *shared;          /* a mii_cache entry holding pack and dl (on a PC, idx), or NULL */
	uint32_t whole;        /* with a cache: the hash it finds this part again by */
} mii_mesh;

enum { MII_TEX_FACE, MII_TEX_CAP, MII_TEX_NOSELINE, MII_TEX_GLASS, MII_TEX_COUNT };

/* A texture: on the Wii, GX's tiles (rgba NULL once built); on a PC,
 * linear RGBA bytes (a shape's texture as RFL_Res.dat holds it: TEV
 * colours it when it is drawn). With levels > 1 each smaller level, half
 * the last each way, follows the one before in the same buffer. */
typedef struct {
	int w, h;
	int fmt;               /* GX_TF_*: a shape's texture's own (RFL_Res.dat: I4, I8, IA4, IA8,
							* RGB5A3), RGB5A3 for the faces */
	int levels;            /* 1, or with the smaller levels (a face: down to 32 px) */
	int wrap_s, wrap_t;    /* 0 clamp, 1 repeat, 2 mirror (GX's values) */
	uint8_t *rgba;
#ifndef MII_NO_OGC
	void *gx;              /* in fmt, 32-byte aligned: mii_tex_size bytes */
	GXTexObj obj;
#endif
	void *shared;          /* a mii_cache entry holding gx (on a PC, rgba), or NULL */
} mii_tex;

/* Its bytes on the GPU (fmt, w, h and levels), on a PC too. */
uint32_t mii_tex_size(const mii_tex *t);
/* The texture as GX's RGB5A3 (RFL's format for its faces): 4 x 4 tiles of
 * big-endian 16-bit texels, opaque ones 1RRRRRGGGGGBBBBB, the rest
 * 0AAARRRRGGGGBBBB, each level after the one before;
 * mii_tex_rgb5a3_size(w, h, levels) bytes. What the Wii uploads for a face
 * the CPU composited; portable, for tests. */
uint32_t mii_tex_rgb5a3_size(int w, int h, int levels);
void mii_tex_rgb5a3(const mii_tex *t, uint8_t *out);

/* Head parts, in drawing order: opaque, then (from MII_PART_MASK) the
 * translucent ones. Body parts follow. */
enum {
	MII_PART_BEARD, MII_PART_NOSE, MII_PART_FOREHEAD, MII_PART_HAIR, MII_PART_CAP,
	MII_PART_FACELINE, MII_PART_MASK, MII_PART_NOSELINE, MII_PART_GLASS,
	MII_HEAD_PARTS,
	MII_BODY_TORSO = MII_HEAD_PARTS, MII_BODY_HIPS, MII_BODY_LEG, MII_BODY_SHOE,
	MII_BODY_ARM, MII_BODY_HAND, MII_BODY_NECK,
	MII_PARTS
};

/* A built Mii. Read what you need (m, the bounds below); the rest is the
 * library's own, written by building and drawing. */
typedef struct {
	mii m;
	mii_mesh part[MII_PARTS];
	mii_tex tex[MII_TEX_COUNT];
	mii_tex mask[MII_EXPR_COUNT];
	float body_scale[2];   /* width and height of the body, from build and height */
	float head_y;          /* where the chin sits, body scaled */
	float shoulder[3];     /* the right shoulder (mirror X for the left) */
	float hip[3];          /* the right leg's top */
	float arm_len;         /* shoulder to the hand's centre, unscaled */
	float shoe[2];         /* a shoe's centre: height and how far forward */
	/* With a Wii body (mii_model_set_body): */
	const mii_body *body;
	float bone_scale[MII_BODY_BONES][3];   /* each bone's own scale, from height and build */
	float ground;          /* lifts the bind pose's feet to Y = 0 */
	float *skin_pos, *skin_nrm;   /* posed by mii_body_skin (the CPU reference; made by its first call) */
	/* The GPU's palette: each matrix id's position (3 x 4) and normal (3 x 3)
	 * matrix, a ring of MII_PALETTES so a draw does not rewrite one the GPU
	 * may still be reading: up to that many draws of this model between two
	 * GX_DrawDone. */
	float (*pal_pos)[3][4];
	float (*pal_nrm)[3][3];
	float (*pal_env)[3][4];   /* the texture matrices: each id's normal to the env texture */
	/* The bones as the last draw posed them (mii_pose.reuse): each one's
	 * matrices, and the head's place. */
	float (*last_pm)[3][4];
	float (*last_w)[3][4];   /* unscaled: the normals' rotation */
	float last_head[3][4];
	int posed;
	int pal_next;
	int pal_size;          /* entries in each: the body's matrix ids, rounded up to 8 */
	uint32_t shirt, pants; /* colours, 0xRRGGBBAA */
	int mask_size;         /* as built (mii_model_opts) */
	unsigned expressions;
	mii_cache *cache;
	int gpu_faces, faces_pending;   /* mii_model_opts.gpu_faces; faces still to draw */
	/* On the Wii, each head level as two display lists (made by its first
	 * draw): the parts' state and triangles before the face, and after it,
	 * so a draw is a few matrix loads, the face and two calls. Scratch,
	 * written by drawing. */
	void *head_dl[MII_HEAD_LODS + 1][2];
	uint32_t head_dl_size[MII_HEAD_LODS + 1][2];
} mii_model;

/* Which expressions' faces to build: MII_EXPR_BIT(MII_EXPR_SMILE) | ...
 * Each is a texture of its own (128 px: 42 KiB on the GPU with its 64 and
 * 32 px levels), so build only
 * those you draw, as RFLInitCharModel's expression flags do. The normal
 * face is always built; drawing one not built draws it. */
#define MII_EXPR_BIT(e) (1u << (e))
#define MII_EXPRS_ALL ((1u << MII_EXPR_COUNT) - 1)

/* Miis built with one cache share the parts that come out the same: the
 * same hair, face shape, nose or glasses, the same textures, even the same
 * face. Free the cache after every model built with it; one thread at a
 * time. */
mii_cache *mii_cache_new(void);
void mii_cache_free(mii_cache *cache);
/* What it holds: distinct parts, their bytes, and how many models' parts
 * use them. */
void mii_cache_stats(const mii_cache *cache, int *entries, uint32_t *bytes, int *users);

typedef struct {
	int mask_size;         /* the face texture's side: 32, 64, 128 or 256 (0: 128) */
	unsigned expressions;  /* MII_EXPR_BIT()s (0: all of them) */
	mii_cache *cache;      /* share identical parts with other Miis built with it, or NULL */
	/* Coarser heads for Miis far off, drawn by mii_pose.lod: 0 to
	 * MII_HEAD_LODS levels, each changing the head by no more than half a
	 * pixel at a Mii 150, 90, 50 and 25 pixels tall (drawn smaller: from
	 * 90, 39, 30.5 and 25), the hair by a quarter.
	 * A head is about 480 triangles, more than a far body: in a crowd the
	 * GPU's time is mostly heads (docs/history/1.11.md, 1.11.8). Some ms to build;
	 * Miis sharing a part through a cache share its levels. */
	int lods;
	/* 1: the faces drawn by the GPU, as RFL does (RFLiMakeTexture): about
	 * 0.08 ms each against 1 to 6 ms on the CPU. They need the EFB, so
	 * mii_model_build leaves them to mii_model_make_faces, which the thread
	 * that draws calls between frames (as mii_capture). Until then the
	 * model draws without a face. A PC build draws them on the CPU. */
	int gpu_faces;
} mii_model_opts;

/* Builds a Mii (opts NULL: 128 px, every expression). Free it with
 * mii_model_free. On the Wii only the GPU's copies are kept: the mii_tex
 * rgba pointers are NULL after it (on a PC, which has no GPU copy, they
 * stay). */
int mii_model_build(const mii_res *res, const mii *m, const mii_model_opts *opts, mii_model *out);
/* mii_model_build with that mask size and every expression. */
int mii_model_make(const mii_res *res, const mii *m, int mask_size, mii_model *out);
/* Rebuilds the model's faces (the expressions it was built with) at
 * another size: 32 px for a Mii far off, 128 near (the faces are most of a
 * Mii's memory). About as long as building them did. With gpu_faces it
 * only asks: mii_model_make_faces draws them (faces_pending), and the old
 * ones draw until then. On failure the model keeps its faces. Do not call
 * it while the GPU may still draw the model. */
int mii_model_set_mask_size(mii_model *model, const mii_res *res, int mask_size);
void mii_model_free(mii_model *model);

/* Uses a loaded body (male or female, to match the Mii) for this model in
 * place of the built one, whose parts it frees; the body must outlive the
 * model. 0 or MII_E_*. */
int mii_model_set_body(mii_model *model, const mii_body *body);
/* Frees a part's triangles, leaving it empty. */
void mii_mesh_free(mii_mesh *mesh);

/* Triangles (ntri index triples) as strips, the way the GPU takes them
 * cheapest: a strip of n vertices draws n - 2 triangles, and the GPU
 * transforms each vertex it is sent (its vertex cache holds what it reads,
 * not what it works out). Greedy: from the triangle with the fewest free
 * neighbours, on through the neighbour across the strip's last edge, the
 * winding kept. out gets the strips' vertices, lens each strip's length;
 * returns how many strips (each at most 65535 vertices), or -1 (no
 * memory). out needs 3 * ntri entries, lens ntri. */
int mii_strips(const uint16_t *tri, int ntri, uint16_t *out, uint16_t *lens);

#ifndef MII_NO_OGC
/* Draws a model's faces with the GPU (mii_model_opts.gpu_faces), as RFL's
 * RFLiMakeTexture: the parts as quads into the EFB's corner, coloured by
 * TEV, copied out as RGB5A3. Call it between frames, on the thread that
 * draws: after your last copy, before you draw the next frame. It leaves
 * the corner in `clear` (your clear colour), the copy clear colour at
 * `clear` (Z 0xFFFFFF), the pixel format RGB8_Z24, the dither on (it draws
 * undithered; on is GX_Init's, whatever yours was), Z on (LEQUAL, update),
 * TEV swap tables 1 to 3 at GX's defaults, and changes the viewport,
 * scissor, projection, copy filter, vertex format, channels, TEV, blending
 * and culling: set yours again. */
int mii_model_make_faces(mii_model *model, const mii_res *res, GXColor clear);
#endif

/* ---- The Wii's own bodies (miibody.c) ------------------------------------ */

/* The Mii Channel's male and female bodies (maleBody.brres, femaleBody.brres
 * in its Character.szs), which HBC's Save Wii Menu art copies next to the
 * faces. Nintendo's, like RFL_Res.dat: read the user's own, never ship them.
 * Each holds a 20-bone skeleton, two skinned meshes (the shirt with its
 * hands, and the trousers) and 21 animations (bodyWait, bodyGreeting,
 * bodyWalk, bodyRun, bodyTalk, ...). Without them mii_model_make builds a
 * body of its own. */
#define MII_BODY_MALE_PATH MII_ART_DIR "/maleBody.brres"
#define MII_BODY_FEMALE_PATH MII_ART_DIR "/femaleBody.brres"
#define MII_PALETTES 4
#define MII_BODY_ANIMS 32

typedef struct {
	char name[20];
	int parent;            /* bone index, or -1 */
	int matrix;            /* the MDL0 matrix id its vertices use */
	float s[3], r[3], t[3];   /* local bind scale, rotation (degrees, X then Y then Z), translation */
	float bind_rot[3][3];  /* world rotation in the bind pose */
} mii_bone;

typedef struct {
	char name[24];
	int frames;
	int loop;              /* 1: plays round and round (bodyWait); 0: once (bodyGreeting) */
	struct {
		uint32_t code;     /* CHR0 v3 code: what is animated, constant, its format */
		float c[9];        /* constants: scale, rotation, translation (X Y Z each) */
		const uint8_t *keys[9];   /* keyframes, where not constant */
	} track[MII_BODY_BONES];
	int has[MII_BODY_BONES];
} mii_anim;

/* One MDL0 object as the GPU draws it: its own display list (the primitives'
 * vertex format rewritten to GX_VTXFMT1, so the head's VTXFMT0 is left
 * alone), with indexed matrix loads that take each bone's matrices from the
 * model's palette (GX_POSMTXARRAY, GX_NRMMTXARRAY) by matrix id. */
typedef struct {
	uint8_t *dl;           /* 32-byte aligned, padded with GX_NOPs */
	uint32_t dl_size;
	uint32_t vcd;          /* the MDL0 vertex descriptor (CP 0x50) */
	int mesh;              /* 0 the shirt (with the hands), 1 the trousers */
	int pos, nrm;          /* which of the vertex arrays */
} mii_body_obj;

/* A vertex array as the GPU reads it: a 32-byte aligned copy. */
typedef struct {
	uint8_t *gx;
	uint32_t stride;
	uint8_t fmt, frac;     /* GX_U8 .. GX_F32, and the fixed-point shift */
} mii_body_array;

#define MII_BODY_OBJS 8
#define MII_BODY_MATRICES 64   /* matrix ids a body may use */
#define MII_POSE_MEMO 16       /* poses a body remembers */
#define MII_BODY_LODS 4        /* levels of detail mii_body_make_lods can add */

/* A coarser body (mii_body_make_lods): each object's own display list, its
 * triangles a subset of the body's vertices (no new vertex data). */
typedef struct {
	uint8_t *dl[MII_BODY_OBJS];
	uint32_t dl_size[MII_BODY_OBJS];
	int tris;              /* triangles, all objects */
	float err;             /* the largest fold this level made, in body units */
} mii_body_lod;

/* A pose's bones, local (each one's rotation and translation from its
 * parent, before any Mii's scale): what the animation keys give, worked out
 * once for every Mii at that frame. s is each bone's own animated scale,
 * not passed to its children (only shadow_model's changes: the shadow
 * shrinks as a Mii leaves the ground). */
typedef struct {
	const void *a, *a2;    /* the animations (NULL: none), */
	float f, f2, w;        /* their frames and the fade */
	float r[MII_BODY_BONES][3][3], t[MII_BODY_BONES][3], s[MII_BODY_BONES][3];
} mii_pose_memo;

/* An I8 texture of the body's file, as the GPU reads it (32-byte aligned). */
typedef struct {
	uint8_t *gx;           /* NULL: the file has none */
	uint16_t w, h;
} mii_body_tex;

/* A loaded body. Read-only to the app once loaded: drawing writes only its
 * pose memo (below). */
struct mii_body {
	const uint8_t *data;   /* the file, kept: animation keys point into it */
	uint32_t size;
	uint8_t owned;         /* mii_body_load allocated data */
	int nbones;
	mii_bone bone[MII_BODY_BONES];
	int head, chest;       /* bone indexes */
	int nverts;            /* skin vertices: a bone, a position and a normal in its space */
	int vcap;
	uint8_t *vbone;
	float *vpos, *vnrm;
	int ntris[2];          /* index triples into the skin vertices: shirt, trousers */
	uint16_t *tris[2];
	int nanims;
	mii_anim anim[MII_BODY_ANIMS];
	/* For the GPU: the objects, their arrays, and matrix id -> bone. */
	int nobjs;
	mii_body_obj obj[MII_BODY_OBJS];
	mii_body_array pos_array[8], nrm_array[8];
	int nmatrices;         /* matrix ids 0 .. nmatrices - 1 */
	int8_t matrix_bone[MII_BODY_MATRICES];   /* the bone with that id, or -1 */
	/* The last MII_POSE_MEMO poses drawn: Miis at the same frame of the same
	 * animation pose once between them. Scratch, written by drawing: draw a
	 * body's models from one thread. */
	mii_pose_memo *memo;
	int memo_next;
	int wait_anim;         /* bodyWait's index (or -1): a pose's anim 0 */
	uint32_t memo_hits, memo_misses;
	/* 1: one of the Mii Channel's Empty bodies (maleBodyEmpty.brres,
	 * femaleBodyEmpty.brres): Wait stands still on it and the face does not
	 * blink (mii_anim_rate, mii_anim_face), as in the channel. mii_body_load
	 * sets it from the file's name; after mii_body_attach, set it yourself. */
	int empty;
	/* The Mii Channel's look (sdk/mii 1.4.0), from the file's materials:
	 * env, the light the shirt and trousers reflect (outer and pants: their
	 * colour plus the texel squared, the texel picked by the normal as the
	 * camera sees it); the shadow, a quad on the floor under shadow_model
	 * (its texture's intensity the alpha, in shadow_rgb). */
	mii_body_tex env, shadow_tex;
	int shadow;            /* shadow_model's bone index, or -1 */
	float shadow_half;     /* half the quad's side (37.5) */
	uint8_t shadow_rgb[3];
	/* Levels of detail (mii_body_make_lods): lod[0] is level 1. */
	int full_tris;         /* the whole body's triangles */
	int nlods;
	mii_body_lod lod[MII_BODY_LODS];
};

/* Checks and parses a copy in memory and refers to it, like mii_res_attach:
 * keep it alive until mii_body_free, which does not free it. */
int mii_body_attach(mii_body *body, const void *data, size_t size);
/* Reads one (path NULL: the male body). MII_E_NO_FILE without it. */
int mii_body_load(mii_body *body, const char *path);
void mii_body_free(mii_body *body);
/* The animation named so ("bodyWait"), or -1. */
int mii_body_anim(const mii_body *body, const char *name);
/* The frame for pose.frame (and from_frame) `seconds` into animation anim
 * (1 + its index, as pose.anim), at 60 a second: a looping one's unwrapped,
 * counting on past its end (frames wrap as they are drawn, and
 * mii_anim_cues needs them counted on); a one-shot plays once and holds its
 * last frame. *done (may be NULL) says a one-shot has ended (never for a
 * looping one). */
float mii_anim_frame(const mii_body *body, int anim, float seconds, int *done);

/* The Mii Channel's timing (drawing 2.1.0), read from its own program: how
 * fast it plays each animation, what it does at which frame, and how it
 * moves the face. */

/* How fast the channel plays animation anim (1 + its index): frames of the
 * animation a frame, at 60 a second. bodyWalk 1.45 x speed; bodyRun 4.0 x
 * speed, or 2.2 x speed with slow_run (in the channel's code, 4.0 for the
 * Mii objects it makes in groups, 2.2 for those made one at a time; which
 * screen shows which kind was not checked); bodyWait 1, or 0 on an Empty
 * body (it stands still); any other 1, and 1 without a body. speed:
 * mii_anim_speed. For mii_anim_frame, pass the seconds times the rate. */
float mii_anim_rate(const mii_body *body, int anim, float speed, int slow_run);
/* The channel's speed for a Mii of this height (0 to 127): 0.6 over the
 * height's body scale (0.5 + 0.77 x height / 128), so a tall Mii steps more
 * slowly: 1.2 at 0, about 0.68 at 64, 0.47 at 127. */
float mii_anim_speed(int height);

/* What the channel does at a frame of an animation. */
enum {
	MII_CUE_STEP,     /* a foot down (bodyWalk, bodyRun): its footstep sound */
	MII_CUE_GROUND,   /* the body hits the ground (bodySlap_00 and _03 flung, bodyGetDown): its thud */
	MII_CUE_EFFECT,   /* it starts `effect` (mii_fx_find) */
	MII_CUE_MARK      /* a frame its program waits for (bodyGreeting 23, bodyTalk 0) */
};
typedef struct {
	const char *anim;      /* "bodyWalk", ... */
	float frame;
	int kind;              /* MII_CUE_* */
	const char *effect;    /* MII_CUE_EFFECT's: "Nc_slapsmoke01", ...; else NULL */
} mii_cue;
/* The cues animation anim passes from frame `from` up to `to`: each at a
 * frame with from <= frame < to, as the channel tests them (from: the last
 * frame's, to: this one's). Frames as pose.frame: a looping animation counts
 * on past its end and has its cues again each time round. Up to max of
 * them into out, in order; returns how many it put there, so a loop over
 * out stays inside it. out NULL: returns how many there are. */
int mii_anim_cues(const mii_body *body, int anim, float from, float to, const mii_cue **out, int max);
/* The `from` for this frame's mii_anim_cues (drawing 2.1.1), for an app that
 * calls it once a frame: last_anim and last_frame as the last call had them
 * (anim, and its `to`). The same animation going on: last_frame, so each cue
 * comes once. A new animation, or one begun again (frame below last_frame:
 * a one-shot restarted, or a loop the app started over): `step` frames (the
 * frames since the last call) before this one, so a cue at its first frames
 * comes now and none from before the restart comes again. */
float mii_anim_cues_from(int last_anim, float last_frame, int anim, float frame, float step);

/* The face as the channel moves it: a mode, and a phase that random steps
 * move on each frame. The channel shows only Normal, Blink and OpenMouth;
 * the other four expressions are for the app to set (pose.expression). */
enum {
	MII_FACE_KEEP,         /* the face stays as it is */
	MII_FACE_NORMAL,       /* Normal, still (the channel's Empty bodies) */
	MII_FACE_BLINKING,     /* Normal, blinking for about 5 frames about every 300 (5 s) */
	MII_FACE_TALKING,      /* the mouth opening and closing about every 15 frames, 1 in 5 times a pause of about a second */
	MII_FACE_EYES_SHUT     /* Blink held: asleep, sneezing */
};
typedef struct {
	int mode;              /* MII_FACE_*: change it with mii_face_mode */
	float phase;           /* where in the blink or the talk */
	int expression;        /* the face now (MII_EXPR_*), for pose.expression */
	uint32_t seed;         /* the random state: any value; a seed gives the same face each time */
} mii_face;
/* A new mode: BLINKING starts up to 250 frames into its 300, TALKING with
 * the mouth shut, 60 to 65 (open from 68). KEEP, or the mode it has: it
 * goes on as it was. All zero (KEEP, Normal) is a face. */
void mii_face_mode(mii_face *face, int mode);
/* The face `frames` on (1 a frame at 60 a second), also in face->expression. */
int mii_face_step(mii_face *face, float frames);
/* The mode the channel gives animation anim: TALKING for bodyTalk and
 * bodyTalk_01, EYES_SHUT for bodyCatnap_00 and the sneeze (bodysnart_00,
 * _01), BLINKING for every other (bodyCatnap_01 wakes blinking; the slaps,
 * slips and bodyWallow too), NORMAL in place of BLINKING on an Empty body
 * (the channel gives those only Walk, Wait and Run); KEEP without a body
 * or animation. */
int mii_anim_face(const mii_body *body, int anim);

/* Makes coarser levels of the body, as games draw a crowd's far Miis (Wii
 * Party's bodies go 2,092, 1,296, 776, 448, 240 triangles), up to
 * MII_BODY_LODS: each level folds while a fold moves the surface by no
 * more than its tolerance (body units, finest first). NULL: 0.57, 0.94,
 * 1.7 and 3.4, half a pixel at a Mii 150, 90, 50 and 25 pixels tall,
 * finer than each level needs where mii_body_lod_for draws it; n 0: all
 * four. Built here from the user's own body, so nothing Nintendo made is
 * shipped: each step folds a vertex into a neighbour on the same bone, the
 * fold that moves the surface least (quadric error over the area behind
 * it), keeping open edges and turning no triangle more than 60 degrees.
 * It frees the levels made before: not while the GPU may still draw them.
 * With your own tolerances, n is how many (1 to MII_BODY_LODS).
 * 0 or MII_E_*. */
int mii_body_make_lods(mii_body *body, const float *tolerances, int n);
/* The level for a Mii this many pixels tall on screen (mii_pixels_tall):
 * 0 (the whole body) from 90, then one level more under each of 90, 39,
 * 30.5 and 25, as far as made. Chosen by eye on a real Wii, Miis walking
 * through the levels (tests/apps/mii_app parade). */
int mii_body_lod_for(const mii_body *body, float pixels_tall);

/* ---- Posing ---------------------------------------------------------------- */

/* The light mii_draw lights a Mii with: one light, the same strength at any
 * distance, and an ambient colour; each part's colour times their sum
 * (clamped at full). `from`: where the light stands in the world (the Mii
 * at the origin facing +Z, +X the viewer's right, +Y up; a head is about 50
 * tall), so it stays with the scene as the camera moves; thousands away it
 * lights from one direction. Pass one in mii_pose.light. */
typedef struct {
	uint8_t color[3], ambient[3];   /* R, G, B */
	float from[3];
} mii_light;
/* RFL's icon light (RFLiMakeIcon), what mii_icon and a NULL pose.light use:
 * white from (1600, 1500, 6000), in front, up and to the viewer's right;
 * ambient 160. Most of what faces the viewer is lit to full: flat on a
 * whole Mii. */
extern const mii_light mii_light_icon;
/* sdk/mii's before 2.2.0: grey 170 from (-900, 1100, 1400), up and to the
 * viewer's left; ambient 112. Nothing facing the viewer reaches full.
 * HBC's avatar. */
extern const mii_light mii_light_soft;
/* Between them, from RFL's side: grey 170 from (1600, 1500, 6000), ambient
 * 128. */
extern const mii_light mii_light_mid;
#define MII_LIGHT_ICON (&mii_light_icon)
#define MII_LIGHT_SOFT (&mii_light_soft)
#define MII_LIGHT_MID (&mii_light_mid)

/* Angles in radians. All 0: standing, facing the camera, arms down. */
typedef struct {
	float yaw;             /* the whole Mii, about Y */
	float head_yaw, head_pitch, head_roll;
	float arm_raise[2];    /* right, left: out to the side (pi/2 level, pi up) */
	float arm_swing[2];    /* forward (+) and back */
	float leg_swing[2];
	float bob;             /* up and down, in head units (a step, a jump) */
	float breathe;         /* 0 to 1: the chest a little fuller */
	int expression;        /* MII_EXPR_* */
	int head_only;         /* no body: the head, chin at Y = 0 */
	/* With a Wii body: 1 + one of its animations (mii_body_anim), or 0 to
	 * stand still (Wait's first frame); at this frame, counted at 60 a
	 * second and wrapping round. The arm, leg and breathing fields above
	 * are for the built body. */
	int anim;
	float frame;
	/* A cross-fade from the animation before, so a change of animation does
	 * not snap: from_anim and from_frame as anim and frame were, and
	 * from_weight its share, 1 at the change down to 0 (mii_fade_weight:
	 * the Mii Channel's 10 frames). Each bone's rotation is blended as a
	 * quaternion (the short way), its position linearly. 0: no fade.
	 * Frames wrap: let a looping animation (bodyWait) play on as it fades,
	 * but hold a finished one-shot (bodyGreeting) at its last frame, or the
	 * fade blends toward it starting over; mii_anim_frame does both. */
	int from_anim;
	float from_frame;
	float from_weight;
	/* 1: the bones as this model's last draw posed them, the fields above
	 * unread but the head's angles and the expression: a Mii far off posed
	 * every second or fourth frame costs about a third. mii_body_pose and
	 * mii_fx_place take them too: effects placed after the Mii is drawn
	 * (with reuse 1) follow it without posing it again. */
	int reuse;
	/* 0 the whole Mii; 1 to 4 coarser levels for a Mii far off
	 * (mii_body_lod_for): the Wii body's (mii_body_make_lods) and the
	 * head's (mii_model_opts.lods), each as far as it has levels. */
	int lod;
	/* 1: the Wii body's shadow under it (mii_body_shadow), drawn after the
	 * Mii, see-through, testing Z but not writing it. */
	int shadow;
	/* The ground this far under the Mii's feet (body units; a Mii picked up
	 * and carried): the shadow stays on it, smaller the higher the Mii. */
	float shadow_drop;
	/* The light (MII_LIGHT_ICON, MII_LIGHT_MID, MII_LIGHT_SOFT or your
	 * own), or NULL: MII_LIGHT_ICON. Read with pose.reuse too. */
	const mii_light *light;
} mii_pose;

/* pose.from_weight `seconds` after a change of animation, as the Mii Channel
 * cross-fades: the animation before gives way in a straight line over
 * MII_FADE_FRAMES frames at 60 a second (1/6 s): 1 at the change, 0.9 a
 * frame later, ... 0 from the 10th frame. */
#define MII_FADE_FRAMES 10
float mii_fade_weight(float seconds);
/* An eased fade instead, `length` seconds long: 1 at the change, a
 * smoothstep down to 0 (sdk/mii's only fade before 2.1.0; HBC used 0.4 s). */
float mii_fade_smooth(float seconds, float length);

/* The pose's bones in the world, for a Wii body (portable: tests use it):
 * each bone's rotation and position, the body scale applied. With
 * pose.reuse and a model drawn before, the bones as its last draw posed
 * them (mii_draw: the fields that pose unread), so effects placed after a
 * draw pose nothing again. This and the two below write the body's pose
 * memo, as drawing does: one thread per body. */
void mii_body_pose(const mii_model *model, const mii_pose *pose, float rot[][3][3], float pos[][3]);
/* The posed vertices into model->skin_pos and skin_nrm (3 floats each): the
 * CPU reference the GPU's palette is tested against. Without the memory
 * for them they stay NULL. */
void mii_body_skin(mii_model *model, const mii_pose *pose);
/* Each bone's matrices in the body's space for the pose: position = rotation
 * times the bone's own scale, then its position; normal = the rotation (unit
 * length kept: the GPU does not renormalise). What the GPU draws with,
 * before the camera and the model's placement. */
void mii_body_matrices(const mii_model *model, const mii_pose *pose, float pos[][3][4], float nrm[][3][3]);
/* The same, from a pose mii_body_pose worked out (model, its body and the
 * arrays must be valid: no checks). */
void mii_body_matrices_posed(const mii_model *model, float rot[][3][3], float at[][3], float pos[][3][4],
							 float nrm[][3][3]);
/* Where the shadow lies for the pose: a matrix taking the unit square (X
 * and Z from -1 to 1, Y 0) to the body's space, as the Mii Channel's
 * shadow_model has it: on the ground under the Mii (Y = 0, where the feet
 * stand at any height and build), as wide as its build,
 * and sized by the animation (bodyGetDown shrinks it to nothing as the Mii
 * is lifted, bodySlip_00 stretches it as it falls flat). 0 without a
 * shadow in the body's file (or a bone scaled to nothing); 1 and m. */
int mii_body_shadow(const mii_model *model, const mii_pose *pose, float m[3][4]);
/* Where to play an effect for the pose, in the Mii's own space: as
 * mii_draw draws it with no `place`. head 1: on the head bone as posed
 * (what the Mii Channel's animations also give as pSphere14), its X up the
 * neck, Y out of the face: the sneeze 110 in front of the face and where
 * it points, talk's balloons before the mouth, zzz over the head; for a
 * head_only pose, the chin at the origin, facing the front. head 0: on the
 * ground under the Mii's lowest bone (its feet, or its back after a fall),
 * upright: dust. Turned with the Mii and sized by its height. Move a
 * playing effect with it each frame (mii_fx_move). With pose.reuse, on the
 * bones as the model's last draw posed them (mii_body_pose). 0 or
 * MII_E_ARG.
 *
 * mii_fx_play's `at` is in the world: for a Mii drawn with a `place`, use
 * mii_fx_place_in, or the effects play at the world's origin. */
int mii_fx_place(const mii_model *model, const mii_pose *pose, int head, float at[3][4]);
/* mii_fx_place for a Mii drawn with mii_draw's `place` (NULL: none, as
 * mii_fx_place): at = place times the Mii's own. */
int mii_fx_place_in(const mii_model *model, const mii_pose *pose, int head, const float place[3][4],
					float at[3][4]);
#ifndef MII_NO_OGC
/* Each bone in the body's space as a matrix (rotation and position, the
 * scale not applied): mii_body_pose, each bone its parent's matrix times
 * its own. What mii_draw poses with. */
void mii_body_world(const mii_model *model, const mii_pose *pose, Mtx world[]);
#endif

/* The bounds of a standing Mii (feet at 0), for framing a camera. */
void mii_model_bounds(const mii_model *model, int head_only, float *top, float *half_width);

/* ---- The camera ------------------------------------------------------------- */

/* A camera for drawing the Mii straight into your frame: the projection and
 * view that frame the whole Mii (or the head, for head_only) in a viewport
 * whose width over height on the TV is `aspect`, with `margin` around it.
 * `aspect` is the shape on the TV, not in pixels: the Wii spreads the whole
 * framebuffer over a 4:3 or a 16:9 screen, as CONF_GetAspectRatio() says.
 * For a viewport of w x h pixels in an fbWidth x efbHeight framebuffer,
 *     aspect = screen * w * efbHeight / (h * fbWidth),
 * with screen 16/9.0 on a 16:9 Wii and 4/3.0 on a 4:3 one (the whole
 * screen: aspect = screen). Pass w / h and a 16:9 Wii draws the Mii a third
 * too wide. Its near and far planes fit the Mii, so all of the viewport's depth range
 * goes to it. Give it a wide range: the face's layers (mask, nose line,
 * glasses) sit just in front of the faceline, and with a sliver of the Z
 * buffer they break up on a real Wii (Dolphin hides it; HBC 1.11.1). Set
 * your viewport to that area, load `proj` with GX_PERSPECTIVE, then
 * mii_draw(model, pose, view, NULL). This is how to draw a Mii each frame:
 * no copies, no pixel-format change. `fovy`: the field of view, in degrees,
 * top to bottom; the camera stands as far back as that needs. MII_VIEW_FOVY
 * is the SDK's (and mii_capture's), MII_ICON_FOVY RFL's icon camera
 * (mii_icon's, 2 atan2(43.2, 500)): nearly twice as far back, so the Mii
 * looks flatter, less like it is seen from close up. */
#define MII_VIEW_FOVY 20.0f
#define MII_ICON_FOVY 9.8761843f
int mii_view(const mii_model *model, const mii_pose *pose, float aspect, float margin, float fovy, Mtx44 proj,
			 Mtx view);

/* How many pixels tall the Mii stands on screen, drawn with this camera
 * (`view`), placing (`place`, or NULL) and perspective projection, in a
 * viewport `viewport_h` pixels tall: what mii_body_lod_for and
 * mii_model_set_mask_size go by. Measured at the Mii's middle; a Mii at or
 * behind the camera is as near as can be. */
float mii_pixels_tall(const mii_model *model, Mtx view, Mtx place, Mtx44 proj, float viewport_h);

/* The face texture's side for a Mii this many pixels tall on screen
 * (mii_pixels_tall): the smallest of 32, 64, 128 and 256 with a texel for
 * each pixel the texture spans there, at most 256. Larger draws no sharper
 * (the GPU samples the face's levels by its size on screen) and takes four
 * times the memory. For a Mii drawn smoothed (mii_smooth) pass its size as
 * shown, not as drawn twice the size: the box filter averages what is
 * finer. Build with it (mii_model_opts.mask_size) or pass it to
 * mii_model_set_mask_size. */
int mii_mask_size_for(const mii_model *model, float pixels_tall);
/* The face texture's height on screen, in pixels, for a Mii this many pixels
 * tall: the whole texture as its face layer (MII_PART_MASK) maps it, the
 * features in its middle. A third (a tall Mii) to three fifths (a short
 * one) of the Mii's height. */
float mii_face_pixels(const mii_model *model, float pixels_tall);

#ifndef MII_NO_OGC

/* ---- Drawing ----------------------------------------------------------------- */

/* Draws the Mii with your projection already loaded and `view` the camera
 * (the Mii stands at the world's origin; move it with `place`, or NULL).
 * Lit by pose.light (NULL: MII_LIGHT_ICON).
 *
 * It changes, so set yours again after: the vertex descriptor, the
 * position, normal and texture coordinate arrays, and the formats of
 * GX_VTXFMT0 (indexed s16 positions, s16 normals with 14 fraction bits,
 * s16 coordinates) and, with a Wii body, GX_VTXFMT1 (its own); GX_LIGHT0;
 * one colour channel (COLOR0 lit by GX_LIGHT0, ALPHA0 unlit) and its
 * ambient and material (white) colours; one texture coordinate generation
 * (TEXCOORD0 from TEX0, identity); konstant colour 0; with a Wii body, TEV
 * colour register 0 (GX_TEVREG0: the clothes' colour with its env texture,
 * the shadow's after; not set back); the TEV: it draws
 * with two stages (stage 0 a part's colour from konstant 0 and its texture,
 * stage 1 that times the light) and leaves one, as GX_Init does: stage 0
 * GX_MODULATE with order (TEXCOORD0, TEXMAP0, COLOR0A0) and swap tables 0,
 * its konstant selects K0 and 1, stage 1 as it drew (order (none, none,
 * COLOR0A0), CPREV times RASC), swap table 1 back to R R R A; each register
 * sent through libogc after the head's display lists and after the Wii
 * body's shadow, so libogc's copy is the GPU's; GX_TEXMAP0; the
 * position and normal matrices of GX_PNMTX0 and, for a coarser head
 * (pose.lod), GX_PNMTX1 and GX_PNMTX2, and the current matrix (GX_PNMTX0);
 * with a Wii body, the GX_POSMTXARRAY, GX_NRMMTXARRAY and GX_TEXMTXARRAY
 * arrays; Z (on, LEQUAL, update) and its compare after texturing
 * (GX_SetZCompLoc false);
 * blending (source alpha) and the alpha compare (alpha > 0); culling.
 * It assumes GX_Init's TEV swap tables, no indirect stages and no fog.
 *
 * It writes the model's skinning arrays: draw one model from one thread at
 * a time. */
void mii_draw(const mii_model *model, const mii_pose *pose, Mtx view, Mtx place);

/* The GPU's time for what you send between mii_gpu_begin() and
 * mii_gpu_end() (a mii_draw, say), with no wait: each sends a draw-sync
 * token (GX_SetDrawSync), and the pixel engine's token interrupt stamps it
 * with the time base as the GPU finishes all before it. mii_gpu_ticks():
 * the time base ticks between the last pair the GPU finished (a frame or so
 * behind), 0 before the first. A pair whose interrupts came as one (under a
 * few microseconds apart) is dropped. If the GPU runs out of commands
 * between the two, waiting for the CPU to send more counts too: compare it
 * with the CPU's time for the same calls.
 *
 * Beside your own draw-sync tokens: mii_gpu_begin puts its callback in
 * front of yours (GX_SetDrawSyncCallback hands yours back), keeps its two
 * tokens (0x4D49 and 0x4D4A: use others) and passes every other token on.
 * It does so at each call, so a callback you set later is chained at the
 * next mii_gpu_begin; until then yours gets sdk/mii's two tokens (ignore
 * them). Taking yours out again: GX_SetDrawSyncCallback(NULL), then
 * mii_gpu_begin chains to none. A token of yours that the pixel engine
 * reports in one interrupt with one of sdk/mii's (under a few microseconds
 * apart) is lost, as two of yours would be. */
void mii_gpu_begin(void);
void mii_gpu_end(void);
uint32_t mii_gpu_ticks(void);

#ifdef MII_PROFILE
/* Built with -DMII_PROFILE: where mii_draw's CPU time goes, in time base
 * ticks, summed over draws (zero it to start). */
typedef struct {
	uint64_t setup, pose, palette, body, head;
	uint32_t draws;
} mii_profile_ticks;
extern mii_profile_ticks mii_profile;
#endif

/* Draws the Mii into the EFB's top-left w x h pixels and copies that, with
 * alpha (clear where there is no Mii; opaque where its opaque parts are; a
 * translucent layer's own alpha where it is over the background, as a
 * glasses' soft edge or the Wii body's shadow), to `dst` as GX_TF_RGBA8 (w*h*4 bytes,
 * 32-byte aligned; w and h multiples of 4, at most 640 x 528), clearing the
 * area to `clear` afterwards. The camera frames the whole Mii, or the head
 * for head_only, with `margin` (0.05 is a little room) around it;
 * `stretch_x` widens it for a widescreen sprite (1: none).
 *
 * Call it between frames: after your last copy to the screen, before you
 * draw the next frame. It changes the EFB pixel format (RGBA6 while it
 * draws, then RGB8_Z24), the dither (off while it draws, then on, as
 * GX_Init has it, whatever yours was), the viewport, scissor, projection,
 * copy filter and everything mii_draw changes: set yours again after (or
 * at frame start).
 * For icons and stills; to show a Mii every frame, draw it in place with
 * mii_view and mii_draw: no copies, no pixel-format change. */
int mii_capture(const mii_model *model, const mii_pose *pose, int w, int h, float margin,
				float stretch_x, GXColor clear, void *dst);

/* Smooth edges for a Mii drawn each frame (opt-in). Drawn in place, a Mii's
 * outline and hair are jagged: the EFB has one sample a pixel, and its
 * anti-aliased format is for the whole screen only. mii_smooth_capture,
 * between frames, draws the Mii at twice the size in the EFB's corner and
 * box-filters it down into a texture, as mii_capture does; in the frame,
 * mii_smooth_draw draws that texture where the Mii goes: each edge pixel
 * the mean of four samples.
 *
 *   mii_smooth sm;
 *   mii_smooth_init(&sm, w, h);              // the Mii's area in EFB pixels
 *   // each frame, after your last screen copy, before the next frame:
 *   mii_view(&model, &pose, aspect, margin, MII_VIEW_FOVY, proj, view);
 *   mii_smooth_capture(&sm, &model, &pose, proj, view);
 *   // ... set your GX state again; in the frame, where the Mii goes:
 *   GX_SetViewport(x, y, sm.w, sm.h, z, z);   // the depth it sits at
 *   mii_smooth_draw(&sm);
 *   mii_fx_draw(&fxs, view);                 // effects in place, over it
 *
 * Costs, beside a draw in place: the Mii's pixels four times over, a copy
 * that clears the corner first (none with efb_clear) and the copy down, two
 * pixel-format changes, and the texture's pixels again in the frame
 * (sdk/mii's README has the Wii's figures). The texture holds colour times
 * alpha (drawn over clear black), so mii_smooth_draw blends ONE,
 * INVSRCALPHA: no dark fringe. Effects drawn in place sit over the Mii, not
 * behind any part of it. */
typedef struct {
	int w, h;           /* the area, in EFB pixels: multiples of 4, at most 320 x 264 */
	/* 1: your last screen copy cleared the EFB to black (RGB8, alpha 0
	 * when read as RGBA6) and far Z, and nothing drew in the corner since:
	 * the clearing copy is skipped. */
	int efb_clear;
	void *tex;          /* w x h RGBA8, 32-byte aligned: colour times alpha */
	GXTexObj obj;
} mii_smooth;

/* The area's width and height in EFB pixels, each rounded up to a multiple of
 * 4 (sm->w, sm->h after); MII_E_ARG past 320 x 264 (twice that must fit the
 * EFB), MII_E_MEM. */
int mii_smooth_init(mii_smooth *sm, int w, int h);
void mii_smooth_free(mii_smooth *sm);
/* Between frames (as mii_capture): the Mii drawn at twice sm->w x sm->h with
 * your projection and camera, as mii_draw would draw it in a sm->w x sm->h
 * viewport (mii_view's for that aspect, say), then box-filtered into
 * sm->tex. It changes what mii_capture changes. */
int mii_smooth_capture(mii_smooth *sm, const mii_model *model, const mii_pose *pose, Mtx44 proj, Mtx view);
/* In the frame: sm->tex over your viewport (set it to sm->w x sm->h pixels
 * where the Mii goes, near and far at the depth it sits at), Z tested and
 * written where it is not clear. It changes the projection (orthographic),
 * GX_PNMTX0 and the current matrix, the vertex descriptor and GX_VTXFMT0
 * (F32 positions and coordinates), the colour channels (none), one texture
 * coordinate from TEX0, GX_TEXMAP0, the TEV (one stage, the texture), the
 * blend (ONE, INVSRCALPHA), the alpha compare (alpha > 0), Z (on, LEQUAL,
 * update, compared after texturing) and culling (none). */
void mii_smooth_draw(const mii_smooth *sm);

/* A head icon, as the Wii Menu's: size x size, the head framed as RFL frames
 * it and lit by its light (MII_LIGHT_ICON), on `background` (alpha 0 for
 * none). Same rules as mii_capture; the
 * corner is cleared to opaque black after. */
int mii_icon(const mii_model *model, int expression, int size, GXColor background, void *dst);
/* The same with effects (miifx.c) drawn over the head, as they are now in
 * fx (NULL: none): play them placed by mii_fx_place on a head_only pose,
 * scaled down (by about half) to stay inside the icon. They are drawn with
 * mii_fx_draw_alpha: a sparkle's soft edge keeps its alpha in the icon. */
int mii_icon_fx(const mii_model *model, int expression, const mii_fx_state *fx, int size, GXColor background,
				void *dst);

#endif /* MII_NO_OGC */

/* ---- Effects (miifx.c) ----------------------------------------------------- */

/* The Mii Channel's particle effects: effect_nigaoe.breff (the emitters) and
 * effect_nigaoe.breft (their textures), in its Character.szs. Nintendo's,
 * like the bodies: the user copies their own to sd:/wiimenu/mii, never ship them.
 * 14 emitters: Nc_sneeze01 (the splash of a sneeze), Nc_talk01 (speech
 * balloons; it starts nc_talk01_b three times), Nc_bodyslip01,
 * Nc_run_smoke01, Nc_slapsmoke01 and 02 (dust), Nc_zzz01 (a Z rising every
 * 53 frames, until stopped), Nc_favor_pants01, 02 and their fm (female)
 * twins, Nc_favor_on01 (the sparkles of a favourite), Nc_change_parts01 (a
 * ring of sparkles as a face part changes).
 *
 * NW4R's EffectSystem files, version 5. What is played is what these files
 * use: point, disc and cylinder emitters (others emit from their centre),
 * even spreads, rate, start, interval and length, particle life, speed
 * outward, along the Y axis, at random, along the normal and along a set
 * direction (with their cones), the curves for colour, alpha, size, scale,
 * rotation and the texture (a flip-book), child emitters, and the fields
 * speed (drag), gravity, spin and vortex (vortex roughly). Particles are
 * camera-facing billboards. Not played: alpha flicker, lighting, the second
 * texture layer and indirect textures, alpha-compare curves, the "particle"
 * kind of child, baked curves, LOD, momentum random, EMITTER_TIMING curves,
 * pre-roll, draw order (oldest first always), stripes and other particle
 * types (all drawn as billboards).
 *
 * The emitter's own scale, rotation and translation place it in the space
 * of the matrix the app gives (mii_fx_play): the Mii Channel's program
 * picks one per effect, and the files do not say which. The head bone
 * suits Nc_talk01; the body's root (the feet on Y = 0) suits the dust.
 * Particles live in the world: moving the matrix (mii_fx_move) moves where
 * new ones start, not the ones already out. Fields with coord 0 (gravity,
 * vortex) push along the world's axes as given. */
#define MII_FX_BREFF_PATH MII_ART_DIR "/effect_nigaoe.breff"
#define MII_FX_BREFT_PATH MII_ART_DIR "/effect_nigaoe.breft"
#define MII_FX_EMITTERS 256    /* emitters a file may hold */
#define MII_FX_TEXTURES 32     /* textures a file may hold */
#define MII_FX_TRACKS 16       /* curves per emitter, particle and emitter each */
#define MII_FX_NAMES 8         /* names a texture or child curve may use */
#define MII_FX_INSTANCES 16    /* emitters playing at once */
#define MII_FX_PARTICLES 128   /* particles at once */

/* A curve's key, as read: values unpacked by component (colours 0 to 255). */
typedef struct {
	uint16_t frame;
	uint8_t interp;        /* 0 linear, 1 smooth, 2 step */
	uint8_t random;        /* 1: the value is drawn from range entry `ref` */
	uint8_t child;         /* a child key: 1 an emitter (0, a particle, is not played) */
	uint16_t ref;          /* a texture or child key: the curve's name index; random: the range entry */
	float v[6];
} mii_fx_key;

/* A range entry: each component lo + span * a random 0..1, negated half the
 * time with sign. */
typedef struct {
	float lo[6], span[6];
	uint8_t sign;
} mii_fx_range;

/* One curve ("track"): what it drives (kind), over how many frames. */
typedef struct {
	uint8_t kind;          /* NW4R's kind number; 0xFF for one not played */
	uint8_t type;          /* 0 u8, 3 f32, 4 texture, 5 child, 6 rotation */
	uint8_t mask;          /* the components it sets */
	uint8_t flags;         /* 0x20 loops for ever, 0x40 ping-pong, 0x80 stretched over the life */
	uint8_t loop;          /* times round */
	uint8_t coord, target; /* fields: 1 the emitter's axes (else the world's); 1 moves the position (else the speed) */
	uint16_t frames;
	uint16_t nkeys, nranges;
	uint32_t key, range;   /* the first of each in mii_fx's arrays */
	float dir[3];          /* gravity's direction */
	int16_t ref[MII_FX_NAMES];   /* the names as textures (texture curve) or emitters (child), -1 if missing */
} mii_fx_curve;

/* One emitter, as read. */
typedef struct {
	char name[32];
	uint32_t common, emit_flag;   /* NW4R's flags; emit_flag's low byte is the form (0 disc, 7 cylinder, 9 point) */
	uint16_t emit_life;    /* frames it emits (with common & 4 or 65535: for ever) */
	uint16_t ptcl_life, start, interval, div;
	int8_t life_rnd, emit_rnd, vel_rnd, size_rnd;   /* percentages */
	float emit;            /* particles per emission */
	float param[6];        /* the form's: radius, inner %, start and end angle, then per form */
	float v_radial, v_yaxis, v_random, v_normal, v_normal_cone, v_spec, v_spec_cone, spec_dir[3];
	float scale[3], rot[3], trans[3];   /* its place (radians) */
	uint32_t seed;         /* 0: random */
	uint8_t bb;            /* billboard: 0 normal, 2 turned along the motion (1, 3: as 0) */
	uint16_t draw;         /* 1 Z test, 2 Z update, 4 Z before the texture, 0x400 hidden */
	uint8_t cmp[3];        /* alpha compare: GXCompare, GXCompare, GXAlphaOp */
	uint8_t ref[2];        /* and its references */
	uint8_t blend[4];      /* GXBlendMode, source and destination GXBlendFactor, GXLogicOp */
	uint8_t zfunc;
	uint8_t color[2][4];   /* primary and secondary, rgba */
	float size[2], pscale[2], prot[3];   /* a particle's size, scale and rotation at birth */
	uint16_t wrap;         /* S in bits 0-1, T in 2-3: 0 clamp, 1 repeat, 2 mirror */
	int tex;               /* its texture, or -1 */
	int ntracks, ninit;    /* particle curves, the first ninit applied at birth only */
	int nemit_tracks;      /* emitter curves (translation, emission, ...) after them */
	uint32_t track;        /* the first, in mii_fx's curves */
} mii_fx_emitter;

/* A texture as the GPU reads it (format GX_TF_*: I4 to RGBA8, CMPR; level 0). */
typedef struct {
	char name[24];
	uint16_t w, h;
	uint8_t fmt;
	uint32_t size;
	void *gx;              /* 32-byte aligned, out of the cache (on a PC, a copy); NULL: a format not drawn */
} mii_fx_tex;

/* The loaded files. Read-only once loaded; any number of mii_fx_states can
 * play from one. */
typedef struct {
	int nemitters;
	mii_fx_emitter *emitter;
	int ntex;
	mii_fx_tex tex[MII_FX_TEXTURES];
	int ncurves, nkeys, nranges;
	mii_fx_curve *curve;
	mii_fx_key *key;
	mii_fx_range *range;
} mii_fx;

/* Checks and reads the two files in memory (breft may be NULL: nothing
 * drawn). Everything is copied: free yours after. 0 or MII_E_FORMAT (any
 * count or offset out of place), MII_E_MEM, MII_E_ARG. */
int mii_fx_attach(mii_fx *fx, const void *breff, size_t breff_size, const void *breft, size_t breft_size);
/* Reads them (NULL: MII_FX_BREFF_PATH, MII_FX_BREFT_PATH). MII_E_NO_FILE
 * without them. */
int mii_fx_load(mii_fx *fx, const char *breff_path, const char *breft_path);
void mii_fx_free(mii_fx *fx);
/* The emitter named so ("Nc_sneeze01"), or -1. */
int mii_fx_find(const mii_fx *fx, const char *name);

/* Emitters playing and their particles: fixed pools (no allocation once
 * started); when one is full the oldest goes. About 25 KB. */
typedef struct {
	int16_t emitter;       /* -1: free */
	uint16_t gen;
	uint32_t tick, serial, stepped, rng;
	float at[3][4];
	float accum;           /* particles owed */
	int emitted;
} mii_fx_inst;

typedef struct {
	int16_t emitter;       /* -1: free */
	int16_t tex;
	uint16_t age, life;    /* frames */
	uint32_t serial, seed;
	float pos[3], vel[3];  /* in the world, units a frame */
	float m[3][4];         /* the emitter's place at its birth */
	float at[3][3];        /* the app's matrix then, without its translation (for children) */
	float size[2], scale[2], rot[3];
	float color[2][4];     /* primary and secondary rgba, 0 to 255 */
} mii_fx_ptcl;

struct mii_fx_state {
	const mii_fx *fx;
	uint32_t seed, serial, frame;
	uint16_t gen;
	float frac;            /* part of a frame owed */
	/* Emitters started in the place of one still playing, since
	 * mii_fx_init: every one of MII_FX_INSTANCES busy, the oldest went
	 * (its handle no longer plays). By mii_fx_play, and by the children a
	 * particle starts in mii_fx_step. Read it, never written by the app. */
	uint32_t replaced;
	mii_fx_inst inst[MII_FX_INSTANCES];
	mii_fx_ptcl ptcl[MII_FX_PARTICLES];
};

/* Empties s, to play from fx. The same seed plays the same: the random
 * numbers are the library's own. */
void mii_fx_init(mii_fx_state *s, const mii_fx *fx, uint32_t seed);
/* Starts an emitter, placed by `at` (a 3 x 4 matrix to the world, NULL:
 * none; its scale scales the particles too; mii_fx_place_in for a Mii's).
 * It starts emitting at the next mii_fx_step. With every emitter busy it
 * takes the oldest one's place (s->replaced counts them). A handle (> 0),
 * or MII_E_ARG. */
int mii_fx_play(mii_fx_state *s, int emitter, const float at[3][4]);
/* Moves a playing emitter (the head it follows has moved). */
void mii_fx_move(mii_fx_state *s, int handle, const float at[3][4]);
/* Stops it emitting (Nc_zzz01 never stops on its own); its particles live
 * on. */
void mii_fx_stop(mii_fx_state *s, int handle);
/* 1 while it still emits. */
int mii_fx_playing(const mii_fx_state *s, int handle);
/* Moves time on: frames at 60 a second (1.2 a frame at 50 Hz), at most 8
 * at once. The children particles start take the oldest emitters' places
 * as mii_fx_play does (s->replaced). */
void mii_fx_step(mii_fx_state *s, float frames);

/* A live particle, as drawn. */
typedef struct {
	float pos[3];          /* its centre, in the world */
	float size[2];         /* width and height, in the world */
	float rot;             /* about the line of sight, radians */
	uint8_t color[4];      /* primary rgba: the texture's white */
	uint8_t color2[3];     /* secondary rgb: the texture's black */
	int tex;               /* in fx->tex, or -1 */
	int emitter, age, life;
	int hidden;            /* never drawn (Nc_talk01, which only carries the balloons) */
} mii_fx_particle;

/* The live particles, oldest first, up to max into out (NULL for none);
 * returns how many live. */
int mii_fx_particles(const mii_fx_state *s, mii_fx_particle *out, int max);

#ifndef MII_NO_OGC
/* Draws the effects' particles with your projection loaded and `view` the
 * camera: each a square facing the camera, turned by its rotation, its
 * colour lerp(secondary, primary, the texture's intensity), its alpha the
 * primary's times the texture's, blended or alpha-tested as its emitter
 * says (the dust: opaque, cut out where alpha is under 8 or 10). Draw it
 * after the scene's opaque parts.
 *
 * It changes, so set yours again after: the vertex descriptor (direct F32
 * positions and texture coordinates) and GX_VTXFMT2's format; GX_PNMTX0
 * (identity: the corners are worked out in view space) and the current
 * matrix; no colour channels (GX_SetNumChans(0)); one texture coordinate
 * generation (TEXCOORD0 from TEX0, identity); one TEV stage, its order,
 * operation and konstant selection (K1), GX_TEVREG0 and GX_KCOLOR1;
 * GX_TEXMAP0; blending and the alpha compare as the last emitter's file
 * says; culling (none). Z goes as each emitter's file says and is left on
 * (LEQUAL, update, compared after texturing, GX_SetZCompLoc false, as
 * mii_draw leaves it): a copy clears Z only while
 * Z writes are on, so an emitter's mode left to the frame's copy would
 * keep that frame's Z, the next frame drawing nothing where it stood. It
 * assumes the default TEV swap tables, no indirect stages and no fog. */
void mii_fx_draw(const mii_fx_state *s, Mtx view);
/* The same into a pass you copy out with alpha (an RGBA6 EFB, as
 * mii_icon_fx): a blended particle keeps its own alpha (its alpha drawn
 * alone first, colour writes off, ONE, INVSRCALPHA: a + (1 - a) dst; then
 * its colour, alpha writes off), so its fading edge is not opaque over a
 * clear background; an unblended one (the dust) writes alpha 255 where it
 * is drawn (GX_SetDstAlpha); a subtracting one leaves the alpha. It changes
 * what mii_fx_draw changes and leaves colour and alpha writes on and the
 * destination alpha off. */
void mii_fx_draw_alpha(const mii_fx_state *s, Mtx view);
#endif /* MII_NO_OGC */

#ifdef __cplusplus
}
#endif

#endif

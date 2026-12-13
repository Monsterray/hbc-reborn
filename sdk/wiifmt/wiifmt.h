/*
 * wiifmt.h - read the Wii's own file formats, in place. Public domain.
 *
 *   wf_unpack()        LZ77 (0x10, 0x11, "LZ77"), Yaz0, Huffman 0x28, ASH0
 *   wf_u8_*()          U8 archives (.arc, .app, the Wii Menu's .ash after
 *                      unpacking)
 *   wf_tpl_*()         TPL textures; wf_tex_* for any GX texture
 *   wf_font_*()        NW4R fonts, BRFNT and BRFNA (the system font)
 *   wf_lyt_*()         NW4R layouts (BRLYT): panes, materials, textures
 *   wf_anim_*()        NW4R layout animations (BRLAN): entries, curves, values
 *   wf_brres_*()       BRRES: its TEX0 textures and MDL0 models' arrays,
 *                      shapes and materials
 *
 * Everything reads from a buffer you loaded and points into it: no copies,
 * no allocation (but wf_unpack's ASH0, which needs 18,432 bytes of tables
 * and takes them from malloc). Texture and display-list data are already in the
 * layout GX wants: give the pointers to GX_InitTexObj or GX_CallDispList
 * (after DCFlushRange, from 32-byte-aligned memory). wf_tex_rgba() decodes a
 * texture for software drawing and for the PC.
 *
 * Every offset is checked against the buffer: a damaged or hostile file
 * gives an error, never a read outside it. Results are >= 0 on success or a
 * negative WF_E_* code. Pure C99; no libogc, so it builds and is tested on
 * a PC (tests/host/test_wiifmt.py).
 *
 * Lifetime: the handles (wf_u8, wf_lyt, wf_font, ...) and every pointer and
 * name they give point into the buffer you passed: keep it, unchanged, while
 * you use them. Threads: no global state, so any thread may call anything,
 * as long as two threads do not write the same handle or output buffer.
 *
 * The files belong to Nintendo; read the user's own copies (HBC's "Save Wii
 * Menu art" puts them in sd:/wiimenu). README.md has examples; each .c file
 * opens with the layout of its format.
 */

#ifndef WIIFMT_H
#define WIIFMT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIIFMT_VERSION "0.2.1"

enum {
	WF_OK = 0,
	WF_E_FORMAT = -1,    /* not this format, or a field out of range */
	WF_E_SHORT = -2,     /* the data ends before the format says it does */
	WF_E_SPACE = -3,     /* the output buffer is too small */
	WF_E_NOTFOUND = -4,  /* no entry with that name or index */
	WF_E_MEMORY = -5     /* malloc failed (ASH0 only) */
};

/* ---- Compression -------------------------------------------------------- */

typedef enum {
	WF_RAW = 0,          /* none of the below */
	WF_LZ10,             /* Nintendo LZ77, type 0x10 (with or without "LZ77") */
	WF_LZ11,             /* LZ77 type 0x11 */
	WF_YAZ0,             /* "Yaz0" */
	WF_HUF8,             /* Huffman type 0x28 (8-bit symbols) */
	WF_ASH0              /* "ASH0" (the Wii Menu's .ash files) */
} wf_packing;

/* What d is packed with, and its unpacked size (0 for WF_RAW). The raw
 * LZ/Huffman headers have no magic, so WF_LZ10/11 and WF_HUF8 are a guess
 * from the type byte and a plausible size; say what you expect instead when
 * you know it (wf_unpack_as). */
wf_packing wf_packed(const void *d, size_t n, uint32_t *size);

/* Unpack d into out (at least the size wf_packed gave): the bytes written,
 * or WF_E_*. wf_unpack works out the packing, wf_unpack_as is told it. A
 * WF_RAW file is copied (WF_E_SPACE if out is smaller than n). WF_E_MEMORY
 * only for ASH0, which mallocs 18,432 bytes of tables and frees them. */
long wf_unpack(const void *d, size_t n, void *out, size_t out_size);
long wf_unpack_as(wf_packing how, const void *d, size_t n, void *out, size_t out_size);

/* ---- U8 archives -------------------------------------------------------- */

typedef struct {
	const uint8_t *d;
	size_t size;
	uint32_t nodes;      /* offset of the node table */
	uint32_t count;      /* nodes, the root included */
	uint32_t names;      /* offset of the name table */
} wf_u8;

typedef struct {
	char path[256];      /* "dir/sub/file", no leading "./" or "/" */
	int is_dir;
	const uint8_t *data; /* a file's bytes (NULL for a folder) */
	uint32_t size;
	uint32_t node;       /* this entry's node number */
} wf_u8_entry;

/* Checks the header and the root node: WF_OK, WF_E_FORMAT (not U8) or
 * WF_E_SHORT (the node table runs past n). */
int wf_u8_open(wf_u8 *a, const void *d, size_t n);

/* The file at path ("arc/blyt/x.brlyt"; a leading "./" or "/" is ignored,
 * and so is case): its bytes in *data and *size. WF_E_NOTFOUND, or
 * WF_E_SHORT for a damaged node table or file. */
int wf_u8_find(const wf_u8 *a, const char *path, const uint8_t **data, uint32_t *size);

/* Every entry in order: start with *node = 1 and call until it returns
 * WF_E_NOTFOUND. Folders come before their contents. Any other error is
 * about that one entry, and *node has moved past it, so the loop can go on
 * or stop: WF_E_SPACE, the path is over 255 characters or 31 folders deep
 * (wf_u8_find skips those); WF_E_SHORT, its name or data is damaged. */
int wf_u8_next(const wf_u8 *a, uint32_t *node, wf_u8_entry *e);

/* ---- Textures ----------------------------------------------------------- */

enum {
	WF_I4 = 0, WF_I8 = 1, WF_IA4 = 2, WF_IA8 = 3, WF_RGB565 = 4, WF_RGB5A3 = 5,
	WF_RGBA8 = 6, WF_C4 = 8, WF_C8 = 9, WF_C14X2 = 10, WF_CMPR = 14
};

typedef struct {
	uint16_t w, h;
	uint32_t fmt;              /* WF_I4 ... WF_CMPR (GX_TF_* values) */
	const uint8_t *data;       /* GX layout, as GX_InitTexObj takes it */
	uint32_t size;             /* bytes of the first level */
	uint32_t levels;           /* mipmap levels, 1 for none */
	uint32_t wrap_s, wrap_t;   /* GX_CLAMP 0, GX_REPEAT 1, GX_MIRROR 2 */
	uint32_t min, mag;         /* GX_NEAR 0, GX_LINEAR 1, ... */
	const uint8_t *palette;    /* C4/C8/C14X2: the palette (TPL only), else NULL */
	uint32_t palette_fmt;      /* GX_TL_IA8 0, GX_TL_RGB565 1, GX_TL_RGB5A3 2 */
	uint32_t palette_count;
} wf_tex;

/* Bytes of one level of a w x h texture in fmt (blocks rounded up); 0 for an
 * unknown format or a side outside GX's 1-1024. */
uint32_t wf_tex_size(uint32_t w, uint32_t h, uint32_t fmt);

/* RGBA8888 (r, g, b, a bytes, rows top down) of level 0, into out (w*h*4
 * bytes). I4 and I8 give the intensity in all four, so they work both as
 * a picture and as a mask, the way NW4R layouts use them. WF_E_FORMAT for
 * an unknown format, a side outside 1-1024 or a C4/C8/C14X2 texture with no
 * palette; WF_E_SPACE if out is too small; WF_E_SHORT if t->size is less
 * than wf_tex_size. */
int wf_tex_rgba(const wf_tex *t, uint8_t *out, size_t out_size);

/* The images in a TPL file, or WF_E_FORMAT (not a TPL) or WF_E_SHORT. */
int wf_tpl_count(const void *d, size_t n);
/* Image index (from 0) of a TPL: its texture, and its palette for C4, C8
 * and C14X2. WF_E_NOTFOUND past the last image; WF_E_FORMAT for a texture
 * format or size GX does not have; WF_E_SHORT. */
int wf_tpl_get(const void *d, size_t n, int index, wf_tex *t);

/* ---- Fonts (BRFNT, BRFNA) ----------------------------------------------- */

typedef struct {
	const uint8_t *d;
	size_t size;
	int packed;                /* BRFNA: sheets Huffman-packed (wf_font_sheet) */
	uint8_t type, encoding;    /* encoding 1 = UTF-16 */
	uint8_t line_feed, height, width, ascent;
	uint16_t default_glyph;
	int8_t default_left;
	uint8_t default_glyph_w, default_advance;
	/* sheets */
	uint16_t cell_w, cell_h, sheet_w, sheet_h, sheet_fmt;
	uint16_t sheets, cols, rows;
	uint8_t baseline;
	uint32_t sheet_size;       /* bytes of one unpacked sheet */
	uint32_t tglp;             /* offset of the sheet header */
	uint32_t cwdh, cmap;       /* first width block and first map block */
} wf_font;

typedef struct {
	int8_t left;               /* pixels from the pen to the glyph's left edge */
	uint8_t glyph_w;           /* the glyph's inked width */
	uint8_t advance;           /* how far the pen moves */
} wf_glyph_width;

/* Reads the metrics (FINF) and the sheet layout (TGLP) of a BRFNT or BRFNA.
 * WF_E_FORMAT: not a font, no FINF, or a sheet whose sheet_size is less
 * than GX's size for it; WF_E_SHORT: a section runs past n. */
int wf_font_open(wf_font *f, const void *d, size_t n);

/* The glyph index for a character (Unicode for encoding 1), or the font's
 * default glyph when it has none (and *found = 0 if found is given). */
int wf_font_glyph(const wf_font *f, uint32_t code, int *found);

/* A glyph's widths. WF_E_NOTFOUND when no width block holds the glyph: *w
 * then has the font's default widths (FINF's). WF_E_SHORT for a damaged
 * block. */
int wf_font_width(const wf_font *f, int glyph, wf_glyph_width *w);

/* Where a glyph is: its sheet and its cell's top-left texel (cell_w x cell_h
 * from there). The cells sit in (cell_w + 1) x (cell_h + 1) blocks, each
 * with a one-texel gap at its top and left, so this is the block's origin
 * plus one in x and y, as NW4R's ResFontBase::GetGlyphFromIndex.
 * WF_E_NOTFOUND for a glyph past the last sheet. */
int wf_font_cell(const wf_font *f, int glyph, int *sheet, int *x, int *y);

/* Sheet i, ready for GX (fmt sheet_fmt, sheet_w x sheet_h): for a BRFNT a
 * pointer into the file (out is not used and may be NULL); for a BRFNA
 * unpacked into out (sheet_size bytes; WF_E_SPACE if smaller). Returns the
 * sheet's bytes, WF_E_NOTFOUND for no sheet i, or WF_E_SHORT. */
long wf_font_sheet(const wf_font *f, int i, const uint8_t **sheet, uint8_t *out, size_t out_size);

/* ---- Layouts (BRLYT) ---------------------------------------------------- */

enum { WF_PANE = 0, WF_PIC = 1, WF_TXT = 2, WF_WND = 3, WF_BND = 4 };

typedef struct {
	const uint8_t *d;
	size_t size;
	uint16_t version;
	float width, height;       /* the screen the layout was made for (608x456) */
	uint32_t txl1, fnl1, mat1; /* section offsets, 0 if absent */
	uint16_t textures, fonts, materials;
	uint32_t first_pane;       /* offset of the first pan1 */
} wf_lyt;

typedef struct {
	int kind;                  /* WF_PANE ... WF_BND */
	char name[17];
	int depth;                 /* 0 for the root pane */
	int parent;                /* index of the parent pane, -1 for the root */
	uint8_t flags;             /* bit 0 visible */
	uint8_t origin;            /* 0-8: (left, centre, right) x (top, centre, bottom) */
	uint8_t alpha;
	float trans[3], rot[3], scale[2], size[2];
	const uint8_t *section;    /* the pane's own section, for the fields below */
	uint32_t section_size;
	/* pic1 and wnd1's content: */
	uint32_t vtx_color[4];     /* RGBA, top-left, top-right, bottom-left, bottom-right */
	int material;              /* -1 for a plain pane */
	int uv_sets;
	float uv[8];               /* the first set: (s, t) of the four corners */
	/* txt1: */
	int font;
	uint16_t text_len;         /* in bytes */
	const uint8_t *text;       /* UTF-16BE, as stored */
	uint8_t text_origin, text_align;
	uint32_t text_top, text_bottom;   /* RGBA */
	float font_size[2], char_space, line_space;
} wf_pane;

typedef struct {
	char name[21];
	uint32_t color[3];         /* the TEV colours: c0 (black), c1 (white), c2 */
	int textures;              /* texture maps used */
	int tex[8];                /* their indices into the layout's texture names */
	uint8_t wrap_s[8], wrap_t[8];
	int srt_n;                 /* texture SRTs stored: (x, y, rotation in degrees, scale x, scale y) each, */
	float srt[4][5];           /* for the texture maps in order (the Wii Menu turns one arrow into two) */
	const uint8_t *section;    /* the whole material, for what is not read here */
	uint32_t section_size;
} wf_material;

/* Finds the sections: the screen size, the texture and font names, the
 * materials, the first pane. WF_E_FORMAT: not a BRLYT, or no pane;
 * WF_E_SHORT: a section runs past n. */
int wf_lyt_open(wf_lyt *l, const void *d, size_t n);
/* Texture name i ("name.tpl") and font name i ("name.brfnt"), from 0, or
 * NULL for no such name or a damaged list. */
const char *wf_lyt_texture(const wf_lyt *l, int i);
const char *wf_lyt_font(const wf_lyt *l, int i);
/* Material i, from 0 (a pane's `material`). WF_E_NOTFOUND for no material
 * i; WF_E_SHORT or WF_E_FORMAT for a damaged one. */
int wf_lyt_material(const wf_lyt *l, int i, wf_material *m);

/* Every pane in file order (parents before children): start with a cursor
 * whose `at` is 0 and call until it returns WF_E_NOTFOUND (the end) or
 * another error (a damaged file). Panes count from 0 in that order; `parent`
 * names one by that count. Groups (grp1) are skipped. */
typedef struct {
	uint32_t at;
	int index, depth;
	int stack[32];             /* the open parents' indices */
	int last;                  /* the index of the pane before */
} wf_lyt_cursor;

int wf_lyt_next(const wf_lyt *l, wf_lyt_cursor *c, wf_pane *p);
/* The first pane named name (case counts), or WF_E_NOTFOUND, or the error
 * wf_lyt_next met on the way. */
int wf_lyt_find(const wf_lyt *l, const char *name, wf_pane *p);

/* ---- Layout animations (BRLAN) ------------------------------------------ */

enum { WF_KEY_STEP = 1, WF_KEY_HERMITE = 2 };

typedef struct {
	const uint8_t *d;
	size_t size;
	uint16_t frames;           /* the length, in frames (60 per second) */
	uint8_t loop;
	uint16_t textures, entries;
	uint32_t pai1, pai1_size, table;
} wf_anim;

/* One animated pane (or material, when `material` is set). */
typedef struct {
	char name[21];
	int material;
	int tags;
	int curves;                /* over every tag */
	uint32_t at;
} wf_anim_ent;

/* One curve: tag "RLPA" (target 0-2 translate, 3-5 rotate, 6-7 scale, 8-9
 * size), "RLVC" (0-15 vertex colour: four corners of RGBA; 16 alpha),
 * "RLMC" (material colour: 4-7 black, 8-11 white, 12-15 the third; RGBA),
 * "RLTS" (index: texture map; 0-1 translate, 2 rotate, 3-4 scale), "RLTP"
 * (index: texture map; the pattern) or "RLVI" (visibility). Colours are 0-255. */
typedef struct {
	char tag[5];
	int index, target;
	int type;                  /* WF_KEY_STEP or WF_KEY_HERMITE */
	int keys;
	const uint8_t *data;       /* the keys, as stored */
} wf_anim_crv;

/* Reads the pai1 section. WF_E_FORMAT: not a BRLAN, or no pai1;
 * WF_E_SHORT: it runs past n. */
int wf_anim_open(wf_anim *a, const void *d, size_t n);
/* Texture name i, from 0 (what RLTP keys pick), or NULL. */
const char *wf_anim_texture(const wf_anim *a, int i);
/* Entry i, from 0: WF_E_NOTFOUND past the last, WF_E_SHORT if damaged. */
int wf_anim_entry(const wf_anim *a, int i, wf_anim_ent *e);
/* Curve i (0 to e->curves - 1, counted over all its tags) of an entry.
 * WF_E_NOTFOUND past the last; WF_E_FORMAT for an unknown key type;
 * WF_E_SHORT. */
int wf_anim_curve(const wf_anim *a, const wf_anim_ent *e, int i, wf_anim_crv *c);

/* The curve at `frame`: Hermite between keys, the first or last key's value
 * outside them, a step key's value from its frame on. 0 for no keys. */
float wf_anim_eval(const wf_anim_crv *c, float frame);

/* ---- BRRES -------------------------------------------------------------- */

typedef struct {
	const uint8_t *d;
	size_t size;
	uint32_t root;             /* the root index group */
} wf_brres;

/* Checks the header and the root: WF_E_FORMAT (not a BRRES) or WF_E_SHORT
 * (a damaged root index). */
int wf_brres_open(wf_brres *b, const void *d, size_t n);

/* The entry name in folder ("3DModels(NW4R)", "Textures(NW4R)", ...): its
 * section and size. Damaged entries are passed over; WF_E_NOTFOUND. */
int wf_brres_find(const wf_brres *b, const char *folder, const char *name, const uint8_t **sec,
                  uint32_t *size);

/* Entries in folder (0 if there is no such folder, WF_E_SHORT if its index
 * is damaged), and entry i of it, in index-group order. */
int wf_brres_count(const wf_brres *b, const char *folder);
int wf_brres_entry(const wf_brres *b, const char *folder, int i, const char **name, const uint8_t **sec,
                   uint32_t *size);

/* A TEX0 section as a texture (wrap and filter GX_REPEAT and GX_LINEAR:
 * the model's material has the real ones). WF_E_FORMAT, WF_E_SHORT. */
int wf_tex0(const uint8_t *sec, uint32_t size, wf_tex *t);

/* MDL0: the parts a GX renderer needs. */
typedef struct {
	const uint8_t *d;          /* the MDL0 section */
	uint32_t size;
	uint32_t version;          /* 8-11 */
	uint32_t group[14];        /* index-group offsets by kind (WF_MDL_*), 0 if none */
} wf_mdl0;

enum {
	WF_MDL_DEFS, WF_MDL_BONES, WF_MDL_VERTS, WF_MDL_NORMALS, WF_MDL_COLORS, WF_MDL_UVS,
	WF_MDL_FURVEC, WF_MDL_FURPOS, WF_MDL_MATERIALS, WF_MDL_TEV, WF_MDL_SHAPES,
	WF_MDL_TEXTURES, WF_MDL_PALETTES, WF_MDL_USER
};

typedef struct {
	const char *name;
	const uint8_t *data;       /* for GX_SetArray */
	uint32_t count;
	uint32_t comp;             /* GX_POS_XYZ / GX_NRM_XYZ / GX_TEX_ST ... as stored */
	uint32_t type;             /* GX_U8 ... GX_F32 (GX_RGBA8 ... for colours) */
	uint8_t frac;              /* fixed-point fraction bits */
	uint8_t stride;            /* bytes per entry */
	float min[3], max[3];      /* bounds, positions and UVs */
} wf_mdl0_array;

typedef struct {
	const char *name;
	const uint8_t *dl;         /* the display list, for GX_CallDispList */
	uint32_t dl_size;
	const uint8_t *vtxdesc;    /* the CP/XF commands that set its vertex format */
	uint32_t vtxdesc_size;
	int pos, nrm, clr[2], uv[8];   /* array indices it uses (-1 for none) */
	uint32_t vertices, faces;
	int bone;                  /* the bone it hangs from, -1 if none */
} wf_mdl0_shape;

typedef struct {
	const char *name;
	int textures;
	const char *tex[8];        /* texture names, as in Textures(NW4R) */
	uint8_t wrap_s[8], wrap_t[8];
	int cull;                  /* GX_CULL_* */
	int xlu;                   /* drawn in the translucent pass */
} wf_mdl0_material;

/* An MDL0 section (from wf_brres_find in "3DModels(NW4R)"), versions 8-11:
 * finds its groups. WF_E_FORMAT for anything else. */
int wf_mdl0_open(wf_mdl0 *m, const uint8_t *sec, uint32_t size);
/* Entries in group kind (WF_MDL_*): 0 if it has none, WF_E_SHORT if its
 * index is damaged. */
int wf_mdl0_count(const wf_mdl0 *m, int kind);
/* Array i of kind WF_MDL_VERTS, _NORMALS, _COLORS or _UVS (WF_E_FORMAT for
 * another kind or a type out of range). WF_E_NOTFOUND past the last;
 * WF_E_SHORT. The shape and material readers below answer WF_E_NOTFOUND
 * and WF_E_SHORT the same way (and WF_E_FORMAT for a material with more
 * than 8 textures). */
int wf_mdl0_read_array(const wf_mdl0 *m, int kind, int i, wf_mdl0_array *a);
/* Shape i: its display list, vertex-format commands and arrays. */
int wf_mdl0_read_shape(const wf_mdl0 *m, int i, wf_mdl0_shape *s);
/* Material i: its texture names (at most 8), wrap modes, cull mode, pass. */
int wf_mdl0_read_material(const wf_mdl0 *m, int i, wf_mdl0_material *mat);

/* Which material and shape each draw pairs (DrawOpa, then DrawXlu): call
 * with *i = 0 until WF_E_NOTFOUND. */
int wf_mdl0_draw(const wf_mdl0 *m, int *i, int *material, int *shape, int *xlu);

#ifdef __cplusplus
}
#endif

#endif

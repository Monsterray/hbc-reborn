#ifndef _XML_H_
#define _XML_H_

#include <time.h>

#include <gctypes.h>

#include "font.h"

#define NO_COLOR 0x0DEADF00

typedef struct {
	char *name;
	char *coder;
	char *version;
	time_t release_date;
	char *short_description;
	char *long_description;
	char *args;
	u16 argslen;
	bool ahb_access;
	bool no_ios_reload;
	// <sort_id>: where the Custom sort puts the app, lowest first.
	bool has_sort_id;
	int sort_id;
} meta_info;

typedef struct {
	char *version;
	u64 date;
	char *notes;
	char *uri;
	char *hash;
} update_info;

typedef struct {
	int device;
	int sort_order;
	int browse_mode;
	// Options: Transfer progress. 0 is the percentage, 1 a circle.
	int progress_arc;
	// Options: at the grid's edge. 0 wraps to the next row, 1 turns the page.
	int edge_paging;
	int new_badges;
	// HOME > Controller settings > Sideways remote, kept here (home.c).
	int sideways_remotes;
	// HOME > Controller settings > GameCube rumble, kept here too: off, as
	// before it existed (controls_rumble).
	int gc_rumble;
	// A hung network cleanup reloads the channel (netrecovery.h) instead of
	// leaving the network off: developers only, `hbc.py net-hang`, no menu.
	int net_hang_reload;
	char app_sel[64];
	// The avatar's Mii, chosen in the Mii picker: its creation ID in hex.
	char avatar_mii[17];
} settings_t;

typedef struct {
	u32 ul, ur, lr, ll;
} theme_gradient_t;

typedef struct {
	char *file;
	int size;
	u32 color;
} theme_font_t;

typedef enum {
	TLANG_JA = 0x01,
	TLANG_KO = 0x02,
	TLANG_ZH = 0x04,
} theme_lang_t;

// An app badge pill (widgets.c): its fill and its text, 0xRRGGBBAA.
typedef struct {
	u32 fill, text;
} theme_badge_t;

// How a theme draws app badges (<badges> in theme.xml, docs/themes.md).
typedef enum {
	TBS_PILL = 0,	// a "New" or "Updated" pill, drawn by HBC (the default)
	TBS_IMAGE,	// the theme's badge_new.png and badge_updated.png
} theme_badge_style_t;

typedef enum {
	TBC_TOP_RIGHT = 0,
	TBC_TOP_LEFT,
	TBC_BOTTOM_RIGHT,
	TBC_BOTTOM_LEFT,
} theme_badge_corner_t;

typedef struct {
	theme_badge_style_t style;
	bool glow;			// the Updated light along the tile's top edge
	theme_badge_corner_t corner;
	int inset;			// from the corner, in pixels (0-32)
} theme_badges_t;

typedef struct {
	theme_gradient_t progress;
	theme_badge_t badge_new, badge_updated;
	theme_badges_t badges;
	char *description;
	theme_font_t default_font;
	theme_font_t fonts[FONT_MAX];
	theme_lang_t langs;
} theme_t;

extern settings_t settings;
extern theme_t theme;

meta_info *meta_parse(char *fn);
void meta_free(meta_info *info);

update_info *update_parse(char *buf);
void update_free(update_info *info);

bool settings_load(void);
bool settings_save(void);
// Whether anything differs from the settings last loaded.
bool settings_changed(void);

void theme_xml_init(void);
bool load_theme_xml(char *buf);

#endif

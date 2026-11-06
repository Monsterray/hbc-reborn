#ifndef _DIALOGS_H_
#define _DIALOGS_H_

#include <gctypes.h>

#include "gfx.h"
#include "view.h"

typedef enum {
	DLGMT_INFO = 0,
	DLGMT_CONFIRM,
	DLGMT_WARNING,
	DLGMT_ERROR
} dialog_message_type;

typedef enum {
	DLGB_OK,
	DLGB_OKCANCEL,
	DLGB_YESNO
} dialog_message_buttons;

typedef struct {
	bool confirmed;
	int device;
	app_sort sort;
	int progress_arc;   // settings.progress_arc
	int edge_paging;    // settings.edge_paging
	int new_badges;     // settings.new_badges
	// Whether HBC checks for a newer release (update.c).
	bool check_updates;
} dialog_options_result;

extern u16 width_dialog, height_dialog;

void dialogs_init (void);
void dialogs_theme_reinit (void);
void dialogs_deinit (void);

void dialog_fade (view *v, bool fade_in);

view * dialog_app (const app_entry *entry, const view *sub_view);
view * dialog_progress (const view *sub_view, const char *caption,
						const char *note, u32 max);
void dialog_set_progress (const view *v, u32 progress);
view * dialog_about (const view *sub_view);

s8 show_message (const view *sub_view, dialog_message_type type,
					dialog_message_buttons buttons, const char *text, u8 focus);
// The same, picking the last button (OK, Cancel or No) after timeout_s
// seconds unless a button is pressed first; 0 waits for good. Popups a
// network request can raise use NET_POPUP_TIMEOUT_S, so that automated
// tests never wait on someone to press A.
#define NET_POPUP_TIMEOUT_S 10
s8 show_message_timed (const view *sub_view, dialog_message_type type,
						dialog_message_buttons buttons, const char *text,
						u8 focus, u32 timeout_s);
dialog_options_result show_options_dialog(const view *sub_view);
// For HBCS: ,"options":{...}: whether Options is open, its focused button and
// progress choice, and the progress setting in use.
int dialogs_options_json(char *buf, int size);

#endif


#ifndef _APPENTRY_H_
#define _APPENTRY_H_

#include <gctypes.h>

#include "gfx.h"
#include "xml.h"
#include "apprun.h"

#define DEVICE_COUNT 5   // sd, usb, carda, cardb, usb2
#define MAX_THEME_ZIP_SIZE (20 * 1024 * 1024)

typedef enum {
	AET_BOOT_ELF = 0,
	AET_BOOT_DOL,
	AET_THEME
} app_entry_type;

typedef struct {
	app_entry_type type;
	u32 size;
	app_run_state run_state;
	char *dirname;
	gfx_entity *icon;
	meta_info *meta;
} app_entry;

typedef enum {
	AE_ACT_NONE = 0,
	AE_ACT_REMOVE,
	AE_ACT_ADD
} ae_action;

typedef enum {
	APP_FILTER_ALL = 0,
	APP_FILTER_ICONSONLY,
	APP_FILTER_DATEONLY
} app_filter;

typedef enum {
	APP_SORT_NAME = 0,
	APP_SORT_DATE,
	// meta.xml's <sort_id>, lowest first; apps without one after, by name.
	APP_SORT_CUSTOM
} app_sort;

extern const char *app_path;
extern const char *app_fn_boot_elf;
extern const char *app_fn_boot_dol;
extern const char *app_fn_theme;
extern const char *app_fn_meta;
extern const char *app_fn_icon;

extern app_entry *entries[MAX_ENTRIES];
extern u32 entry_count;
// Milliseconds the last full app scan took.
extern u32 app_entry_scan_ms;

void app_entry_init (void);
void app_entry_deinit (void);

void app_entries_free(void);

void app_entry_scan(void);
ae_action app_entry_action(void);

void app_entry_poll_status(bool reset);
int app_entry_get_status(bool *status);

void app_entry_set_prefered(int device);
void app_entry_set_device(int device);

bool app_entry_get_path(char *buf);
// Mounts the device a file request's path names, if it is not the active
// one and is plugged in (SD and the USB drives), for devnet.
void app_entry_mount_for(const char *path);
// Mounts a second, uncached volume of the mounted device that path names
// and writes path's name on it to out, so a read gets every sector from the
// card, none from the FAT cache (devfile.c's op H). 0, or -ENOTSUP for the
// SD Gecko slots (carda, cardb), -ENODEV if the device is not mounted or
// the name does not fit. Close it with app_entry_card_close after a 0.
s32 app_entry_card_open(const char *path, char *out, size_t size);
void app_entry_card_close(void);
// The device was there but held no file system HBC can mount: what its
// first sector says instead; NULL otherwise.
const char *app_entry_mount_why(int device);
// The same for the device a path is on ("usb2:/x").
const char *app_entry_mount_why_for(const char *path);
bool app_entry_get_filename(char *buf, app_entry *app);
app_entry *app_entry_find(char *dirname);

app_sort app_entry_get_sort(void);
void app_entry_set_sort(app_sort sort);

app_entry *app_entry_add(const char *dirname);
bool app_entry_remove(app_entry *app);

bool app_entry_is_loading(void);

#endif


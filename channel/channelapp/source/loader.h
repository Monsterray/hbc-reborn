#ifndef _LOADER_H_
#define _LOADER_H_

#include <unistd.h>
#include <limits.h>

#include <gctypes.h>

#include "loader_reloc.h"
#include "appentry.h"
#include "view.h"
#include "netreload.h"

typedef enum {
	LT_UNKNOWN = 0,
	LT_EXECUTABLE,
	LT_ZIP_APP,
	LT_ZIP_THEME
} loader_type;

typedef struct {
	loader_type type;

	u8 *data;
	u32 data_len;

	char args[ARGS_MAX_LEN];
	u32 args_len;

	char dirname[PATH_MAX];
	u32 bytes;

	// Received over the network (or a USB Gecko), not read from a device:
	// its popups close themselves, and its result goes to HBCS "upload".
	bool remote;
} loader_result;

void loader_init (void);
// Takes up to 3 s. False when the TCP worker did not stop: a channel reload must reset IOS.
bool loader_deinit (void);
// Suspends a worker that did not stop, before IOS and HBC are replaced.
void loader_tcp_park (void);

void loader_tcp_init (void);
// Shuts the network down and starts it again, on the next frame.
void loader_tcp_restart (void);
void loader_signal_threads (void);
bool loader_gecko_initialized (void);
bool loader_tcp_initializing (void);
bool loader_tcp_initialized (void);
// Why the network is not up: failed starts in a row, or IOS that never answered.
// no_config: IOS itself says that no connection is set up.
void loader_net_trouble (netreload_trouble *t);
// The menu's watch (netrecovery.h) found a cleanup or a call that does not return.
void loader_net_hung (void);
// Times the network came up since HBC started.
u32 loader_net_starts (void);
u32 loader_tcp_stack_used (void);
bool loader_handshaked (void);

void loader_load(loader_result *result, view *sub_view, app_entry *entry);
bool loader_load_executable(entry_point *ep, loader_result *result,
							view *sub_view);
bool loader_handle_zip_app(loader_result *result, view *sub_view);

#endif


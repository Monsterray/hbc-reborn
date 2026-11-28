#ifndef _TITLE_H_
#define _TITLE_H_

#include <gctypes.h>
#include "../config.h"

const char *title_get_path(void);
u64 title_get_id(void);
// The console's ID (ES_GetDeviceID, read by title_init), 0 if it could not be read.
u32 title_get_device_id(void);
void title_init(void);
bool is_vwii(void);

#endif


#ifndef V2000_SCREENSHOT_H
#define V2000_SCREENSHOT_H

#include "v2000_sdk.h"

void   v2000_screenshot_capture(void);
uint32 v2000_hook_focus_dispatch(uint32 win, uint32 msg_id, const void *param);

#endif /* V2000_SCREENSHOT_H */

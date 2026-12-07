// Screens and controls. Portable: the PS4 main loop and the PC test both drive it.
#pragma once
#include <stdint.h>
#include "ui.h"

enum {
    BTN_UP = 1, BTN_DOWN = 2, BTN_CROSS = 4, BTN_CIRCLE = 8, BTN_TRIANGLE = 16,
};

void app_init(void);
// `pressed`: buttons that went down since the last call. `now_us`: a monotonic clock.
// Returns 1 when the screen changed and should be drawn again.
int app_update(unsigned pressed, uint64_t now_us);
void app_render(Canvas *c);
// True while joining: the console should not go to rest mode.
int app_busy(void);

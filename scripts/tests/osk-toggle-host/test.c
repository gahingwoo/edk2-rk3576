// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Silicon/Rockchip/Drivers/OnScreenKeyboardDxe/ToggleLayout.h on the host.
 *
 * The toggle key's right edge is the screen's right edge less
 * OSK_TOGGLE_INSET, and its top is OSK_TOGGLE_INSET down, on every screen:
 * 1920x1080, 2560x1440 (where it used to sit 80 pixels in), 3840x2160,
 * 720x1280 portrait, the TaishanPi 3M's 1280x800 rotated picture and its
 * 800x1280 native one, the TaishanPi 1M's 800x480, and the smallest screen
 * the keyboard runs on.  It stays on the screen and keeps its size.
 */
#include <stdio.h>
#include "../../../Silicon/Rockchip/Drivers/OnScreenKeyboardDxe/ToggleLayout.h"

#define ROW_UNITS  60   // Keyboard.c

static int fails, checks;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            fails++;                                                           \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                        \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

static void
one(unsigned W, unsigned H, int WantH)
{
    int x, y, w, h;

    OtlToggleRect(W, H, ROW_UNITS, &x, &y, &w, &h);
    printf("%4ux%-4u toggle %3dx%-3d at %4d,%d right edge %4d\n", W, H, w, h, x, y, x + w);
    CHECK(x + w == (int)W - OSK_TOGGLE_INSET, "%ux%u: right edge %d, want %d", W, H, x + w,
          (int)W - OSK_TOGGLE_INSET);
    CHECK(y == OSK_TOGGLE_INSET, "%ux%u: top %d", W, H, y);
    CHECK(x >= 0 && y + h <= (int)H, "%ux%u: off the screen", W, H);
    CHECK(w == h * 3 / 2, "%ux%u: %dx%d not 3:2", W, H, w, h);
    if (WantH != 0) {
        CHECK(h == WantH, "%ux%u: height %d, want %d", W, H, h, WantH);
    }
}

int
main(void)
{
    one(1920, 1080, 57);
    one(2560, 1440, 76);
    one(3840, 2160, 115);
    one(720, 1280, 38);
    one(1280, 800, 42);
    one(800, 1280, 41);
    one(800, 480, 0);
    one(320, 200, 0);

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

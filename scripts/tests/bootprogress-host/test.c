// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Silicon/Rockchip/Library/PlatformBootManagerLib/BootProgress.h on the host.
 *
 * The full bar spans the whole width of the picture: its first block starts
 * at 0, its last one ends at the right edge, the blocks are in order with
 * one pixel between neighbours, none overlaps another or the edge, and
 * their sizes differ by at most one pixel.  At 1920x1080, 2560x1440 (where
 * BootLogoUpdateProgress () stopped 60 pixels short), 3840x2160, 720x1280
 * portrait, the TaishanPi 3M's 1280x800 rotated picture, 800x480, and the
 * widths that are not a multiple of 100 up to 4096.  A picture narrower
 * than 100 pixels draws nothing outside itself.
 */
#include <stdio.h>
#include "../../../Silicon/Rockchip/Library/PlatformBootManagerLib/BootProgress.h"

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

/* The bar at 100%: returns its right edge (one past its last pixel). */
static unsigned
bar(unsigned Width, int Print)
{
    unsigned i, x, w, end = 0, minw = ~0u, maxw = 0, first = ~0u;

    for (i = 0; i < BP_BLOCKS; i++) {
        BpBlock(Width, i, &x, &w);
        if (w == 0) {
            CHECK(Width < BP_BLOCKS, "width %u: block %u empty", Width, i);
            continue;
        }
        if (first == ~0u) {
            first = x;
        }
        CHECK(x >= end, "width %u: block %u at %u overlaps %u", Width, i, x, end);
        if (Width >= 2 * BP_BLOCKS && i > 0) {
            CHECK(x == end + 1, "width %u: block %u at %u, gap from %u", Width, i, x, end);
        }
        CHECK(x + w <= Width, "width %u: block %u past the edge", Width, i);
        if (i + 1 < BP_BLOCKS) {
            minw = w < minw ? w : minw;
            maxw = w > maxw ? w : maxw;
        }
        end = x + w;
    }
    if (Width >= 2 * BP_BLOCKS) {
        CHECK(maxw - minw <= 1, "width %u: blocks %u..%u wide", Width, minw, maxw);
    }
    if (Print) {
        printf("%4u wide: bar %u..%u, blocks %u-%u px (+1 gap); stock BootLogoLib ends at %u\n",
               Width, first, end, minw, maxw, (Width / 100) * 100 - 1);
    }
    CHECK(Width < BP_BLOCKS || first == 0, "width %u: bar starts at %u", Width, first);
    return end;
}

int
main(void)
{
    static const unsigned screens[][2] = {
        { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 720, 1280 }, { 1280, 800 }, { 800, 480 },
    };
    unsigned i, w, x;

    for (i = 0; i < sizeof screens / sizeof screens[0]; i++) {
        w = screens[i][0];
        CHECK(bar(w, 1) == w, "%ux%u: bar does not reach the right edge", w, screens[i][1]);
    }
    for (w = 100; w <= 4096; w++) {
        CHECK(bar(w, 0) == w, "width %u: bar ends short", w);
    }
    for (w = 1; w < 100; w++) {
        CHECK(bar(w, 0) <= w, "width %u: past the edge", w);
    }

    /* half way: 50 blocks end at half the width, less the gap */
    BpBlock(2560, 49, &x, &w);
    CHECK(x + w == 1279, "2560: block 49 ends at %u", x + w);

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * LogoLayout.h on the host: for every size of picture, text mode, list and
 * logo, the logo and the list are on the screen and do not touch.
 */
#include <stdio.h>
#include "LogoLayout.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (fails++ < 20) { printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static LL_LAYOUT place(ll_u32 w, ll_u32 h, ll_u32 rows, ll_u32 list, ll_u32 lw, ll_u32 lh)
{
    LL_LAYOUT l;
    ll_u32 grid = rows * 19 <= h ? (h - rows * 19) / 2 : 0, top;

    LlPlace(w, h, rows, list, lw, lh, &l);
    top = grid + l.Row * 19;
    CHECK(rows < list || l.Row + list <= rows, "%ux%u %u rows: list of %u at %u", w, h, rows, list, l.Row);
    if (l.Shrink) {
        CHECK(l.Shrink <= 4 && l.Width == lw / l.Shrink && l.Height == lh / l.Shrink, "size");
        CHECK(l.X + l.Width <= w, "%ux%u: logo to the right", w, h);
        CHECK(l.Y + l.Height + 19 == top, "%ux%u: logo ends at %u, list at %u", w, h, l.Y + l.Height, top);
        CHECK(l.Y < h && top + list * 19 <= h, "%ux%u: off the screen", w, h);
    }
    return l;
}

int main(void)
{
    /* The JLCLab logo without its border is 440 x 303; 2 systems take 11 lines, 9 take 18. */
    static const struct { ll_u32 w, h, list, shrink; } known[] = {
        { 1920, 1080, 11, 1 }, { 2560, 1440, 11, 1 }, { 3840, 2160, 18, 1 }, { 1280, 800, 11, 1 }, { 800, 1280, 11, 1 },
        { 1080, 1920, 18, 1 }, { 800, 600, 11, 1 }, { 1024, 600, 18, 2 }, { 800, 480, 11, 2 }, { 640, 480, 11, 2 }, { 640, 480, 18, 3 },
    };
    ll_u32 w, h, list, i;

    for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        LL_LAYOUT l = place(known[i].w, known[i].h, known[i].h / 19, known[i].list, 440, 303);
        CHECK(l.Shrink == known[i].shrink, "%ux%u, %u lines: 1/%u", known[i].w, known[i].h, known[i].list, l.Shrink);
    }
    for (w = 640; w <= 3840; w += 80)
        for (h = 475; h <= 3840; h += 23)
            for (list = 10; list <= 20; list++) {
                static const ll_u32 logo[][2] = { { 440, 303 }, { 512, 512 }, { 193, 58 }, { 3000, 100 }, { 1, 1 }, { 0, 0 }, { 2, 3000 } };
                for (i = 0; i < 7; i++) {
                    place(w, h, h / 19, list, logo[i][0], logo[i][1]);
                    place(w, h, 25, list, logo[i][0], logo[i][1]);
                }
            }
    printf("logo-layout-host: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
    return fails != 0;
}

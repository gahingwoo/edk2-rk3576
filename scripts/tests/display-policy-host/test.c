// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * DisplayPolicy.h and HdmiHpd.h on the host: what ends up on the screen for
 * each way the connectors can behave while the firmware starts.  The hot-plug
 * line is a function of time.  start () follows the order of the drivers:
 * PreInit of HDMI waits up to 5 s for a sink (not with a DSI screen), then
 * each connector is asked, in the board's order, then the mode is chosen.
 *
 * In every scene the GOP, turned or not, holds the 80 x 25 characters that
 * GraphicsConsoleDxe asserts on, or there is no GOP.
 */
#include <stdio.h>
#include "../../../Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/DisplayPolicy.h"
#include "../../../Silicon/Rockchip/Library/DisplayLib/HdmiHpd.h"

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

/* The hot-plug line: high in [on, off) and again from `again` on. */
struct line { unsigned int on, off, again; };
#define NEVER 0xffffffffu

struct scene {
    const char   *name;
    struct line  hpd;
    int          edid_w, edid_h;       /* 0: the EDID cannot be read */
    int          dsi_first, dsi_then;  /* the panel answers PreInit, detection */
    int          has_dsi;              /* TaishanPi 3M, else CM5-IO and ROCK 4D */
    int          no_force;             /* "Force Output" off */
    int          dp;                   /* USB-C in DP alt mode at boot: 1 a monitor, 2 an adapter without one */
    dsp_u32      set_w, set_h;         /* a mode chosen in setup */
    dsp_u32      set_rotation;         /* "Screen Rotation": 0 is the default */
};

struct result { int gop; dsp_u32 kind, w, h, rotation; unsigned int sink, ms; };

static unsigned int now;
static int level(void *c)
{
    const struct line *l = c;
    return (now >= l->on && now < l->off) || now >= l->again;
}
static void wait_ms(void *c, unsigned int ms) { (void)c; now += ms; }

static struct result start(const struct scene *s)
{
    struct line hpd = s->hpd;
    HPD_OPS ops = { level, wait_ms, &hpd };
    struct result r = { 0 };
    dsp_u32 kinds[3], n = 0, primary = NEVER, w, h, src;
    int assumed = 0, other = s->dsi_first;

    now = 0;
    if (!s->dsi_first) {                      /* DwHdmiQpConnectorPreInit */
        while (now < 5000 && !level(&hpd))
            now += 100;
        assumed = now >= 5000 && !s->dp;
        other = now >= 5000 && s->dp;
    }
    now += 100;                               /* the panel's I2C timeouts */

    if (s->has_dsi && DspKeep(DSP_DSI, s->dsi_then, !s->no_force)) {
        if (s->dsi_then)
            primary = n;
        kinds[n++] = DSP_DSI;
    }
    if (primary == NEVER) {                   /* DetectAll is off */
        r.sink = HpdDetect(&ops, assumed, other);
        if (DspKeep(DSP_HDMI, r.sink != HPD_ABSENT, !s->no_force)) {
            if (r.sink != HPD_ABSENT)
                primary = n;
            kinds[n++] = DSP_HDMI;
        }
    }
    if (primary == NEVER && s->dp && DspKeep(DSP_OTHER, s->dp == 1, !s->no_force)) {
        if (s->dp == 1)                       /* UsbcDpConnectorDetect */
            primary = n;
        kinds[n++] = DSP_OTHER;
    }
    r.ms = now;
    if (n == 0)
        return r;
    if (primary == NEVER)
        primary = DspForced(kinds, n);
    r.kind = kinds[primary];

    if (r.kind == DSP_DSI) {
        w = 800, h = 1280;
    } else if (s->edid_w && (r.kind == DSP_OTHER || level(&hpd))) {
        w = s->edid_w, h = s->edid_h;
    } else {
        w = 1920, h = 1080;                   /* DwHdmiQpConnectorGetEdid */
    }
    if (r.kind != DSP_DSI && s->set_w)
        w = s->set_w, h = s->set_h;

    r.rotation = s->set_rotation ? s->set_rotation : (r.kind == DSP_DSI ? 270 : 0);
    src = DspChooseMode(r.kind, w, h, &r.rotation);
    if (src == DSP_MODE_NONE)
        return r;
    if (src == DSP_MODE_FALLBACK)
        w = 1920, h = 1080;
    r.gop = 1;
    r.w = r.rotation ? h : w;
    r.h = r.rotation ? w : h;
    CHECK(DspFitsConsole(w, h), "%s: %ux%u while an OS loader runs", s->name, w, h);
    CHECK(DspFitsConsole(r.w, r.h), "%s: the console gets %ux%u", s->name, r.w, r.h);
    return r;
}

static struct result expect(struct scene s, dsp_u32 kind, dsp_u32 w, dsp_u32 h, unsigned int sink)
{
    struct result r = start(&s);

    CHECK(r.gop && r.kind == kind && r.w == w && r.h == h && r.sink == sink,
          "%s: gop %d kind %u %ux%u rotation %u sink %u", s.name, r.gop, r.kind, r.w, r.h, r.rotation, r.sink);
    return r;
}

#define NONE     { NEVER, NEVER, NEVER }
#define ALWAYS   { 0, NEVER, NEVER }

int main(void)
{
    struct result r;
    int dsi;

    for (dsi = 0; dsi < 2; dsi++) {           /* without and with a DSI port */
        r = expect((struct scene){ .name = "nothing", .hpd = NONE, .has_dsi = dsi }, DSP_HDMI, 1920, 1080, HPD_ASSUMED);
        CHECK(r.ms <= 5200, "nothing: %u ms, no second wait after the first", r.ms);

        r = expect((struct scene){ .name = "HDMI", .hpd = ALWAYS, .edid_w = 2560, .edid_h = 1440, .has_dsi = dsi }, DSP_HDMI, 2560, 1440, HPD_PRESENT);
        CHECK(r.ms == 100, "HDMI: %u ms, a steady sink costs nothing", r.ms);

        expect((struct scene){ .name = "HDMI without EDID", .hpd = ALWAYS, .has_dsi = dsi }, DSP_HDMI, 1920, 1080, HPD_PRESENT);
        expect((struct scene){ .name = "late", .hpd = { 3000, NEVER, NEVER }, .edid_w = 1920, .edid_h = 1200, .has_dsi = dsi }, DSP_HDMI, 1920, 1200, HPD_PRESENT);
        expect((struct scene){ .name = "after the wait", .hpd = { 5050, NEVER, NEVER }, .edid_w = 1920, .edid_h = 1200, .has_dsi = dsi }, DSP_HDMI, 1920, 1200, HPD_PRESENT);

        /* The TaishanPi 3M on 2026-12-23: high at 1000 ms, low when asked. */
        r = expect((struct scene){ .name = "high, then low for good", .hpd = { 950, 1050, NEVER }, .edid_w = 2560, .edid_h = 1440, .has_dsi = dsi }, DSP_HDMI, 1920, 1080, HPD_ASSUMED);
        CHECK(r.ms <= 3200, "high, then low: %u ms", r.ms);
        r = expect((struct scene){ .name = "high, low, high", .hpd = { 950, 1050, 1600 }, .edid_w = 2560, .edid_h = 1440, .has_dsi = dsi }, DSP_HDMI, 2560, 1440, HPD_RETURNED);
        CHECK(r.ms <= 1900, "high, low, high: %u ms", r.ms);
        expect((struct scene){ .name = "back at the last moment", .hpd = { 950, 1050, 3050 }, .edid_w = 2560, .edid_h = 1440, .has_dsi = dsi }, DSP_HDMI, 2560, 1440, HPD_ASSUMED);

        /* "Force Output" off changes nothing where HDMI stands in for a sink. */
        expect((struct scene){ .name = "flap, not forced", .hpd = { 950, 1050, NEVER }, .has_dsi = dsi, .no_force = 1 }, DSP_HDMI, 1920, 1080, HPD_ASSUMED);

        /* Settings and monitors that would be too small, or too small turned. */
        expect((struct scene){ .name = "640x480 turned", .hpd = ALWAYS, .set_w = 640, .set_h = 480, .set_rotation = 90, .has_dsi = dsi }, DSP_HDMI, 640, 480, HPD_PRESENT);
        expect((struct scene){ .name = "800x600 turned", .hpd = ALWAYS, .set_w = 800, .set_h = 600, .set_rotation = 270, .has_dsi = dsi }, DSP_HDMI, 800, 600, HPD_PRESENT);
        expect((struct scene){ .name = "1080p turned", .hpd = ALWAYS, .set_rotation = 90, .has_dsi = dsi }, DSP_HDMI, 1080, 1920, HPD_PRESENT);
        expect((struct scene){ .name = "nothing, turned", .hpd = NONE, .set_rotation = 90, .has_dsi = dsi }, DSP_HDMI, 1080, 1920, HPD_ASSUMED);
        expect((struct scene){ .name = "480x320 monitor", .hpd = ALWAYS, .edid_w = 480, .edid_h = 320, .has_dsi = dsi }, DSP_HDMI, 1920, 1080, HPD_PRESENT);
        expect((struct scene){ .name = "480x800 monitor", .hpd = ALWAYS, .edid_w = 480, .edid_h = 800, .set_rotation = 90, .has_dsi = dsi }, DSP_HDMI, 1080, 1920, HPD_PRESENT);
    }

    /* A DisplayPort monitor on USB-C (UsbcDpDisplayDxe) is last in the order. */
    for (dsi = 0; dsi < 2; dsi++) {
        r = expect((struct scene){ .name = "USB-C only", .hpd = NONE, .edid_w = 2560, .edid_h = 1440, .dp = 1, .has_dsi = dsi }, DSP_OTHER, 2560, 1440, HPD_ABSENT);
        CHECK(r.ms <= 5200, "USB-C only: %u ms, no second wait for HDMI", r.ms);
        expect((struct scene){ .name = "HDMI and USB-C", .hpd = ALWAYS, .edid_w = 1920, .edid_h = 1200, .dp = 1, .has_dsi = dsi }, DSP_HDMI, 1920, 1200, HPD_PRESENT);
        expect((struct scene){ .name = "USB-C adapter without a monitor", .hpd = NONE, .dp = 2, .has_dsi = dsi }, DSP_HDMI, 1920, 1080, HPD_ABSENT);
    }
    expect((struct scene){ .name = "DSI and USB-C", .hpd = NONE, .has_dsi = 1, .dsi_first = 1, .dsi_then = 1, .dp = 1 }, DSP_DSI, 1280, 800, 0);

    r = expect((struct scene){ .name = "DSI only", .hpd = NONE, .has_dsi = 1, .dsi_first = 1, .dsi_then = 1 }, DSP_DSI, 1280, 800, 0);
    CHECK(r.ms == 100, "DSI only: %u ms, no wait for HDMI", r.ms);
    expect((struct scene){ .name = "both", .hpd = ALWAYS, .edid_w = 2560, .edid_h = 1440, .has_dsi = 1, .dsi_first = 1, .dsi_then = 1 }, DSP_DSI, 1280, 800, 0);
    expect((struct scene){ .name = "DSI, 640x480 set for HDMI", .hpd = NONE, .set_w = 640, .set_h = 480, .has_dsi = 1, .dsi_first = 1, .dsi_then = 1 }, DSP_DSI, 1280, 800, 0);

    /* The panel answered in PreInit and not again: HDMI, forced, never DSI. */
    r = expect((struct scene){ .name = "panel lost", .hpd = NONE, .has_dsi = 1, .dsi_first = 1 }, DSP_HDMI, 1920, 1080, HPD_ABSENT);
    r = start(&(struct scene){ .name = "panel lost, not forced", .hpd = NONE, .has_dsi = 1, .dsi_first = 1, .no_force = 1 });
    CHECK(!r.gop, "panel lost, not forced: a GOP with nothing to show it on");

    /* The rules on their own. */
    CHECK(!DspKeep(DSP_DSI, 0, 1) && DspKeep(DSP_HDMI, 0, 1) && DspKeep(DSP_OTHER, 0, 1) && !DspKeep(DSP_HDMI, 0, 0) && DspKeep(DSP_DSI, 1, 0), "DspKeep");
    CHECK(DspForced((dsp_u32[]){ DSP_OTHER, DSP_HDMI }, 2) == 1 && DspForced((dsp_u32[]){ DSP_OTHER }, 1) == 0, "DspForced");
    {
        dsp_u32 w, h, rot, kind;

        for (kind = DSP_OTHER; kind <= DSP_DSI; kind++)
            for (w = 0; w <= 2000; w += 5)
                for (h = 0; h <= 2000; h += 5)
                    for (rot = 0; rot <= 270; rot += 90) {
                        dsp_u32 turn = rot, src = DspChooseMode(kind, w, h, &turn), a = w, b = h;

                        if (src == DSP_MODE_NONE) {
                            CHECK(kind == DSP_DSI && !DspFitsConsole(w, h), "no GOP for %ux%u", w, h);
                            continue;
                        }
                        if (src == DSP_MODE_FALLBACK)
                            a = 1920, b = 1080;
                        CHECK(turn == rot || turn == 0, "rotation %u became %u", rot, turn);
                        CHECK(DspFitsConsole(a, b) && (turn % 180 == 0 || DspFitsConsole(b, a)), "kind %u %ux%u rotation %u", kind, w, h, rot);
                    }
    }

    printf("display-policy-host: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
    return fails != 0;
}

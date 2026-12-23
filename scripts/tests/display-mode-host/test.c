// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * The Display Mode of the setup menu over several starts: a variable store,
 * the migration (DisplayModeMigrate.h), and the picture that comes out of it
 * with the monitor's EDID (EdidLimits.h) and the policy (DisplayPolicy.h).
 * start () does what InitializeDisplayVariables and GetSupportedDisplayModes do.
 */
#include <stdio.h>
#include <string.h>
#include "../../../Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/DisplayModeMigrate.h"
#include "../../../Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/EdidLimits.h"
#include "../../../Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/DisplayPolicy.h"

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

#define NATIVE  0x80000000u
#define M1080   15u
#define M1440   19u
#define M2160   23u     /* 3840x2160 at 60 Hz */
#define MSMALL  0u      /* 640x480 */

/* The variable store: size 0 is "not there". */
struct store { unsigned mode, mode_size, version, version_size; int refuse_mode, refuse_version; };

static void migrate(struct store *s, unsigned def)
{
    DISPLAY_MODE_STORED st = {
        .HaveMode = s->mode_size == 4, .Mode = s->mode, .Default = def,
        .HaveVersion = s->version_size != 0, .VersionValid = s->version_size == 1, .Version = s->version,
    };
    DISPLAY_MODE_ACTION a = DisplayModeMigrate(&st);
    int ok = 1;

    if (a.WriteDefault) {
        ok = !s->refuse_mode;
        if (ok) { s->mode = def; s->mode_size = 4; }
    }
    if (a.WriteVersion && ok && !s->refuse_version) { s->version = DISPLAY_MODE_VERSION; s->version_size = 1; }
}

static const struct { unsigned id, vic, w, h, khz; } modes[] = {
    { MSMALL, 1, 640, 480, 25175 }, { 4, 4, 1280, 720, 74250 }, { M1080, 16, 1920, 1080, 148500 },
    { M1440, 0, 2560, 1440, 241500 }, { 22, 95, 3840, 2160, 297000 }, { M2160, 97, 3840, 2160, 594000 },
};
static int vic_mode(unsigned vic, EDID_LIMITS *m)
{
    for (unsigned i = 0; vic && i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].vic == vic) { *m = (EDID_LIMITS){ modes[i].w, modes[i].h, modes[i].khz }; return 1; }
    return 0;
}

struct monitor { unsigned char edid[256]; unsigned size; EDID_LIMITS native; int hdmi20; dsp_u32 kind; };
struct picture { unsigned w, h, gop; };

static struct picture picture(const struct store *s, const struct monitor *m)
{
    EDID_LIMITS want = { 0, 0, 0 }, lim;
    dsp_u32 rot = 0, src;

    if (s->mode == NATIVE || m->kind == DSP_DSI) {
        want = m->native;
    } else {
        for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
            if (modes[i].id == s->mode) want = (EDID_LIMITS){ modes[i].w, modes[i].h, modes[i].khz };
        if (want.Clock) {
            int fits = want.Clock <= 340000 || m->hdmi20;
            if (fits && m->size) {
                EdlRead(&lim, m->edid, m->size, vic_mode);
                EdlAdd(&lim, m->native.Width, m->native.Height, m->native.Clock);
                fits = EdlFits(&lim, want.Width, want.Height, want.Clock);
            }
            if (!fits) want = m->native;
        }
    }
    src = DspChooseMode(m->kind, want.Width, want.Height, &rot);
    if (src == DSP_MODE_FALLBACK) return (struct picture){ 1920, 1080, 1 };
    return (struct picture){ want.Width, want.Height, src != DSP_MODE_NONE };
}

static struct picture start(struct store *s, const struct monitor *m) { migrate(s, NATIVE); return picture(s, m); }

/* EDIDs */
static void dtd(unsigned char *d, unsigned w, unsigned h, unsigned khz, int interlaced)
{
    memset(d, 0, 18);
    d[0] = (khz / 10) & 0xFF; d[1] = (khz / 10) >> 8;
    d[2] = w & 0xFF; d[4] = (w >> 4) & 0xF0; d[5] = h & 0xFF; d[7] = (h >> 4) & 0xF0;
    d[17] = interlaced ? 0x98 : 0x18;
}
static struct monitor plain(unsigned w, unsigned h, unsigned khz)
{
    struct monitor m = { .size = 128, .native = { w, h, khz }, .kind = DSP_HDMI };
    memset(&m.edid[38], 1, 16);
    dtd(&m.edid[54], w, h, khz, 0);
    m.edid[36] = 0x01;                      /* 1280x1024 */
    return m;
}
static void add_vics(struct monitor *m, const unsigned char *v, unsigned n)
{
    unsigned char *x = &m->edid[128];
    m->size = 256; x[0] = 2; x[1] = 3; x[2] = 5 + n; x[4] = 0x40 | n; memcpy(&x[5], v, n);
}

int main(void)
{
    struct monitor fhd = plain(1920, 1080, 148500), qhd = plain(2560, 1440, 241500);
    struct monitor none = { .native = { 1920, 1080, 148500 }, .kind = DSP_HDMI };   /* nobody there: assumed 1080p */
    struct monitor panel = { .native = { 800, 1280, 67000 }, .kind = DSP_DSI };
    struct store s;
    struct picture p;

    /* 1. A new variable store. */
    s = (struct store){ 0 };
    p = start(&s, &qhd);
    CHECK(s.mode == NATIVE && s.mode_size == 4 && s.version == 1, "new store: mode 0x%x version %u", s.mode, s.version);
    CHECK(p.w == 2560 && p.h == 1440, "new store: %ux%u", p.w, p.h);

    /* 2. The values old firmware stored by itself, and anything else, go once. */
    static const unsigned old[] = { M1080, M1440, MSMALL, M2160, NATIVE, 0x80000001u, 77 };
    for (unsigned i = 0; i < sizeof old / sizeof old[0]; i++) {
        s = (struct store){ .mode = old[i], .mode_size = 4 };
        p = start(&s, &fhd);
        CHECK(s.mode == NATIVE && s.version == 1 && p.w == 1920, "old 0x%x: mode 0x%x", old[i], s.mode);

        /* 3. The user chooses; it stays, start after start. */
        s.mode = M1080;
        for (int n = 0; n < 3; n++) {
            p = start(&s, &qhd);
            CHECK(s.mode == M1080 && p.w == 1920 && p.h == 1080, "choice, start %d: 0x%x %ux%u", n, s.mode, p.w, p.h);
        }
        s.mode = NATIVE;
        p = start(&s, &qhd);
        CHECK(s.mode == NATIVE && p.w == 2560, "back to native: 0x%x", s.mode);
    }

    /* 4. A version from a later firmware: the choice and the mark stay. */
    static const struct { unsigned v, size; } marks[] = { { 2, 1 }, { 255, 1 }, { 1, 1 }, { 9, 4 }, { 1, 2 } };
    for (unsigned i = 0; i < sizeof marks / sizeof marks[0]; i++) {
        s = (struct store){ .mode = M1080, .mode_size = 4, .version = marks[i].v, .version_size = marks[i].size };
        start(&s, &qhd); p = start(&s, &qhd);
        CHECK(s.mode == M1080 && p.w == 1920, "version %u size %u: mode 0x%x", marks[i].v, marks[i].size, s.mode);
        CHECK(s.version == marks[i].v && s.version_size == marks[i].size, "version %u overwritten", marks[i].v);
    }
    /* Version 0 has migrated nothing. */
    s = (struct store){ .mode = M1440, .mode_size = 4, .version = 0, .version_size = 1 };
    start(&s, &fhd);
    CHECK(s.mode == NATIVE && s.version == 1, "version 0: 0x%x %u", s.mode, s.version);

    /* A mode variable of another size is no mode, with or without the mark. */
    s = (struct store){ .mode = M1080, .mode_size = 1, .version = 1, .version_size = 1 };
    start(&s, &qhd);
    CHECK(s.mode == NATIVE && s.mode_size == 4, "damaged mode kept");

    /* A write that is refused: no mark without the default, and nothing worse than doing it again. */
    s = (struct store){ .mode = M1440, .mode_size = 4, .refuse_mode = 1 };
    start(&s, &fhd);
    CHECK(s.version_size == 0, "marked although the old mode is still there");
    s.refuse_mode = 0; start(&s, &fhd);
    CHECK(s.mode == NATIVE && s.version == 1, "second try");

    /* A board with a fixed default: Native, chosen by the user, stays too. */
    s = (struct store){ .mode = NATIVE, .mode_size = 4 };
    migrate(&s, M1080);
    CHECK(s.mode == M1080, "fixed default not taken once");
    s.mode = NATIVE; migrate(&s, M1080);
    CHECK(s.mode == NATIVE, "Native undone on a board with a fixed default");

    /* 5. Nobody there: the stored choice survives and is used as far as the link goes. */
    s = (struct store){ .mode = M1440, .mode_size = 4, .version = 1, .version_size = 1 };
    p = start(&s, &none);
    CHECK(s.mode == M1440 && p.gop && p.w == 2560, "headless: 0x%x %ux%u", s.mode, p.w, p.h);
    s.mode = M2160;                         /* needs HDMI 2.0, which nobody announced */
    p = start(&s, &none);
    CHECK(s.mode == M2160 && p.w == 1920 && p.h == 1080, "headless 4K60: %ux%u", p.w, p.h);
    s.mode = MSMALL; p = start(&s, &none);
    CHECK(p.gop && p.w == 640, "640x480 just fits the console: %ux%u", p.w, p.h);
    s.mode = 77; p = start(&s, &none);      /* not in the list */
    CHECK(p.w == 1920 && p.h == 1080, "unknown mode: %ux%u", p.w, p.h);

    /* 6. A mode the monitor cannot show: its own, and the choice waits for a better one. */
    s.mode = M1440; p = start(&s, &fhd);
    CHECK(s.mode == M1440 && p.w == 1920 && p.h == 1080, "1440p on a 1080p monitor: %ux%u", p.w, p.h);
    p = start(&s, &qhd);
    CHECK(p.w == 2560, "and on the 1440p one: %ux%u", p.w, p.h);
    s.mode = M2160; p = start(&s, &qhd);
    CHECK(p.w == 2560 && p.h == 1440, "4K60 on 1440p: %ux%u", p.w, p.h);
    s.mode = 4; p = start(&s, &fhd);        /* smaller than native, not listed */
    CHECK(p.w == 1280 && p.h == 720, "720p on 1080p: %ux%u", p.w, p.h);

    /* 7. The DSI panel has its own mode whatever is chosen. */
    s.mode = M1080; p = start(&s, &panel);
    CHECK(s.mode == M1080 && p.w == 800 && p.h == 1280, "DSI: %ux%u", p.w, p.h);

    /* EDID: a 1366x768 television that lists 1080p; the native mark; interlaced; HDMI 1.4 4K; range limits. */
    EDID_LIMITS l;
    struct monitor tv = plain(1366, 768, 85500);
    add_vics(&tv, (const unsigned char[]){ 0x84, 0x90 }, 2);
    s.mode = M1080; p = start(&s, &tv);
    CHECK(p.w == 1920, "1080p on a television that lists it: %ux%u", p.w, p.h);
    struct monitor uhd = plain(1920, 1080, 148500);
    add_vics(&uhd, (const unsigned char[]){ 16, 97 }, 2);
    s.mode = M2160; p = start(&s, &uhd);
    CHECK(p.w == 1920, "4K60 without HDMI 2.0: %ux%u", p.w, p.h);
    uhd.hdmi20 = 1; p = start(&s, &uhd);
    CHECK(p.w == 3840, "4K60 with HDMI 2.0: %ux%u", p.w, p.h);

    struct monitor m = plain(1920, 1080, 148500);
    unsigned char *x = &m.edid[128];
    static const unsigned char vsdb[] = { 0x6B, 3, 0x0C, 0, 0x10, 0, 0, 0, 0x20, 0, 0x20, 1 };
    m.size = 256; x[0] = 2; x[1] = 3; x[2] = 4 + sizeof vsdb; memcpy(&x[4], vsdb, sizeof vsdb);
    EdlRead(&l, m.edid, m.size, vic_mode);
    CHECK(l.Width == 3840 && l.Clock == 297000, "HDMI VIC: %u %u", l.Width, l.Clock);
    dtd(&m.edid[72], 1920, 540, 600000, 1);
    EdlRead(&l, m.edid, 128, vic_mode);
    CHECK(l.Clock == 148500 && l.Height == 1080, "interlaced counted: %u", l.Clock);
    memset(&m.edid[90], 0, 18); m.edid[93] = 0xFD; m.edid[99] = 17;
    EdlRead(&l, m.edid, 128, vic_mode);
    CHECK(l.Clock == 170000, "range limits: %u", l.Clock);
    m.edid[38] = 0xD1; m.edid[39] = 0xC0;   /* standard timing 1920, 16:9 */
    EdlRead(&l, m.edid, 128, vic_mode);
    CHECK(l.Width == 1920 && l.Height == 1080, "standard timing: %ux%u", l.Width, l.Height);

    /* Any bytes at all: no read outside the blocks (address sanitizer), no endless loop. */
    unsigned r = 1;
    for (int n = 0; n < 200000; n++) {
        struct { unsigned char b[256]; } e;
        for (int i = 0; i < 256; i++) { r = r * 1103515245u + 12345u; e.b[i] = r >> 16; }
        e.b[128] = 2; if (n & 1) e.b[129] = 3; if (n & 2) e.b[130] = 100 + (n & 31);
        EdlRead(&l, e.b, 256, vic_mode);
    }
    checks++;

    printf("display-mode-host: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * The device tree fix-ups of FdtPlatformDxe (FdtPlatformFixups.h) and the
 * EFI_DT_FIXUP_PROTOCOL buffer handling on the host, against real trees:
 * the firmware's own (devicetree/mainline/<board>-uefi.dts) and mainline kernel
 * DTBs, which is what stubble hands the protocol on Ubuntu 25.10+.
 *
 * For each tree and each setting (force GOP on with a screen, force GOP on
 * with a DSI panel lit, force GOP off):
 *
 *  - a buffer of exactly the tree's size is too small: the call says how
 *    much it needs and leaves the buffer untouched;
 *  - with that size it succeeds, the result passes fdt_check_full, and the
 *    nodes force GOP needs are disabled, held, added (found by compatible
 *    and address too, after the nodes are renamed);
 *  - a second run on the result changes nothing (idempotent);
 *  - force GOP off leaves the display path alone.
 *
 * Plus: not-a-tree and truncated inputs are refused untouched, and the
 * reserved regions (/memreserve/, /reserved-memory with reg, no-map,
 * size-only pools) are reported.
 *
 * Every buffer is malloc'd at exactly its size so AddressSanitizer sees any
 * access past the end.
 */
#include "edk2shim.h"
#include <stdlib.h>
#include "../../../Silicon/Rockchip/RK3576/Drivers/FdtPlatformDxe/FdtPlatformFixups.h"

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

static void *load(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc(n);
    if (fread(buf, 1, n, f) != (size_t)n) { perror(path); exit(2); }
    fclose(f);
    *size = n;
    return buf;
}

static void *dup_into(const void *src, size_t srclen, size_t buflen)
{
    void *p = malloc(buflen);
    memset(p, 0xa5, buflen);
    memcpy(p, src, MIN(srclen, buflen));
    return p;
}

/* The protocol call as FdtPlatformDtFixup makes it, minus the UEFI parts. */
static int fixup(void *dtb, size_t *bufsize, const FDT_PLATFORM_FIXUP_CONFIG *cfg)
{
    if (fdt_check_header(dtb) != 0 || fdt_totalsize(dtb) > *bufsize)
        return -FDT_ERR_BADMAGIC;
    size_t worksize = fdt_totalsize(dtb) + FDT_FIXUP_HEADROOM;
    void *work = malloc(worksize);
    UINTN needed = 0;
    int ret = FdtPlatformFixupInto(dtb, *bufsize, cfg, work, worksize, &needed);
    free(work);
    if (ret == -FDT_ERR_NOSPACE)
        *bufsize = needed;
    return ret;
}

static const char *status_of(const void *fdt, int node)
{
    int len;
    const char *s = fdt_getprop(fdt, node, "status", &len);
    return s ? s : "(none)";
}

static int by_compat(const void *fdt, const char *compat, uint64_t addr)
{
    for (int n = fdt_node_offset_by_compatible(fdt, -1, compat); n >= 0;
         n = fdt_node_offset_by_compatible(fdt, n, compat))
        if (addr == FDT_FIXUP_NO_REG || FdtFixupRegAddress(fdt, n) == addr)
            return n;
    return -1;
}

static const struct { const char *compat; uint64_t addr; } display_nodes[] = {
    { "rockchip,rk3576-vop", 0x27d00000 },
    { "rockchip,rk3576-iommu", 0x27d07e00 },
    { "rockchip,rk3576-dw-hdmi-qp", 0x27da0000 },
    { "rockchip,rk3576-hdptx-phy", 0x2b000000 },
    { "rockchip,display-subsystem", FDT_FIXUP_NO_REG },
};

static int pd_vop(const void *fdt)
{
    return FdtFixupFindPdVop(fdt);
}

static void check_force_gop(const char *name, const void *in, const void *out,
                            const FDT_PLATFORM_FIXUP_CONFIG *cfg)
{
    CHECK(fdt_check_full(out, fdt_totalsize(out)) == 0, "%s: result fails fdt_check_full", name);

    for (size_t i = 0; i < ARRAY_SIZE(display_nodes); i++) {
        int n = by_compat(out, display_nodes[i].compat, display_nodes[i].addr);
        if (by_compat(in, display_nodes[i].compat, display_nodes[i].addr) < 0)
            continue;
        CHECK(n >= 0 && !strcmp(status_of(out, n), "disabled"), "%s: %s not disabled (%s)",
              name, display_nodes[i].compat, n >= 0 ? status_of(out, n) : "missing");
    }

    int pd = pd_vop(out);
    CHECK(pd >= 0 && !strcmp(status_of(out, pd), "disabled"), "%s: PD_VOP not disabled", name);

    int usb = by_compat(out, "rockchip,rk3576-dwc3", 0x23000000);
    CHECK(usb >= 0 && !fdt_getprop(out, usb, "power-domains", NULL), "%s: usb@23000000 power-domains kept", name);

    int sfc = by_compat(out, "rockchip,sfc", 0x2a340000);
    CHECK(sfc >= 0 && !strcmp(status_of(out, sfc), "disabled"), "%s: sfc0 not disabled", name);

    int ufs = by_compat(out, "rockchip,rk3576-ufshc", 0x2a2d0000);
    CHECK(ufs >= 0 && !strcmp(status_of(out, ufs), "disabled"), "%s: ufshc not disabled", name);

    int cru = by_compat(out, "rockchip,rk3576-cru", 0x27200000);
    uint32_t cruph = cru >= 0 ? fdt_get_phandle(out, cru) : 0;
    CHECK(cruph != 0, "%s: no CRU phandle", name);

    static const uint32_t clocks[] = { ACLK_VOP, HCLK_VOP, DCLK_VP0, DCLK_VP1, DCLK_VP2, PCLK_VOP_ROOT,
                                       PCLK_DSIHOST0, CLK_DSIHOST0, PCLK_MIPI_DCPHY, CLK_PHY_REF_SRC,
                                       CLK_PWM2, PCLK_PWM2 };
    for (size_t i = 0; i < ARRAY_SIZE(clocks); i++) {
        char path[64];
        snprintf(path, sizeof(path), "/clk-cru-%u-keep-alive-reg", clocks[i]);
        int n = fdt_path_offset(out, path);
        int len;
        const fdt32_t *c = n >= 0 ? fdt_getprop(out, n, "clocks", &len) : NULL;
        CHECK(c && len == 8 && fdt32_to_cpu(c[0]) == cruph && fdt32_to_cpu(c[1]) == clocks[i],
              "%s: %s missing or wrong", name, path);
        const char *compat = n >= 0 ? fdt_getprop(out, n, "compatible", NULL) : NULL;
        CHECK(compat && !strcmp(compat, "regulator-fixed-clock"), "%s: %s compatible", name, path);
        CHECK(n >= 0 && fdt_getprop(out, n, "regulator-always-on", NULL), "%s: %s not always-on", name, path);
    }

    if (cfg->UsbAVbusAlwaysOn) {
        static const char *vbus[] = { "/regulator-vcc-5v0-usb2-host", "/regulator-vcc-5v0-usb3-host" };
        for (size_t i = 0; i < ARRAY_SIZE(vbus); i++) {
            int n = fdt_path_offset(out, vbus[i]);
            CHECK(n < 0 || (fdt_getprop(out, n, "regulator-always-on", NULL) &&
                            fdt_getprop(out, n, "regulator-boot-on", NULL)), "%s: %s not kept on", name, vbus[i]);
        }
    }

    int chosen = fdt_path_offset(out, "/chosen");
    CHECK(chosen >= 0, "%s: no /chosen", name);
    int len;
    const char *bootargs = fdt_getprop(out, chosen, "bootargs", &len);
    const char *inargs = fdt_path_offset(in, "/chosen") >= 0 ?
                         fdt_getprop(in, fdt_path_offset(in, "/chosen"), "bootargs", NULL) : NULL;
    CHECK(bootargs && (inargs ? !strcmp(bootargs, inargs) : strstr(bootargs, "console=ttyS0,1500000n8") != NULL),
          "%s: bootargs", name);

    if (cfg->HaveFramebuffer) {
        char fbname[48];
        snprintf(fbname, sizeof(fbname), "/chosen/framebuffer@%lx", (unsigned long)cfg->FramebufferBase);
        int fb = fdt_path_offset(out, fbname);
        CHECK(fb >= 0, "%s: no %s", name, fbname);
        if (fb >= 0) {
            const fdt32_t *reg = fdt_getprop(out, fb, "reg", &len);
            uint64_t size = (uint64_t)cfg->FramebufferStride * cfg->FramebufferHeight;
            CHECK(reg && len == 16 &&
                  (((uint64_t)fdt32_to_cpu(reg[0]) << 32) | fdt32_to_cpu(reg[1])) == cfg->FramebufferBase &&
                  (((uint64_t)fdt32_to_cpu(reg[2]) << 32) | fdt32_to_cpu(reg[3])) == size,
                  "%s: framebuffer reg", name);
            const fdt32_t *w = fdt_getprop(out, fb, "width", NULL);
            const fdt32_t *h = fdt_getprop(out, fb, "height", NULL);
            const fdt32_t *s = fdt_getprop(out, fb, "stride", NULL);
            const char *fmt = fdt_getprop(out, fb, "format", NULL);
            const char *compat = fdt_getprop(out, fb, "compatible", NULL);
            CHECK(w && h && s && fdt32_to_cpu(*w) == cfg->FramebufferWidth &&
                  fdt32_to_cpu(*h) == cfg->FramebufferHeight && fdt32_to_cpu(*s) == cfg->FramebufferStride,
                  "%s: framebuffer geometry", name);
            CHECK(fmt && !strcmp(fmt, "x8r8g8b8"), "%s: framebuffer format", name);
            CHECK(compat && !strcmp(compat, "simple-framebuffer"), "%s: framebuffer compatible", name);
            /* simplefb/simpledrm hold the clocks: the same list as the keep-alive nodes */
            const fdt32_t *fc = fdt_getprop(out, fb, "clocks", &len);
            int fcok = cfg->ForceGop && fc && len == (int)(2 * ARRAY_SIZE(mForceGopCruClocks) * sizeof(fdt32_t));
            for (size_t i = 0; fcok && i < ARRAY_SIZE(mForceGopCruClocks); i++)
                fcok = fdt32_to_cpu(fc[2 * i]) == cruph && fdt32_to_cpu(fc[2 * i + 1]) == mForceGopCruClocks[i];
            CHECK(fcok, "%s: framebuffer clocks", name);
            CHECK(!fdt_getprop(out, fb, "power-domains", NULL), "%s: framebuffer power-domains", name);
            CHECK(fdt_address_cells(out, chosen) == 2 && fdt_size_cells(out, chosen) == 2 &&
                  fdt_getprop(out, chosen, "ranges", NULL), "%s: /chosen cells", name);
        }
    }
}

static void check_native(const char *name, const void *in, const void *out)
{
    CHECK(fdt_check_full(out, fdt_totalsize(out)) == 0, "%s: result fails fdt_check_full", name);
    for (size_t i = 0; i < ARRAY_SIZE(display_nodes); i++) {
        int a = by_compat(in, display_nodes[i].compat, display_nodes[i].addr);
        int b = by_compat(out, display_nodes[i].compat, display_nodes[i].addr);
        if (a < 0)
            continue;
        CHECK(b >= 0 && !strcmp(status_of(in, a), status_of(out, b)), "%s: %s status changed without force GOP",
              name, display_nodes[i].compat);
    }
    int usb_in = by_compat(in, "rockchip,rk3576-dwc3", 0x23000000);
    int usb = by_compat(out, "rockchip,rk3576-dwc3", 0x23000000);
    CHECK(usb >= 0 && (fdt_getprop(in, usb_in, "power-domains", NULL) != NULL) ==
                      (fdt_getprop(out, usb, "power-domains", NULL) != NULL),
          "%s: usb@23000000 power-domains changed without force GOP", name);
    CHECK(fdt_path_offset(out, "/clk-cru-" FDT_FIXUP_XS(ACLK_VOP) "-keep-alive-reg") < 0 ||
          fdt_path_offset(in, "/clk-cru-" FDT_FIXUP_XS(ACLK_VOP) "-keep-alive-reg") >= 0,
          "%s: clock holds without force GOP", name);
    int chosen = fdt_path_offset(out, "/chosen");
    int fb = -1;
    if (chosen >= 0)
        fdt_for_each_subnode(fb, out, chosen)
            if (!strncmp(fdt_get_name(out, fb, NULL), "framebuffer@", 12))
                break;
    CHECK(fb < 0 || fdt_path_offset(in, "/chosen") >= 0, "%s: framebuffer without force GOP", name);
}

static void check_dsi(const char *name, const void *out, const FDT_PLATFORM_FIXUP_CONFIG *cfg)
{
    int panel;
    int dsi = FdtFindDsiWithPanel(out, &panel);
    if (dsi < 0)
        return;
    int want_dsi = cfg->DsiAttached && !cfg->ForceGop;
    CHECK(!strcmp(status_of(out, dsi), want_dsi ? "okay" : "disabled"), "%s: DSI host %s", name, status_of(out, dsi));
    uint32_t bl = FdtGetFirstPhandle(out, panel, "backlight");
    if (bl) {
        int n = fdt_node_offset_by_phandle(out, bl);
        int want_bl = cfg->DsiAttached && (!cfg->ForceGop || cfg->DsiBacklightPercent);
        CHECK(n >= 0 && !strcmp(status_of(out, n), want_bl ? "okay" : "disabled"), "%s: backlight %s", name,
              n >= 0 ? status_of(out, n) : "missing");
    }
}

/* Run the protocol on one tree with one setting, the way stubble does. */
static void run(const char *name, const void *orig, size_t origlen, const FDT_PLATFORM_FIXUP_CONFIG *cfg)
{
    /* 1. a buffer of exactly the tree: too small when anything is added, and untouched */
    size_t size = fdt_totalsize(orig);
    void *buf = dup_into(orig, origlen, size);
    int ret = fixup(buf, &size, cfg);
    if (ret == -FDT_ERR_NOSPACE) {
        CHECK(size > fdt_totalsize(orig), "%s: asked for %zu, has %u", name, size, fdt_totalsize(orig));
        CHECK(!memcmp(buf, orig, fdt_totalsize(orig)), "%s: buffer changed on BUFFER_TOO_SMALL", name);
        free(buf);
        /* 2. retry with what it asked for */
        buf = dup_into(orig, origlen, size);
        ret = fixup(buf, &size, cfg);
    }
    CHECK(ret == 0, "%s: fixup returned %s", name, fdt_strerror(ret));
    if (ret != 0) {
        free(buf);
        return;
    }
    CHECK(fdt_totalsize(buf) == size, "%s: total size %u, buffer %zu", name, fdt_totalsize(buf), size);

    if (cfg->ForceGop)
        check_force_gop(name, orig, buf, cfg);
    else
        check_native(name, orig, buf);
    check_dsi(name, buf, cfg);

    /* 3. idempotent: a second run, with room to spare, gives the same tree */
    size_t size2 = size + 0x10000;
    void *buf2 = dup_into(buf, size, size2);
    ret = fixup(buf2, &size2, cfg);
    CHECK(ret == 0, "%s: second run returned %s", name, fdt_strerror(ret));
    void *a = dup_into(buf, size, size), *b = dup_into(buf2, size2, size2);
    fdt_pack(a);
    fdt_pack(b);
    CHECK(fdt_totalsize(a) == fdt_totalsize(b) && !memcmp(a, b, fdt_totalsize(a)),
          "%s: second run changed the tree (%u vs %u bytes)", name, fdt_totalsize(a), fdt_totalsize(b));
    free(a);
    free(b);
    free(buf2);
    free(buf);
}

/* The same tree with the display nodes renamed: found by compatible and address. */
static void *renamed(const void *orig, size_t *len)
{
    static const char *paths[] = {
        "/soc/vop@27d00000", "/soc/iommu@27d07e00", "/soc/hdmi@27da0000", "/soc/hdmiphy@2b000000",
        "/display-subsystem", "/soc/clock-controller@27200000", "/soc/usb@23000000",
        "/soc/spi@2a340000", "/soc/ufshc@2a2d0000",
        "/soc/power-management@27380000/power-controller/power-domain@" FDT_FIXUP_XS(RK3576_PD_VOP),
    };
    size_t size = fdt_totalsize(orig) + 4096;
    void *t = malloc(size);
    fdt_open_into(orig, t, size);
    for (size_t i = 0; i < ARRAY_SIZE(paths); i++) {
        int n = fdt_path_offset(t, paths[i]);
        if (n < 0)
            continue;
        char name[64];
        snprintf(name, sizeof(name), "renamed-%zu", i);
        fdt_set_name(t, n, name);
        CHECK(fdt_path_offset(t, paths[i]) < 0, "rename %s", paths[i]);
    }
    fdt_pack(t);
    *len = fdt_totalsize(t);
    return t;
}

struct region { uint64_t base, size; bool nomap; };
static struct region regions[16];
static unsigned nregions;

static void record(VOID *ctx, UINT64 base, UINT64 size, BOOLEAN nomap)
{
    (void)ctx;
    if (nregions < ARRAY_SIZE(regions))
        regions[nregions++] = (struct region){ base, size, nomap };
}

static bool has_region(uint64_t base, uint64_t size, bool nomap)
{
    for (unsigned i = 0; i < nregions; i++)
        if (regions[i].base == base && regions[i].size == size && regions[i].nomap == nomap)
            return true;
    return false;
}

static void test_reserved(const void *orig)
{
    size_t size = fdt_totalsize(orig) + 4096;
    void *t = malloc(size);
    fdt_open_into(orig, t, size);
    fdt_add_mem_rsv(t, 0x40000000, 0x200000);
    int rm = fdt_add_subnode(t, 0, "reserved-memory");
    fdt_setprop_u32(t, rm, "#address-cells", 2);
    fdt_setprop_u32(t, rm, "#size-cells", 2);
    fdt_setprop_empty(t, rm, "ranges");
    int a = fdt_add_subnode(t, rm, "ramoops@110000000");
    fdt32_t reg[4] = { cpu_to_fdt32(1), cpu_to_fdt32(0x10000000), 0, cpu_to_fdt32(0xf0000) };
    fdt_setprop(t, a, "reg", reg, sizeof(reg));
    int b = fdt_add_subnode(t, rm, "secure@8000000");
    fdt32_t reg2[4] = { 0, cpu_to_fdt32(0x48000000), 0, cpu_to_fdt32(0x1000) };
    fdt_setprop(t, b, "reg", reg2, sizeof(reg2));
    fdt_setprop_empty(t, b, "no-map");
    int c = fdt_add_subnode(t, rm, "linux,cma");
    fdt32_t sz[2] = { 0, cpu_to_fdt32(0x2000000) };
    fdt_setprop(t, c, "size", sz, sizeof(sz));

    nregions = 0;
    UINTN n = FdtPlatformForEachReservedRegion(t, record, NULL);
    CHECK(n == 3 && nregions == 3, "reserved: %lu regions", (unsigned long)n);
    CHECK(has_region(0x40000000, 0x200000, true), "reserved: memreserve");
    CHECK(has_region(0x110000000ULL, 0xf0000, false), "reserved: ramoops");
    CHECK(has_region(0x48000000, 0x1000, true), "reserved: no-map");

    nregions = 0;
    CHECK(FdtPlatformForEachReservedRegion(orig, record, NULL) == (UINTN)fdt_num_mem_rsv(orig) ||
          fdt_path_offset(orig, "/reserved-memory") >= 0, "reserved: plain tree");
    free(t);
}

static void test_bad_input(const void *orig)
{
    FDT_PLATFORM_FIXUP_CONFIG cfg = { .ForceGop = true };
    unsigned char junk[4096];
    memset(junk, 0x5a, sizeof(junk));
    size_t size = sizeof(junk);
    void *work = malloc(sizeof(junk) + FDT_FIXUP_HEADROOM);
    UINTN needed;
    CHECK(FdtPlatformFixupInto(junk, size, &cfg, work, sizeof(junk) + FDT_FIXUP_HEADROOM, &needed) < 0,
          "junk accepted");
    free(work);

    /* header says larger than the buffer */
    size = fdt_totalsize(orig) - 1;
    void *buf = dup_into(orig, fdt_totalsize(orig), fdt_totalsize(orig));
    CHECK(fixup(buf, &size, &cfg) < 0, "short buffer accepted");
    CHECK(!memcmp(buf, orig, fdt_totalsize(orig)), "short buffer changed");
    free(buf);

    /* scratch too small for the headroom */
    buf = dup_into(orig, fdt_totalsize(orig), fdt_totalsize(orig) * 2);
    work = malloc(fdt_totalsize(orig));
    CHECK(FdtPlatformFixupInto(buf, fdt_totalsize(orig) * 2, &cfg, work, fdt_totalsize(orig), &needed) < 0,
          "small scratch accepted");
    CHECK(!memcmp(buf, orig, fdt_totalsize(orig)), "small scratch changed the tree");
    free(work);
    free(buf);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s tree.dtb...\n", argv[0]);
        return 2;
    }

    FDT_PLATFORM_FIXUP_CONFIG gop = {
        .ForceGop = true, .HaveFramebuffer = true, .FramebufferBase = 0xf7c00000,
        .FramebufferWidth = 1920, .FramebufferHeight = 1080, .FramebufferStride = 7680,
        .DefaultBrightness = 80,
    };
    FDT_PLATFORM_FIXUP_CONFIG gop_dsi = {
        .ForceGop = true, .HaveFramebuffer = true, .FramebufferBase = 0x1f7a00000ULL,
        .FramebufferWidth = 800, .FramebufferHeight = 1280, .FramebufferStride = 3200,
        .HaveDsiPanel = true, .DsiAttached = true, .DsiBacklightPercent = 60, .DefaultBrightness = 80,
        .UsbAVbusAlwaysOn = true,
    };
    FDT_PLATFORM_FIXUP_CONFIG native = {
        .HaveFramebuffer = true, .FramebufferBase = 0xf7c00000,
        .FramebufferWidth = 1920, .FramebufferHeight = 1080, .FramebufferStride = 7680,
        .HaveDsiPanel = true, .DsiAttached = false, .DefaultBrightness = 80,
    };

    for (int i = 1; i < argc; i++) {
        size_t len;
        void *dtb = load(argv[i], &len);
        CHECK(fdt_check_full(dtb, len) == 0, "%s: not a valid tree", argv[i]);
        char name[512];
        int before = fails;

        snprintf(name, sizeof(name), "%s [force GOP]", argv[i]);
        run(name, dtb, len, &gop);
        snprintf(name, sizeof(name), "%s [force GOP, DSI lit]", argv[i]);
        run(name, dtb, len, &gop_dsi);
        snprintf(name, sizeof(name), "%s [native]", argv[i]);
        run(name, dtb, len, &native);

        size_t rlen;
        void *r = renamed(dtb, &rlen);
        snprintf(name, sizeof(name), "%s [renamed nodes, force GOP]", argv[i]);
        run(name, r, rlen, &gop);
        free(r);

        test_reserved(dtb);
        test_bad_input(dtb);

        printf("%-4s %s\n", fails == before ? "ok" : "FAIL", argv[i]);
        free(dtb);
    }

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

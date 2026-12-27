// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * ArmbianPlan.h: with an Armbian on two or three drives the list has one entry
 * each, and U-Boot is told to look at that drive only.  "start" below does
 * what U-Boot's bootflow scan does with the command, so that a wrong system
 * shows here and not on a board.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ArmbianPlan.h"

static int fails, checks;

#define CHECK(ok, what) do { checks++; if (!(ok)) { fails++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

#define SD    AP_DRIVE_SD
#define EMMC  AP_DRIVE_EMMC
#define NVME  AP_DRIVE_NVME
#define USB   AP_DRIVE_USB

#define RK3588_SD    0xfe2c0000ull
#define RK3588_EMMC  0xfe2e0000ull
#define RK3576_SD    0x2a310000ull
#define RK3576_EMMC  0x2a330000ull

/* TaishanPi 4M with Armbian's U-Boot; TaishanPi 3M and CM5-IO; ROCK 4D. */
static const AP_MMC SdIs0 = { 0, 1 }, SdIs1 = { 1, 0 }, OnlySd0 = { 0, AP_MMC_UNKNOWN };
static const AP_MMC None = { AP_MMC_UNKNOWN, AP_MMC_UNKNOWN };

/* A device tree with these properties in /aliases. */
static unsigned char fdt[1024];
static unsigned at, stringsLen;
static char strings[128];

static void be(unsigned char *p, unsigned v)
{
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}

static void word(unsigned v)
{
    be(fdt + at, v);
    at += 4;
}

static void bytes(const void *d, unsigned n)
{
    memcpy(fdt + at, d, n);
    at += n;
    while (at & 3)
        fdt[at++] = 0;
}

static void prop(const char *name, const char *value)
{
    word(3);
    word(strlen(value) + 1);
    word(stringsLen);
    strcpy(strings + stringsLen, name);
    stringsLen += strlen(name) + 1;
    bytes(value, strlen(value) + 1);
}

static void node(const char *name)
{
    word(1);
    bytes(name, strlen(name) + 1);
}

static unsigned tree(const char *mmc0, const char *mmc1)
{
    unsigned start = 56, end;

    memset(fdt, 0, sizeof(fdt));
    stringsLen = 0;
    at = start;
    node("");
    prop("mmc2", "/not@fe2c0000");          /* outside /aliases */
    node("chosen");
    prop("mmc3", "/not@fe2c0000");
    word(2);
    node("aliases");
    word(4);
    prop("serial2", "/serial@feb50000");
    if (mmc0)
        prop("mmc0", mmc0);
    if (mmc1)
        prop("mmc1", mmc1);
    word(2);
    word(2);
    word(9);
    end = at;
    memcpy(fdt + end, strings, stringsLen);
    be(fdt, 0xd00dfeed);
    be(fdt + 4, end + stringsLen);
    be(fdt + 8, start);
    be(fdt + 12, end);
    be(fdt + 32, stringsLen);
    be(fdt + 36, end - start);
    return end + stringsLen;
}

static AP_MMC numbers(unsigned size, unsigned long long sd, unsigned long long emmc)
{
    unsigned char *copy = malloc(size ? size : 1);
    AP_MMC mmc;

    memcpy(copy, fdt, size);
    ApMmcFromFdt(copy, size, sd, emmc, &mmc);
    free(copy);
    return mmc;
}

static void fdt_tests(void)
{
    unsigned size, i;
    AP_MMC m;

    size = tree("/mmc@fe2c0000", "/mmc@fe2e0000");
    m = numbers(size, RK3588_SD, RK3588_EMMC);
    CHECK(m.Sd == 0 && m.Emmc == 1, "Armbian's U-Boot for the 4M");
    size = tree("/mmc@fe2e0000", "/mmc@fe2c0000");
    m = numbers(size, RK3588_SD, RK3588_EMMC);
    CHECK(m.Sd == 1 && m.Emmc == 0, "another U-Boot for the 4M");
    size = tree("/soc/mmc@2a330000", "/soc/mmc@2a310000");
    m = numbers(size, RK3576_SD, RK3576_EMMC);
    CHECK(m.Sd == 1 && m.Emmc == 0, "TaishanPi 3M, below /soc");
    size = tree("/soc/mmc@2a310000", NULL);
    m = numbers(size, RK3576_SD, RK3576_EMMC);
    CHECK(m.Sd == 0 && m.Emmc == AP_MMC_UNKNOWN, "ROCK 4D: one alias");
    size = tree(NULL, NULL);
    m = numbers(size, RK3576_SD, RK3576_EMMC);
    CHECK(m.Sd == AP_MMC_UNKNOWN && m.Emmc == AP_MMC_UNKNOWN, "no alias; those outside /aliases do not count");
    size = tree("/mmc", "mmc@zz");
    m = numbers(size, RK3588_SD, RK3588_EMMC);
    CHECK(m.Sd == AP_MMC_UNKNOWN && m.Emmc == AP_MMC_UNKNOWN, "no address");
    CHECK(ApUnitAddress((ap_u8 *)"/a@12/mmc", 10) == 0, "the address of a parent");
    CHECK(ApUnitAddress((ap_u8 *)"/mmc@12", 7) == 0, "no NUL");
    CHECK(ApUnitAddress((ap_u8 *)"/m@11112222333344445", 21) == 0, "too long");

    /* Cut and damaged ones are read in a buffer of their size (ASan). */
    size = tree("/mmc@fe2c0000", "/mmc@fe2e0000");
    for (i = 0; i < size; i++)
        numbers(i, RK3588_SD, RK3588_EMMC);
    for (i = 0; i < size * 8 * 4; i++) {
        size = tree("/mmc@fe2c0000", "/mmc@fe2e0000");
        if (i < size * 8)
            fdt[i / 8] ^= 1 << (i % 8);
        else
            fdt[(i * 7) % size] = 0xff, fdt[(i * 13) % size] = i;
        numbers(size, RK3588_SD, RK3588_EMMC);
    }
    checks++;
}

/*
 * What "bootflow scan" starts: the first of boot_targets with a system in
 * Here (bit AP_DRIVE_*).  0: nothing, the board goes back to the firmware.
 */
static unsigned start(const char *cmd, const AP_MMC *real, unsigned here)
{
    char copy[256], *p, *t;

    CHECK(strlen(cmd) < sizeof(copy), "the length of the command");
    strcpy(copy, cmd);
    p = strstr(copy, "setenv boot_targets ");
    if (!p || !strstr(cmd, "; bootflow scan -lb; ") || strcmp(cmd + strlen(cmd) - 7, "; reset"))
        return ~0u;
    p += strlen("setenv boot_targets ");
    *strchr(p, ';') = 0;
    for (t = strtok(p, " "); t; t = strtok(NULL, " ")) {
        unsigned d = !strncmp(t, "mmc", 3) ? (t[3] - '0' == real->Sd ? SD : t[3] - '0' == real->Emmc ? EMMC : 0)
                     : !strcmp(t, "nvme") ? NVME : !strcmp(t, "scsi") ? AP_DRIVE_SATA : !strcmp(t, "usb") ? USB : 0;

        if (d && (here & (1u << d)))
            return d;
    }
    return 0;
}

static void command_tests(void)
{
    static const struct { const char *what; AP_MMC known, real; } B[] = {
        { "TaishanPi 4M",             { 0, 1 }, { 0, 1 } },
        { "TaishanPi 3M, CM5-IO",     { 1, 0 }, { 1, 0 } },
        { "only the SD card's alias", { 0, AP_MMC_UNKNOWN }, { 0, 2 } },
        { "only the eMMC's alias",    { AP_MMC_UNKNOWN, 1 }, { 2, 1 } },
    };
    unsigned b, d, here;
    char cmd[AP_COMMAND_SIZE], small[40];

    for (b = 0; b < sizeof(B) / sizeof(*B); b++) {
        for (d = SD; d < AP_DRIVE_MAX; d++) {
            CHECK(ApCommand(d, &B[b].known, cmd, sizeof(cmd)), B[b].what);
            /* Every set of drives with a system: this one, or none. */
            for (here = 0; here < 64; here += 2)
                CHECK(start(cmd, &B[b].real, here) == ((here & (1u << d)) ? d : 0), B[b].what);
        }
    }

    ApCommand(SD, &SdIs0, cmd, sizeof(cmd));
    CHECK(!strcmp(cmd, "setenv bootmeths script extlinux; setenv boot_targets mmc0; bootflow scan -lb; "
                       "echo No system to start on the SD card. Going back to the UEFI firmware.; sleep 5; reset"), cmd);
    CHECK(!ApCommand(AP_DRIVE_ANY, &SdIs0, cmd, sizeof(cmd)) && !cmd[0], "no drive");
    CHECK(!ApCommand(9, &SdIs0, cmd, sizeof(cmd)) && !cmd[0], "a drive that does not exist");
    CHECK(!ApCommand(SD, &None, cmd, sizeof(cmd)) && !cmd[0], "the numbers are not known");
    CHECK(ApCommand(NVME, &None, cmd, sizeof(cmd)), "NVMe needs no number");
    CHECK(!ApCommand(SD, &SdIs0, small, sizeof(small)) && !small[0], "no room: nothing, not half a command");
}

static void entry_tests(void)
{
    ap_u8 e[AP_DRIVE_MAX];
    ap_u32 n;

    /* One Armbian */
    n = ApEntries((ap_u8[]){ SD }, (ap_u8[]){ 1 }, 1, 1, &SdIs0, e);
    CHECK(n == 1 && e[0] == SD, "one");
    n = ApEntries((ap_u8[]){ EMMC }, (ap_u8[]){ 0 }, 1, 1, &SdIs0, e);
    CHECK(n == 1 && e[0] == EMMC, "one that U-Boot may start");
    CHECK(ApEntries(NULL, NULL, 0, 1, &SdIs0, e) == 0, "none");

    /* Two and three: the user's board of 2026-12-27, and with an NVMe one */
    n = ApEntries((ap_u8[]){ EMMC, SD }, (ap_u8[]){ 1, 1 }, 2, 1, &SdIs0, e);
    CHECK(n == 2 && e[0] == EMMC && e[1] == SD, "two");
    n = ApEntries((ap_u8[]){ SD, EMMC, NVME }, (ap_u8[]){ 1, 1, 1 }, 3, 1, &SdIs1, e);
    CHECK(n == 3 && e[0] == SD && e[1] == EMMC && e[2] == NVME, "three");
    n = ApEntries((ap_u8[]){ SD, NVME, USB }, (ap_u8[]){ 1, 0, 1 }, 3, 1, &OnlySd0, e);
    CHECK(n == 2 && e[0] == SD && e[1] == USB, "a data disk is not one of them");
    n = ApEntries((ap_u8[]){ SD, NVME }, (ap_u8[]){ 0, 0 }, 2, 1, &SdIs0, e);
    CHECK(n == 2, "both may be one");
    n = ApEntries((ap_u8[]){ AP_DRIVE_ANY, SD }, (ap_u8[]){ 1, 1 }, 2, 1, &SdIs0, e);
    CHECK(n == 1 && e[0] == SD, "a drive nobody can name");

    /* An SPL without commands: one entry, as before */
    n = ApEntries((ap_u8[]){ EMMC, SD }, (ap_u8[]){ 1, 1 }, 2, 0, &SdIs0, e);
    CHECK(n == 1 && e[0] == AP_DRIVE_ANY, "an old SPL");
    n = ApEntries((ap_u8[]){ EMMC, SD, NVME }, (ap_u8[]){ 1, 1, 1 }, 3, 1, &None, e);
    CHECK(n == 1 && e[0] == AP_DRIVE_ANY, "a U-Boot without the aliases");
    n = ApEntries((ap_u8[]){ NVME, USB }, (ap_u8[]){ 1, 1 }, 2, 1, &None, e);
    CHECK(n == 2, "which NVMe and USB do not need");
}

static void order_tests(void)
{
    CHECK(ApRank(EMMC, &SdIs0) < ApRank(SD, &SdIs0), "4M: the eMMC first");
    CHECK(ApRank(SD, &SdIs1) < ApRank(EMMC, &SdIs1), "3M: the SD card first");
    CHECK(ApRank(EMMC, &OnlySd0) < ApRank(SD, &OnlySd0), "the SD card is mmc0");
    CHECK(ApRank(SD, &None) < ApRank(EMMC, &None), "not known: as before");
    CHECK(ApRank(NVME, &SdIs0) == NVME && ApRank(USB, &SdIs0) == USB, "the others behind");
}

static void default_tests(void)
{
    ap_u8 two[] = { EMMC, SD }, sd[] = { SD }, any[] = { AP_DRIVE_ANY };

    CHECK(ApDefault(SD, two, 2) == 1 && ApDefault(EMMC, two, 2) == 0, "the stored one");
    CHECK(ApDefault(AP_DRIVE_ANY, two, 2) == 0, "stored by an older firmware: what U-Boot started");
    CHECK(ApDefault(AP_DRIVE_ANY, sd, 1) == 0, "the same with one");
    CHECK(ApDefault(EMMC, sd, 1) == 1, "its drive is gone: not the other one");
    CHECK(ApDefault(SD, any, 1) == 0, "an old SPL");
    CHECK(ApDefault(SD, NULL, 0) == 0 && ApDefault(AP_DRIVE_ANY, NULL, 0) == 0, "none here");
}

static void assign_tests(void)
{
    ap_u32 use[8];
    ap_u8 made[AP_DRIVE_MAX], two[] = { EMMC, SD }, sd[] = { SD }, any[] = { AP_DRIVE_ANY };

    ApAssign((ap_u8[]){ AP_DRIVE_ANY }, 1, two, 2, use, made);
    CHECK(use[0] == 0 && made[0] && !made[1], "the option of an older firmware is kept, one is added");
    ApAssign((ap_u8[]){ SD }, 1, two, 2, use, made);
    CHECK(use[0] == 1 && !made[0] && made[1], "its own drive first");
    ApAssign((ap_u8[]){ EMMC, SD }, 2, sd, 1, use, made);
    CHECK(use[0] == AP_UNUSED && use[1] == 0, "a card taken out");
    ApAssign((ap_u8[]){ SD, SD }, 2, two, 2, use, made);
    CHECK(use[0] == 1 && use[1] == 0, "two of one drive");
    ApAssign((ap_u8[]){ EMMC, SD }, 2, any, 1, use, made);
    CHECK(use[0] == 0 && use[1] == AP_UNUSED, "back to an old SPL");
    ApAssign((ap_u8[]){ EMMC, SD }, 2, NULL, 0, use, made);
    CHECK(use[0] == AP_UNUSED && use[1] == AP_UNUSED, "none is left");
}

int main(void)
{
    fdt_tests();
    command_tests();
    entry_tests();
    order_tests();
    default_tests();
    assign_tests();
    printf("%d of %d checks failed\n", fails, checks);
    return fails != 0;
}

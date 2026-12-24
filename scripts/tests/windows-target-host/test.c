// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * WbpDpIsWindows: "Armbian (U-Boot)" does not become the only system while the
 * remembered default is a Windows whose drive is away.  Paths come from a
 * variable, so cut and broken ones are read in a buffer of their exact size.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WindowsBootPlan.h"

static int fails, checks;
static unsigned char dp[512];
static unsigned int len;

static void node(int type, int sub, const void *data, unsigned int n)
{
    dp[len] = type;
    dp[len + 1] = sub;
    dp[len + 2] = (n + 4) & 0xff;
    dp[len + 3] = (n + 4) >> 8;
    if (n)
        memcpy(dp + len + 4, data, n);
    len += n + 4;
}

static void hd(void)
{
    unsigned char d[38] = { 1 };

    memset(d + 20, 0x5a, 16);
    d[36] = d[37] = 2;
    node(4, 1, d, sizeof(d));
}

static void file(const char *name, int nul)
{
    unsigned char d[256];
    unsigned int i, n = strlen(name) + (nul ? 1 : 0);

    for (i = 0; i < n; i++)
        d[2 * i] = name[i], d[2 * i + 1] = 0;
    node(4, 4, d, 2 * n);
}

static int is_windows(unsigned int size)
{
    unsigned char *copy = malloc(size ? size : 1);
    int r;

    memcpy(copy, dp, size);
    r = WbpDpIsWindows(copy, size);
    free(copy);
    return r;
}

static void expect(const char *what, int want)
{
    unsigned int cut;

    node(0x7f, 0xff, 0, 0);
    checks++;
    if (is_windows(len) != want) {
        fails++;
        printf("FAIL %s: expected %d\n", what, want);
    }
    for (cut = 0; cut < len; cut++) {
        checks++;
        if (is_windows(cut)) {
            fails++;
            printf("FAIL %s, cut to %u bytes\n", what, cut);
        }
    }
    len = 0;
}

#define BOOTMGR "\\EFI\\Microsoft\\Boot\\bootmgfw.efi"

int main(void)
{
    unsigned char pci[2] = { 0 };

    hd(), file(BOOTMGR, 1), expect("Windows", 1);
    hd(), file("\\efi\\MICROSOFT\\boot\\BOOTMGFW.EFI", 1), expect("other case", 1);
    hd(), file(BOOTMGR, 0), expect("no NUL", 1);
    node(1, 1, pci, 2), hd(), file(BOOTMGR, 1), expect("full path", 1);

    hd(), file("\\EFI\\BOOT\\BOOTAA64.EFI", 1), expect("the fallback loader", 0);
    hd(), file("\\EFI\\debian\\grubaa64.efi", 1), expect("Linux", 0);
    hd(), file(BOOTMGR ".bak", 1), expect("a longer name", 0);
    hd(), file("\\EFI\\Microsoft\\Boot\\bootmgfw.ef", 1), expect("a shorter name", 0);
    hd(), expect("a partition without a file", 0);
    file(BOOTMGR, 1), expect("no partition", 0);
    node(1, 1, pci, 2), expect("no disk", 0);
    expect("empty", 0);

    printf("windows-target-host: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
    return fails != 0;
}

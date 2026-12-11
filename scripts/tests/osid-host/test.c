// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Silicon/Rockchip/Drivers/ExitBootServicesHookDxe/PeIdentify.h on the host.
 *
 * "Memory" is one buffer, malloc'd at exactly its size, so AddressSanitizer
 * sees any read outside it: the scan and the header parser must never read
 * below Lower or at/above Upper.  Checked:
 *
 *  - a plain arm64 kernel Image (vmlinuz) found from a return address deep
 *    inside it, and identified as Linux;
 *  - stubble: the kernel's sections copied with no header in front; the
 *    scan finds nothing up to the lower bound (no fault), and the stub's own
 *    image, with a .linux section, is Linux;
 *  - winload (CodeView RSDS "...\\winload.pdb") is Windows, an image without
 *    it (GRUB) Unknown;
 *  - the lower bound and PE_ID_MAX_SCAN are honoured;
 *  - stray "MZ" pages with e_lfanew, NumberOfSections, SizeOfImage, debug
 *    directory and CodeView pointers aimed past the end of memory, a header
 *    on the last page, and 20000 random fills: never a read outside, and
 *    never a non-Unknown answer for random bytes without a planted header.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t   UINT8;
typedef uint32_t  UINT32;
typedef uint64_t  UINT64;
typedef uint64_t  UINTN;
typedef char      CHAR8;
typedef bool      BOOLEAN;
#define STATIC  static
#define CONST   const
#define IN
#define OUT
#define TRUE    true
#define FALSE   false

#include "../../../Silicon/Rockchip/Drivers/ExitBootServicesHookDxe/PeIdentify.h"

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

#define PAGE  PE_ID_PAGE_SIZE

static uint8_t *mem;
static size_t memsize;

static uint64_t A(size_t off) { return (uint64_t)(uintptr_t)(mem + off); }
static uint64_t LO(void) { return A(0); }
static uint64_t HI(void) { return A(0) + memsize; }

static void put16(size_t off, unsigned v) { mem[off] = v; mem[off + 1] = v >> 8; }
static void put32(size_t off, uint32_t v) { for (int i = 0; i < 4; i++) mem[off + i] = v >> (8 * i); }

/*
 * A PE32+ image at off: arm64 kernel layout (e_lfanew 0x40), the given
 * sections, optional "ARM\x64" magic and an optional CodeView PDB name.
 */
static void make_pe(size_t off, uint32_t size_of_image, bool kernel_magic,
                    const char **sections, int nsec, const char *pdb)
{
    const uint32_t nt = 0x40, opt = nt + 24, optsize = 240, sect = opt + optsize;
    memset(mem + off, 0, 0x400);
    put16(off, 0x5a4d);
    put32(off + 0x3c, nt);
    if (kernel_magic)
        put32(off + 0x38, PE_ID_LINUX_ARM64_MAGIC);
    put32(off + nt, 0x00004550);
    put16(off + nt + 4, 0xaa64);
    put16(off + nt + 6, nsec);
    put16(off + nt + 20, optsize);
    put16(off + opt, 0x20b);
    put32(off + opt + 56, size_of_image);
    put32(off + opt + 108, 16);                 /* NumberOfRvaAndSizes */
    for (int i = 0; i < nsec; i++) {
        memset(mem + off + sect + 40 * i, 0, 40);
        memcpy(mem + off + sect + 40 * i, sections[i], strnlen(sections[i], 8));
    }
    if (pdb) {
        uint32_t dbg = 0x800, cv = 0x900;
        put32(off + opt + 112 + 6 * 8, dbg);    /* DataDirectory[DEBUG] */
        put32(off + opt + 112 + 6 * 8 + 4, 28);
        memset(mem + off + dbg, 0, 28);
        put32(off + dbg + 12, 2);               /* CODEVIEW */
        put32(off + dbg + 16, 24 + strlen(pdb) + 1);
        put32(off + dbg + 20, cv);
        put32(off + cv, 0x53445352);            /* RSDS */
        memset(mem + off + cv + 4, 0x11, 20);
        strcpy((char *)mem + off + cv + 24, pdb);
    }
}

static void reset(size_t size)
{
    free(mem);
    memsize = size;
    if (posix_memalign((void **)&mem, PAGE, memsize)) exit(2);
    memset(mem, 0, memsize);
}

static void test_vmlinuz(void)
{
    reset(64 * PAGE);
    const char *s[] = { ".text", ".data" };
    make_pe(8 * PAGE, 40 * PAGE, true, s, 2, NULL);
    uint64_t base = PeIdFindImageBase(A(30 * PAGE + 0x123), LO(), HI());
    CHECK(base == A(8 * PAGE), "vmlinuz base %#lx", (unsigned long)(base - LO()));
    CHECK(PeIdIdentify(base, HI()) == PeIdLinux, "vmlinuz is Linux");
    /* also with the return address on the header page itself */
    CHECK(PeIdFindImageBase(A(8 * PAGE + 8), LO(), HI()) == A(8 * PAGE), "return address on the header page");
}

static void test_stubble(void)
{
    reset(64 * PAGE);
    /* stubble (with .linux) low, then the kernel's sections copied with no header */
    const char *stub[] = { ".text", ".sbat", ".linux", ".initrd", ".dtbauto" };
    make_pe(2 * PAGE, 10 * PAGE, false, stub, 5, NULL);
    memset(mem + 20 * PAGE, 0x90, 40 * PAGE);   /* "kernel code", no MZ anywhere */
    mem[20 * PAGE] = 0;
    /* the stub is outside the scan range [20 pages, end) */
    uint64_t base = PeIdFindImageBase(A(50 * PAGE + 0x40), A(20 * PAGE), HI());
    CHECK(base == 0, "stubble: scan stopped at the lower bound (%#lx)", (unsigned long)base);
    CHECK(PeIdIdentify(A(2 * PAGE), A(12 * PAGE)) == PeIdLinux, "stubble image is Linux by .linux");
    /* with the stub in range the scan finds it, and it is still Linux */
    base = PeIdFindImageBase(A(50 * PAGE + 0x40), LO(), HI());
    CHECK(base == A(2 * PAGE) && PeIdIdentify(base, HI()) == PeIdLinux, "stubble reached by the scan");
    /* ".linux" must be the whole name */
    const char *notlinux[] = { ".linuxx", ".linu" };
    make_pe(2 * PAGE, 10 * PAGE, false, notlinux, 2, NULL);
    CHECK(PeIdIdentify(A(2 * PAGE), A(12 * PAGE)) == PeIdUnknown, ".linuxx/.linu are not .linux");
    const char *eight[] = { ".linux" };
    make_pe(2 * PAGE, 10 * PAGE, false, eight, 1, NULL);
    CHECK(PeIdIdentify(A(2 * PAGE), A(12 * PAGE)) == PeIdLinux, ".linux alone");
}

static void test_windows_grub(void)
{
    reset(64 * PAGE);
    const char *s[] = { ".text", ".rdata", ".data" };
    make_pe(4 * PAGE, 30 * PAGE, false, s, 3, "D:\\os\\obj\\arm64fre\\minkernel\\boot\\winload.pdb");
    uint64_t base = PeIdFindImageBase(A(20 * PAGE + 4), LO(), HI());
    CHECK(base == A(4 * PAGE) && PeIdIdentify(base, HI()) == PeIdWindows, "winload is Windows");
    make_pe(4 * PAGE, 30 * PAGE, false, s, 3, "bootmgfw.pdb");
    CHECK(PeIdIdentify(A(4 * PAGE), HI()) == PeIdUnknown, "bootmgfw is not winload");
    make_pe(4 * PAGE, 30 * PAGE, false, s, 3, "wwinload.pdb");
    CHECK(PeIdIdentify(A(4 * PAGE), HI()) == PeIdWindows, "overlapping match");
    make_pe(4 * PAGE, 30 * PAGE, false, s, 3, NULL);
    CHECK(PeIdIdentify(A(4 * PAGE), HI()) == PeIdUnknown, "GRUB-like PE is Unknown");
}

static void test_bounds(void)
{
    reset(64 * PAGE);
    const char *s[] = { ".text" };
    make_pe(1 * PAGE, 4 * PAGE, true, s, 1, NULL);
    /* image below Lower: not found */
    CHECK(PeIdFindImageBase(A(40 * PAGE), A(10 * PAGE), HI()) == 0, "below Lower");
    /* Lower not page aligned: rounded up, the image at page 1 is below it */
    CHECK(PeIdFindImageBase(A(40 * PAGE), A(PAGE + 1), HI()) == 0, "unaligned Lower");
    CHECK(PeIdFindImageBase(A(40 * PAGE), A(PAGE), HI()) == A(PAGE), "Lower on the image");
    /* address outside the range */
    CHECK(PeIdFindImageBase(A(5), A(PAGE), HI()) == 0, "address below Lower");
    CHECK(PeIdFindImageBase(HI(), LO(), HI()) == 0, "address at Upper");
    /* header on the last page, NT header past Upper */
    size_t last = memsize - PAGE;
    memset(mem + last, 0, PAGE);
    put16(last, 0x5a4d);
    put32(last + 0x3c, PAGE - 2);               /* NT signature straddles Upper */
    CHECK(PeIdFindImageBase(A(last + 16), A(last), HI()) == 0, "NT header straddling Upper");
    put32(last + 0x3c, 0xffff0);
    CHECK(PeIdFindImageBase(A(last + 16), A(last), HI()) == 0, "e_lfanew past Upper");
}

static void test_max_scan(void)
{
    reset(PE_ID_MAX_SCAN + 4 * PAGE);
    const char *s[] = { ".text" };
    make_pe(0, 4 * PAGE, true, s, 1, NULL);
    CHECK(PeIdFindImageBase(A(PE_ID_MAX_SCAN), LO(), HI()) == A(0), "image exactly PE_ID_MAX_SCAN down");
    CHECK(PeIdFindImageBase(A(PE_ID_MAX_SCAN + 2 * PAGE), LO(), HI()) == 0, "image beyond PE_ID_MAX_SCAN");
}

static uint64_t rng = 88172645463325252ULL;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }

static void test_garbage(void)
{
    /* a good image whose pointers are all bent towards and past the end */
    reset(16 * PAGE);
    const char *s[] = { ".text", ".linux" };
    for (int i = 0; i < 2000; i++) {
        make_pe(0, 16 * PAGE, i & 1, s, 2, "winload.pdb");
        switch (i % 8) {
        case 0: put16(0x40 + 6, rnd()); break;                          /* NumberOfSections */
        case 1: put16(0x40 + 20, rnd()); break;                         /* SizeOfOptionalHeader */
        case 2: put32(0x40 + 24 + 56, rnd()); break;                    /* SizeOfImage */
        case 3: put32(0x40 + 24 + 112 + 48, rnd()); break;              /* debug dir RVA */
        case 4: put32(0x40 + 24 + 112 + 52, rnd()); break;              /* debug dir size */
        case 5: put32(0x800 + 20, rnd()); break;                        /* CodeView RVA */
        case 6: put32(0x800 + 16, rnd()); break;                        /* CodeView size */
        case 7: put32(0x3c, rnd() % (16 * PAGE + 64)); break;           /* e_lfanew */
        }
        PeIdIdentify(A(0), HI());
        PeIdFindImageBase(A(15 * PAGE), LO(), HI());
        /* and the same with the image cut short */
        PeIdIdentify(A(0), A(0x200 + rnd() % 0x800));
    }
    checks++;

    /* random memory with "MZ" planted on many pages: no reads outside, no false positives */
    int false_pos = 0;
    for (int round = 0; round < 20000; round++) {
        reset(8 * PAGE);
        for (size_t i = 0; i < memsize; i += 4) put32(i, rnd());
        for (int p = 0; p < 8; p++) {
            if (rnd() & 1) {
                put16(p * PAGE, 0x5a4d);
                put32(p * PAGE + 0x3c, (rnd() & 1) ? rnd() : rnd() % (8 * PAGE));
            }
        }
        uint64_t base = PeIdFindImageBase(A(rnd() % memsize), LO(), HI());
        if (base && PeIdIdentify(base, HI()) != PeIdUnknown)
            false_pos++;
    }
    CHECK(false_pos == 0, "random memory identified as an OS %d times", false_pos);
}

int main(void)
{
    test_vmlinuz();
    test_stubble();
    test_windows_grub();
    test_bounds();
    test_max_scan();
    test_garbage();
    free(mem);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}

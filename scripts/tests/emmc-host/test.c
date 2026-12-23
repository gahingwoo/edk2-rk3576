/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * patches/0024: a block read or write of EmmcDxe that fails is sent again as
 * a CMD23 + CMD18/CMD25 pair, after the card is back in the transfer state,
 * and a card or controller that is gone does not hold the boot.
 *
 * The driver's own EmmcBlockIo.c runs here.  Below it is a model of the card
 * that keeps to the state machine of JEDEC eMMC 5.1: an open-ended or broken
 * transfer leaves it in the data or receive state, where it answers CMD12
 * and CMD13 and nothing else.
 */
#include EMMC_BLOCK_IO

#undef NULL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TRAN = 4, DATA = 5, RCV = 6, PRG = 7 };

static struct {
  int state, count, busy_polls;
  int fail_data;       /* this many data transfers end in a CRC error */
  int gone;            /* no answer to anything */
  int stuck;           /* CMD12 does not help */
  int cmd[64], bare;   /* bare: CMD18/CMD25 without a CMD23 in front */
  UINT64 us;           /* time spent */
  UINT8 disk[64 * 512];
} m;

static EFI_STATUS EFIAPI pass_thru(EFI_SD_MMC_PASS_THRU_PROTOCOL *This, UINT8 Slot,
                                   EFI_SD_MMC_PASS_THRU_COMMAND_PACKET *p, EFI_EVENT Event)
{
  int c = p->SdMmcCmdBlk->CommandIndex, read = c == 18;
  UINT32 arg = p->SdMmcCmdBlk->CommandArgument;

  m.cmd[c]++;
  if (m.gone) {
    m.us += p->Timeout;
    return EFI_TIMEOUT;
  }
  if (c == 13) {
    if (m.state == PRG && m.busy_polls-- <= 0)
      m.state = TRAN;
    p->SdMmcStatusBlk->Resp0 = (m.state << 9) | (m.state == TRAN ? 0x100 : 0);
    return EFI_SUCCESS;
  }
  if (c == 12) {
    if (!m.stuck && (m.state == DATA || m.state == RCV))
      m.state = m.state == RCV ? PRG : TRAN;
    return EFI_SUCCESS;
  }
  if (m.state != TRAN) {
    m.us += 1000;
    return EFI_TIMEOUT;
  }
  if (c == 23) {
    m.count = arg & 0xffff;
    return EFI_SUCCESS;
  }
  if (c == 18 || c == 25) {
    UINT32 len = read ? p->InTransferLength : p->OutTransferLength;

    if (m.count * 512u != len)
      m.bare++;
    m.count = 0;
    if (m.fail_data > 0) {
      m.fail_data--;
      m.state = read ? DATA : RCV;
      return EFI_CRC_ERROR;
    }
    if (read)
      memcpy(p->InDataBuffer, m.disk + arg * 512, len);
    else
      memcpy(m.disk + arg * 512, p->OutDataBuffer, len);
    return EFI_SUCCESS;
  }
  return EFI_UNSUPPORTED;
}

static EFI_TPL EFIAPI raise_tpl(EFI_TPL t) { return t; }
static void EFIAPI restore_tpl(EFI_TPL t) { }
static EFI_STATUS EFIAPI stall(UINTN us) { m.us += us; return EFI_SUCCESS; }

static EFI_BOOT_SERVICES bs = { .RaiseTPL = raise_tpl, .RestoreTPL = restore_tpl, .Stall = stall };
EFI_BOOT_SERVICES *gBS = &bs;

/* the libraries the driver uses */
VOID *EFIAPI AllocateZeroPool(UINTN n) { return calloc(1, n); }
VOID EFIAPI FreePool(VOID *p) { free(p); }
VOID *EFIAPI ZeroMem(VOID *p, UINTN n) { return memset(p, 0, n); }
VOID *EFIAPI CopyMem(VOID *d, CONST VOID *s, UINTN n) { return memmove(d, s, n); }
UINT64 EFIAPI MultU64x32(UINT64 a, UINT32 b) { return a * b; }
UINT64 EFIAPI DivU64x32(UINT64 a, UINT32 b) { return a / b; }
BOOLEAN EFIAPI DebugPrintEnabled(VOID) { return FALSE; }
BOOLEAN EFIAPI DebugPrintLevelEnabled(CONST UINTN l) { return FALSE; }
BOOLEAN EFIAPI DebugCodeEnabled(VOID) { return FALSE; }
BOOLEAN EFIAPI DebugAssertEnabled(VOID) { return TRUE; }
VOID EFIAPI DebugPrint(UINTN l, CONST CHAR8 *f, ...) { }
VOID EFIAPI DebugAssert(CONST CHAR8 *f, UINTN l, CONST CHAR8 *d) { printf("ASSERT %s\n", d); abort(); }
LIST_ENTRY *EFIAPI InsertTailList(LIST_ENTRY *h, LIST_ENTRY *e)
{
  e->ForwardLink = h;
  e->BackLink = h->BackLink;
  h->BackLink->ForwardLink = e;
  h->BackLink = e;
  return h;
}
LIST_ENTRY *EFIAPI RemoveEntryList(CONST LIST_ENTRY *e)
{
  e->ForwardLink->BackLink = e->BackLink;
  e->BackLink->ForwardLink = e->ForwardLink;
  return e->ForwardLink;
}

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("  FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static EFI_SD_MMC_PASS_THRU_PROTOCOL pt = { .PassThru = pass_thru };
static EMMC_DRIVER_PRIVATE_DATA priv = { .PassThru = &pt };
static EMMC_PARTITION *part = &priv.Device[0].Partition[0];
static UINT8 buf[8 * 512];

static EFI_STATUS run(const char *name, BOOLEAN read, int fail, int gone, int stuck)
{
  EFI_STATUS s;

  memset(&m, 0, sizeof(m));
  for (UINTN i = 0; i < sizeof(m.disk); i++)
    m.disk[i] = i * 7 + (i >> 9);
  for (UINTN i = 0; i < sizeof(buf); i++)
    buf[i] = read ? 0 : 0xa5 ^ i;
  m.state = TRAN;
  m.busy_polls = 20;
  m.fail_data = fail;
  m.gone = gone;
  m.stuck = stuck;
  s = EmmcReadWrite(part, 0, 16, buf, sizeof(buf), read, NULL);
  printf("%-34s status %llx, CMD12 %d, CMD13 %d, CMD23 %d, %llu ms\n", name, (unsigned long long)s,
         m.cmd[12], m.cmd[13], m.cmd[23], (unsigned long long)m.us / 1000);
  CHECK(m.bare == 0);
  CHECK(part->Queue.ForwardLink == &part->Queue);
  if (!EFI_ERROR(s))
    CHECK(!memcmp(buf, m.disk + 16 * 512, sizeof(buf)));
  return s;
}

int main(void)
{
  part->Device = &priv.Device[0];
  part->Device->Private = &priv;
  part->Device->SectorAddressing = TRUE;
  part->BlockMedia.BlockSize = 512;
  part->BlockMedia.LastBlock = 63;
  part->Queue.ForwardLink = part->Queue.BackLink = &part->Queue;

  for (int read = 0; read < 2; read++) {
    CHECK(run(read ? "read" : "write", read, 0, 0, 0) == EFI_SUCCESS);
    CHECK(m.cmd[12] == 0 && m.cmd[13] == 0 && m.cmd[23] == 1);

    CHECK(run("  one CRC error", read, 1, 0, 0) == EFI_SUCCESS);
    CHECK(m.cmd[12] == 1 && m.cmd[23] == 2);

    CHECK(run("  three CRC errors", read, 3, 0, 0) == EFI_SUCCESS);

    /* gives up, but the next request works */
    CHECK(run("  a CRC error every time", read, 100, 0, 0) == EFI_CRC_ERROR);
    CHECK(m.cmd[23] == 4);
    m.fail_data = 0;
    CHECK(EmmcReadWrite(part, 0, 16, buf, sizeof(buf), read, NULL) == EFI_SUCCESS);

    /* neither may hold the boot */
    CHECK(EFI_ERROR(run("  card stuck in data or receive", read, 1, 0, 1)));
    CHECK(m.us < 5 * 1000 * 1000);
    CHECK(EFI_ERROR(run("  nothing answers", read, 0, 1, 0)));
    CHECK(m.us < 30 * 1000 * 1000);
  }
  puts(bad ? "FAILED" : "all passed");
  return bad != 0;
}

/** @file
  DwcEqosSnpDxe's MAC address and multicast hash code (EqosUtil.c, compiled
  unchanged) over a made-up register file, on the host.

  The controller takes the address into its receive clock domain when the LOW
  word is written, together with the HIGH word it has at that moment. The
  driver once wrote low first: broadcasts came in, so DHCP half worked, and
  every unicast frame was dropped.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <stdio.h>
#include <string.h>
#include "Eqos.h"

#define BASE  0x2a220000ULL

static UINT32  mReg[0x4000 / 4];
static UINT8   mFilter[6];      /* the address the receiver compares with */
static int     mFailed;

UINT32 EFIAPI MmioRead32 (IN UINTN Address) {
  return mReg[(Address - BASE) / 4];
}

UINT32 EFIAPI MmioWrite32 (IN UINTN Address, IN UINT32 Value) {
  UINTN  Offset = Address - BASE;

  mReg[Offset / 4] = Value;
  if (Offset == GMAC_MAC_ADDRESS0_LOW) {
    UINT32  High = mReg[GMAC_MAC_ADDRESS0_HIGH / 4];
    memcpy (mFilter, &Value, 4);
    memcpy (mFilter + 4, &High, 2);
  }
  return Value;
}

VOID EqosSetMacAddress (IN EFI_PHYSICAL_ADDRESS Base, IN EFI_MAC_ADDRESS *MacAddress);
VOID EqosGetMacAddress (IN EFI_PHYSICAL_ADDRESS Base, OUT EFI_MAC_ADDRESS *MacAddress);

static void Check (int Ok, const char *What) {
  printf ("%s %s\n", Ok ? "ok  " : "FAIL", What);
  mFailed += !Ok;
}

int main (void) {
  static const UINT8  A[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
  static const UINT8  B[6] = { 0x02, 0x11, 0x22, 0x33, 0x99, 0xaa };
  EFI_MAC_ADDRESS     Mac;

  /* What a reset leaves. */
  mReg[GMAC_MAC_ADDRESS0_HIGH / 4] = 0x8000ffff;
  mReg[GMAC_MAC_ADDRESS0_LOW / 4]  = 0xffffffff;

  memset (&Mac, 0, sizeof (Mac));
  memcpy (Mac.Addr, A, 6);
  EqosSetMacAddress (BASE, &Mac);
  Check (!memcmp (mFilter, A, 6), "after a reset, the receiver has the whole address");
  Check ((mReg[GMAC_MAC_ADDRESS0_HIGH / 4] & GMAC_MAC_ADDRESS0_HIGH_AE) != 0, "the address is enabled");

  memcpy (Mac.Addr, B, 6);
  EqosSetMacAddress (BASE, &Mac);
  Check (!memcmp (mFilter, B, 6), "a new address with other last two bytes is taken whole");

  memset (&Mac, 0, sizeof (Mac));
  EqosGetMacAddress (BASE, &Mac);
  Check (!memcmp (Mac.Addr, B, 6), "reading it back gives the same bytes");
  return mFailed != 0;
}

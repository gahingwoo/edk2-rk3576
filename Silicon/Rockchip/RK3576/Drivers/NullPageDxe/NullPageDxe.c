/** @file
 *
 *  Make reads from the first 64 KiB of the address space return zeros.
 *
 *  RK3576 DRAM starts at 0x40000000.  Nothing answers at physical address
 *  0, so a read through a NULL pointer is a synchronous external abort and
 *  the firmware stops.  On a PC, and on ARM boards whose DRAM starts at 0
 *  (RK3588, Raspberry Pi), the same read returns whatever is in low memory
 *  and the bug goes unnoticed, so third-party UEFI code that does it is
 *  common enough to matter.
 *
 *  The case that prompted this is Ventoy.  Its ISO file system drivers
 *  (\ventoy\udf_aa64.efi and \ventoy\iso9660_aa64.efi, built from efifs)
 *  create the root directory of every volume they mount by copying an
 *  EFI_FILE_PROTOCOL from FileSystem->RootFile, which is still NULL at that
 *  point: 0x78 bytes read from address 0.  The pointer it copies is
 *  overwritten straight afterwards, so on other machines nothing happens.
 *  Here it is
 *
 *    Synchronous Exception at 0x...  (udf.dll +0x704C)
 *    ESR=0x96000010 FAR=0x0000000000000070
 *
 *  seen on a TaishanPi 3M booting a Windows ISO through Ventoy.  The same
 *  code is in efifs upstream (GrubCreateFile, src/grub_file.c) and in
 *  Ventoy 1.1.19, so it will not go away by itself.
 *
 *  So: point the first 16 pages of the boot-time page tables at one page
 *  of zeros, read-only and not executable.  A NULL read gets zeros, as on a
 *  PC; a NULL write or a jump to NULL still faults.  Only the firmware's
 *  own translation tables change, which an OS replaces with its own, and
 *  the zero page is boot services data, so the OS gets it back.  Nothing
 *  changes after ExitBootServices.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <AArch64/AArch64Mmu.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define NULL_WINDOW_SIZE  SIZE_64KB

//
// 4 KiB granule: the root table is at level 0 for T0SZ 16..24, level 1 for
// 25..33 and level 2 for 34..39.
//
#define MIN_T0SZ        16
#define MAX_T0SZ        39
#define BITS_PER_LEVEL  9

/**
  Find the level 3 table that maps virtual address 0.

  Virtual address 0 has index 0 at every level, so this is the chain of
  first entries starting from TTBR0.

  @return The level 3 table, or NULL if address 0 is not mapped by pages.
**/
STATIC
UINT64 *
GetLevel3TableForAddressZero (
  VOID
  )
{
  UINTN   T0SZ;
  UINTN   Level;
  UINT64  *Table;
  UINT64  Entry;

  T0SZ = ArmGetTCR () & TCR_T0SZ_MASK;
  if ((T0SZ < MIN_T0SZ) || (T0SZ > MAX_T0SZ)) {
    return NULL;
  }

  Table = ArmGetTTBR0BaseAddress ();
  for (Level = (T0SZ - MIN_T0SZ) / BITS_PER_LEVEL; Level < 3; Level++) {
    Entry = Table[0];
    if ((Entry & TT_TYPE_MASK) != TT_TYPE_TABLE_ENTRY) {
      return NULL;
    }

    Table = (UINT64 *)(UINTN)(Entry & TT_ADDRESS_MASK_DESCRIPTION_TABLE);
  }

  return Table;
}

EFI_STATUS
EFIAPI
NullPageDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  VOID        *ZeroPage;
  UINT64      *Level3;
  UINT64      Entry;
  UINTN       Index;

  ZeroPage = AllocatePages (1);
  if (ZeroPage == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  ZeroMem (ZeroPage, EFI_PAGE_SIZE);

  //
  // Let ArmMmuLib split whatever maps the window down to 4 KiB pages.
  // Device memory while the entries still point at address 0, so that
  // nothing can be fetched from there speculatively in the meantime.
  //
  Status = ArmSetMemoryAttributes (
             0,
             NULL_WINDOW_SIZE,
             EFI_MEMORY_UC | EFI_MEMORY_RO | EFI_MEMORY_XP,
             0
             );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "NullPageDxe: cannot split the low mapping: %r\n", Status));
    FreePages (ZeroPage, 1);
    return Status;
  }

  Level3 = GetLevel3TableForAddressZero ();
  if (Level3 == NULL) {
    DEBUG ((DEBUG_ERROR, "NullPageDxe: no level 3 table for address 0\n"));
    FreePages (ZeroPage, 1);
    return EFI_UNSUPPORTED;
  }

  for (Index = 0; Index < NULL_WINDOW_SIZE / EFI_PAGE_SIZE; Index++) {
    Entry = Level3[Index];
    if ((Entry & TT_TYPE_MASK) != TT_TYPE_BLOCK_ENTRY_LEVEL3) {
      DEBUG ((DEBUG_ERROR, "NullPageDxe: page %lu is not mapped (0x%lx)\n", (UINT64)Index, Entry));
      return EFI_UNSUPPORTED;
    }

    //
    // Keep the read-only, execute-never and access flags that
    // ArmSetMemoryAttributes set; change where it points and make it
    // ordinary cacheable memory.
    //
    Entry &= ~(TT_ADDRESS_MASK_BLOCK_ENTRY | TT_ATTR_INDX_MASK | TT_SH_MASK);
    Entry |= ((UINT64)(UINTN)ZeroPage & TT_ADDRESS_MASK_BLOCK_ENTRY) |
             TT_ATTR_INDX_MEMORY_WRITE_BACK | TT_SH_INNER_SHAREABLE;

    //
    // A live entry whose output address changes needs break-before-make;
    // this does it (invalidate, TLBI by VA, write the new entry).
    //
    ArmReplaceLiveTranslationEntry (
      &Level3[Index],
      Entry,
      Index * EFI_PAGE_SIZE,
      FALSE
      );
  }

  DEBUG ((
    DEBUG_INFO,
    "NullPageDxe: [0x0, 0x%x) reads as zeros (page at 0x%p)\n",
    NULL_WINDOW_SIZE,
    ZeroPage
    ));

  return EFI_SUCCESS;
}

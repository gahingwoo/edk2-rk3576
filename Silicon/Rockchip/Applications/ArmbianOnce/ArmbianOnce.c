/** @file
 *
 *  Armbian (U-Boot): boot Armbian's own U-Boot once, then come back here.
 *
 *  This firmware is loaded by a U-Boot SPL.  With the SPL patch in
 *  uboot/v2026.10, that SPL boots a different U-Boot FIT (its own TF-A,
 *  U-Boot and U-Boot device tree) for exactly one boot when it finds a
 *  request record on the eMMC.  It erases the record before it loads
 *  anything, so the boot after that is ours again.  This application:
 *
 *    1. checks that the SPL on the board knows about requests,
 *    2. finds Armbian's U-Boot FIT:
 *         - on the SD card, at sector 0x4000 where Armbian writes it: the
 *           SPL can load it from there directly;
 *         - at the same sector of the eMMC, when this firmware runs from
 *           the SD card and Armbian is on the eMMC: also loaded directly;
 *         - otherwise on another disk (USB, NVMe) at the same sector, or in
 *           an Armbian root file system on any disk, as
 *           /usr/lib/linux-u-boot-* /u-boot-rockchip.bin: it is copied into
 *           a slot on the eMMC (sector 0x10000, 16 MiB), because the SPL
 *           cannot read USB or NVMe, and the eMMC's own sector 0x4000 is
 *           this firmware;
 *    3. writes the request to eMMC sector 0x3FFF and restarts.
 *
 *  The boot option says which drive it is for (ARMBIAN_ONCE_OPTION).  Then the
 *  U-Boot of that drive is preferred, and the request has the command for
 *  U-Boot that looks at this drive only: when the system on it is gone, U-Boot
 *  says so and restarts, it does not start another one.  A boot option without
 *  a drive (an SPL that does not take a command) starts what U-Boot finds
 *  first.
 *
 *  On a board whose SPL and firmware are on SPI NOR and that has no eMMC
 *  (PcdArmbianOnceRequestOnSd, the Radxa ROCK 4D), the SPL is looked for in
 *  the SPI NOR, the only U-Boot it can boot is the FIT at sector 0x4000 of
 *  the SD card, and the request goes to sector 0x3FFF of that card.
 *
 *  Nothing on the chip survives a reset on these boards (DRAM, the PMU GRF
 *  OS registers and a battery-less RTC all come back cleared), so the
 *  request has to be on a disk.  docs/ARMBIAN-CHAINLOAD.md has the details.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Library/ArmbianOnceLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BootEntryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/FdtLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiApplicationEntryPoint.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DiskIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/SimpleFileSystem.h>

#define SECTOR          ARMBIAN_ONCE_SECTOR
#define COPY_CHUNK      SIZE_256KB

STATIC_ASSERT (sizeof (ARMBIAN_ONCE_REQUEST) == SECTOR, "the request is one sector");
STATIC_ASSERT (sizeof (((ARMBIAN_ONCE_REQUEST *)0)->Command) == AP_COMMAND_SIZE, "ArmbianPlan.h: the command");
STATIC_ASSERT (AP_DRIVE_SD == BootEntryDriveSd, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_EMMC == BootEntryDriveEmmc, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_NVME == BootEntryDriveNvme, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_SATA == BootEntryDriveSata, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_USB == BootEntryDriveUsb, "ArmbianPlan.h drives");
STATIC_ASSERT (AP_DRIVE_MAX == BootEntryDriveMax, "ArmbianPlan.h drives");

//
// Armbian writes u-boot-rockchip.bin at sector 64, so the FIT inside it,
// which lands on sector 0x4000, starts this far into the file.
//
#define UBOOT_ROCKCHIP_BIN_FIT_OFFSET  ((ARMBIAN_ONCE_FIT_LBA - 64) * SECTOR)

STATIC
VOID
WaitForKey (
  VOID
  )
{
  EFI_INPUT_KEY  Key;
  UINTN          Index;

  Print (L"\nPress any key to go back.\n");
  gST->ConIn->Reset (gST->ConIn, FALSE);
  gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Index);
  gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
}


STATIC
EFI_STATUS
DiskWriteVerify (
  IN ARMBIAN_ONCE_DISK  *Disk,
  IN UINT64    Offset,
  IN UINTN     Size,
  IN VOID      *Buffer
  )
{
  EFI_STATUS  Status;
  VOID        *Check;

  Check = AllocatePool (Size);
  if (Check == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = Disk->DiskIo->WriteDisk (Disk->DiskIo, Disk->BlockIo->Media->MediaId, Offset, Size, Buffer);
  if (!EFI_ERROR (Status)) {
    Status = Disk->BlockIo->FlushBlocks (Disk->BlockIo);
  }

  if (!EFI_ERROR (Status)) {
    Status = ArmbianOnceDiskRead (Disk, Offset, Size, Check);
  }

  if (!EFI_ERROR (Status) && (CompareMem (Check, Buffer, Size) != 0)) {
    Status = EFI_DEVICE_ERROR;
  }

  FreePool (Check);
  return Status;
}

/**
  ArmbianOnceSlotIsFree, saying why not.
**/
STATIC
BOOLEAN
SlotIsFree (
  IN ARMBIAN_ONCE_DISK  *Emmc
  )
{
  UINT64  Start;
  UINT64  End;

  if (ArmbianOnceSlotIsFree (Emmc, &Start, &End)) {
    return TRUE;
  }

  if (End == 0) {
    Print (L"The eMMC is too small for the slot at sector 0x%x.\n", ARMBIAN_ONCE_SLOT_LBA);
  } else {
    Print (L"The eMMC slot (sectors 0x%x..0x%x) is inside the partition at %lu..%lu.\n",
      ARMBIAN_ONCE_SLOT_LBA, ARMBIAN_ONCE_SLOT_LBA + ARMBIAN_ONCE_SLOT_SECTORS - 1, Start, End);
  }

  return FALSE;
}

/**
  Put the FIT in Buffer into the eMMC slot, unless it is already there.
**/
STATIC
EFI_STATUS
WriteSlot (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN UINT8     *Buffer,
  IN UINTN     Size
  )
{
  EFI_STATUS  Status;
  UINT8       *Current;
  UINTN       Done;
  UINTN       Chunk;
  UINT64      Offset = MultU64x32 (ARMBIAN_ONCE_SLOT_LBA, SECTOR);

  if (Size > ARMBIAN_ONCE_SLOT_SECTORS * SECTOR) {
    Print (L"That U-Boot FIT is %lu bytes, the eMMC slot holds %u.\n", (UINT64)Size, ARMBIAN_ONCE_SLOT_SECTORS * SECTOR);
    return EFI_BAD_BUFFER_SIZE;
  }

  if (!SlotIsFree (Emmc)) {
    return EFI_ACCESS_DENIED;
  }

  Current = AllocatePool (Size);
  if (Current == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = ArmbianOnceDiskRead (Emmc, Offset, Size, Current);
  if (!EFI_ERROR (Status) && (CompareMem (Current, Buffer, Size) == 0)) {
    Print (L"The eMMC slot already holds that U-Boot.\n");
    FreePool (Current);
    return EFI_SUCCESS;
  }

  FreePool (Current);

  Print (L"Copying it to the eMMC slot at sector 0x%x (%lu KiB)...\n", ARMBIAN_ONCE_SLOT_LBA, (UINT64)(Size / SIZE_1KB));
  for (Done = 0; Done < Size; Done += Chunk) {
    Chunk  = MIN (Size - Done, COPY_CHUNK);
    Status = DiskWriteVerify (Emmc, Offset + Done, Chunk, Buffer + Done);
    if (EFI_ERROR (Status)) {
      Print (L"Writing the eMMC at byte 0x%lx failed: %r\n", Offset + Done, Status);
      return Status;
    }
  }

  return EFI_SUCCESS;
}

/**
  Armbian's image layout on a disk the SPL cannot read (USB, NVMe): its
  U-Boot FIT at sector 0x4000.  Drive: only on this kind of drive, or
  AP_DRIVE_ANY.
**/
STATIC
EFI_STATUS
CopyFromOtherDisk (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN UINT8              Drive
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;
  UINTN       Index;
  ARMBIAN_ONCE_DISK    Disk;
  UINTN       Extent;
  UINT8       *Buffer;
  CHAR16      *Text;
  EFI_STATUS  Status = EFI_NOT_FOUND;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return EFI_NOT_FOUND;
  }

  for (Index = 0; Index < Count && Status == EFI_NOT_FOUND; Index++) {
    if (  ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdDwcSdhciBaseAddress))
       || ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdRkSdmmcBaseAddress))
       || ((Drive != AP_DRIVE_ANY) && (ArmbianOnceDriveOf (Handles[Index]) != Drive))
       || !ArmbianOnceOpenDisk (Handles[Index], &Disk)
       || (ArmbianOnceClassifyFitOnDisk (&Disk, ARMBIAN_ONCE_FIT_LBA, &Extent) != ArmbianOnceFitUBoot))
    {
      continue;
    }

    Text = ConvertDevicePathToText (Disk.DevicePath, TRUE, TRUE);
    Print (L"Found a U-Boot FIT on %s\n", Text != NULL ? Text : L"a disk");
    if (Text != NULL) {
      FreePool (Text);
    }

    Buffer = AllocatePool (Extent);
    if (Buffer == NULL) {
      Status = EFI_OUT_OF_RESOURCES;
      break;
    }

    Status = ArmbianOnceDiskRead (&Disk, MultU64x32 (ARMBIAN_ONCE_FIT_LBA, SECTOR), Extent, Buffer);
    if (!EFI_ERROR (Status)) {
      Status = WriteSlot (Emmc, Buffer, Extent);
    }

    FreePool (Buffer);
  }

  FreePool (Handles);
  return Status;
}

STATIC
UINT64
TimeKey (
  IN EFI_TIME  *Time
  )
{
  return LShiftU64 (Time->Year, 40) | LShiftU64 (Time->Month, 32) | LShiftU64 (Time->Day, 24) |
         LShiftU64 (Time->Hour, 16) | LShiftU64 (Time->Minute, 8) | Time->Second;
}

STATIC
EFI_FILE_INFO *
GetInfo (
  IN EFI_FILE_PROTOCOL  *File
  )
{
  EFI_FILE_INFO  *Info = NULL;
  UINTN          Size  = 0;

  if (File->GetInfo (File, &gEfiFileInfoGuid, &Size, NULL) != EFI_BUFFER_TOO_SMALL) {
    return NULL;
  }

  Info = AllocatePool (Size);
  if ((Info != NULL) && EFI_ERROR (File->GetInfo (File, &gEfiFileInfoGuid, &Size, Info))) {
    FreePool (Info);
    Info = NULL;
  }

  return Info;
}

/**
  Armbian's U-Boot package installs u-boot-rockchip.bin (idbloader plus
  FIT, as written to sector 64) under /usr/lib/linux-u-boot-<branch>-<board>.
  Every Armbian upgrade of U-Boot replaces it, so copying it on every use is
  what keeps the slot in step.  The newest one on any volume of Drive (or
  AP_DRIVE_ANY) wins.
**/
STATIC
EFI_STATUS
CopyFromRootFs (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN UINT8              Drive
  )
{
  EFI_HANDLE                       *Handles;
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *Dir;
  EFI_FILE_PROTOCOL                *File;
  EFI_FILE_INFO                    *Entry;
  EFI_FILE_INFO                    *Info;
  UINTN                            EntrySize;
  CHAR16                           Path[128];
  UINT8                            *Best     = NULL;
  UINTN                            BestSize  = 0;
  UINT64                           BestTime  = 0;
  CHAR16                           BestPath[128];
  UINT8                            *Data;
  UINTN                            Size;
  UINTN                            Extent;
  EFI_STATUS                       Status;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles))) {
    return EFI_NOT_FOUND;
  }

  Entry = AllocatePool (SIZE_4KB);
  if (Entry == NULL) {
    FreePool (Handles);
    return EFI_OUT_OF_RESOURCES;
  }

  for (Index = 0; Index < Count; Index++) {
    if (  ((Drive != AP_DRIVE_ANY) && (ArmbianOnceDriveOf (Handles[Index]) != Drive))
       || EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))
       || EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
    {
      continue;
    }

    if (EFI_ERROR (Root->Open (Root, &Dir, L"\\usr\\lib", EFI_FILE_MODE_READ, 0))) {
      Root->Close (Root);
      continue;
    }

    for ( ; ;) {
      EntrySize = SIZE_4KB;
      if (EFI_ERROR (Dir->Read (Dir, &EntrySize, Entry)) || (EntrySize == 0)) {
        break;
      }

      if (  ((Entry->Attribute & EFI_FILE_DIRECTORY) == 0)
         || (StrnCmp (Entry->FileName, L"linux-u-boot-", 13) != 0)
         || (StrLen (Entry->FileName) > 80))
      {
        continue;
      }

      UnicodeSPrint (Path, sizeof (Path), L"\\usr\\lib\\%s\\u-boot-rockchip.bin", Entry->FileName);
      if (EFI_ERROR (Root->Open (Root, &File, Path, EFI_FILE_MODE_READ, 0))) {
        continue;
      }

      Info = GetInfo (File);
      if (  (Info != NULL)
         && (Info->FileSize > UBOOT_ROCKCHIP_BIN_FIT_OFFSET)
         && (Info->FileSize <= UBOOT_ROCKCHIP_BIN_FIT_OFFSET + ARMBIAN_ONCE_SLOT_SECTORS * SECTOR)
         && ((Best == NULL) || (TimeKey (&Info->ModificationTime) > BestTime)))
      {
        Size = (UINTN)Info->FileSize;
        Data = AllocatePool (Size);
        if (  (Data != NULL)
           && !EFI_ERROR (File->Read (File, &Size, Data))
           && (Size == Info->FileSize)
           && (ArmbianOnceClassifyFit (Data + UBOOT_ROCKCHIP_BIN_FIT_OFFSET, Size - UBOOT_ROCKCHIP_BIN_FIT_OFFSET, &Extent) == ArmbianOnceFitUBoot)
           && (UBOOT_ROCKCHIP_BIN_FIT_OFFSET + Extent <= ALIGN_VALUE (Size, SECTOR)))
        {
          if (Best != NULL) {
            FreePool (Best);
          }

          //
          // The file need not end on a sector; the FIT's last image may.
          //
          Best = AllocateZeroPool (Extent);
          if (Best != NULL) {
            CopyMem (Best, Data + UBOOT_ROCKCHIP_BIN_FIT_OFFSET, MIN (Extent, Size - UBOOT_ROCKCHIP_BIN_FIT_OFFSET));
            BestSize = Extent;
            BestTime = TimeKey (&Info->ModificationTime);
            StrCpyS (BestPath, ARRAY_SIZE (BestPath), Path);
          }
        }

        if (Data != NULL) {
          FreePool (Data);
        }
      }

      if (Info != NULL) {
        FreePool (Info);
      }

      File->Close (File);
    }

    Dir->Close (Dir);
    Root->Close (Root);
  }

  FreePool (Entry);
  FreePool (Handles);

  if (Best == NULL) {
    return EFI_NOT_FOUND;
  }

  Print (L"Found Armbian's U-Boot in %s\n", BestPath);
  Status = WriteSlot (Emmc, Best, BestSize);
  FreePool (Best);
  return Status;
}

STATIC
EFI_STATUS
WriteRequest (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN UINT32    Target,
  IN CONST CHAR8   *Command,
  IN CONST CHAR16  *Name
  )
{
  ARMBIAN_ONCE_REQUEST  Request;
  ARMBIAN_ONCE_REQUEST  Old;
  UINT64                Offset = MultU64x32 (ARMBIAN_ONCE_REQUEST_LBA, SECTOR);

  if (  !EFI_ERROR (ArmbianOnceDiskRead (Emmc, Offset, sizeof (Old), &Old))
     && (CompareMem (Old.Magic, ARMBIAN_ONCE_MAGIC, sizeof (Old.Magic)) == 0))
  {
    Print (L"Note: an earlier request was still on the %s; the SPL did not take it.\n", Name);
  }

  ZeroMem (&Request, sizeof (Request));
  CopyMem (Request.Magic, ARMBIAN_ONCE_MAGIC, sizeof (Request.Magic));
  Request.Version    = ARMBIAN_ONCE_VERSION;
  Request.Target     = Target;
  Request.SlotSector = (Target == ARMBIAN_ONCE_TARGET_EMMC_SLOT) ? ARMBIAN_ONCE_SLOT_LBA : 0;
  AsciiStrCpyS (Request.Command, sizeof (Request.Command), Command);
  Request.Crc32      = CalculateCrc32 (&Request, OFFSET_OF (ARMBIAN_ONCE_REQUEST, Crc32));

  return DiskWriteVerify (Emmc, Offset, sizeof (Request), &Request);
}

/**
  Is there a U-Boot in the eMMC slot from an earlier use?
**/
STATIC
BOOLEAN
SlotHasUBoot (
  IN ARMBIAN_ONCE_DISK  *Emmc
  )
{
  return ArmbianOnceSlotIsFree (Emmc, NULL, NULL) &&
         (ArmbianOnceClassifyFitOnDisk (Emmc, ARMBIAN_ONCE_SLOT_LBA, NULL) == ArmbianOnceFitUBoot);
}

/**
  Is there a system for U-Boot on Drive, now?
**/
STATIC
BOOLEAN
DriveHasSystem (
  IN ARMBIAN_ONCE_DISK  *Emmc  OPTIONAL,
  IN UINT8              Drive
  )
{
  BOOT_ENTRY_UBOOT_SYSTEM  Systems[BootEntryDriveMax];
  UINTN                    Count;
  UINTN                    Index;

  Count = BootEntryUBootSystems ((Emmc != NULL) ? Emmc->DevicePath : NULL, Systems);
  for (Index = 0; Index < Count; Index++) {
    if ((UINT8)Systems[Index].Drive == Drive) {
      return TRUE;
    }
  }

  return FALSE;
}

/**
  The U-Boot that goes with the system on Drive: its own, or the one in the
  eMMC slot.  Any U-Boot for this board can start it, so EFI_NOT_FOUND only
  means that one from somewhere else has to do.
**/
STATIC
EFI_STATUS
FindOwnUBoot (
  IN  ARMBIAN_ONCE_DISK  *Emmc,
  IN  UINT8              Drive,
  IN  BOOLEAN            SdHasUBoot,
  IN  BOOLEAN            EmmcHasUBoot,
  OUT UINT32             *Target
  )
{
  EFI_STATUS  Status;

  if ((Drive == AP_DRIVE_SD) && SdHasUBoot) {
    Print (L"Found a U-Boot FIT on the SD card.\n");
    *Target = ARMBIAN_ONCE_TARGET_SD;
    return EFI_SUCCESS;
  }

  if ((Drive == AP_DRIVE_EMMC) && EmmcHasUBoot) {
    Print (L"Found a U-Boot FIT on the eMMC.\n");
    *Target = ARMBIAN_ONCE_TARGET_EMMC_FIT;
    return EFI_SUCCESS;
  }

  *Target = ARMBIAN_ONCE_TARGET_EMMC_SLOT;
  Status  = CopyFromOtherDisk (Emmc, Drive);
  if (Status == EFI_NOT_FOUND) {
    Status = CopyFromRootFs (Emmc, Drive);
  }

  if ((Status == EFI_NOT_FOUND) && SlotHasUBoot (Emmc)) {
    Print (L"Using the U-Boot copied to the eMMC slot earlier.\n");
    Status = EFI_SUCCESS;
  }

  return Status;
}

/**
  The U-Boot to boot, copied to the eMMC slot when the SPL cannot read it where
  it is.
**/
STATIC
EFI_STATUS
FindUBoot (
  IN  ARMBIAN_ONCE_DISK  *Emmc,
  IN  ARMBIAN_ONCE_DISK  *Sd  OPTIONAL,
  IN  UINT8              Drive,
  OUT UINT32             *Target
  )
{
  EFI_STATUS  Status;
  BOOLEAN     SdHasUBoot;
  BOOLEAN     EmmcHasUBoot;

  SdHasUBoot   = (Sd != NULL) && (ArmbianOnceClassifyFitOnDisk (Sd, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot);
  EmmcHasUBoot = ArmbianOnceClassifyFitOnDisk (Emmc, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot;

  if (Drive != AP_DRIVE_ANY) {
    Status = FindOwnUBoot (Emmc, Drive, SdHasUBoot, EmmcHasUBoot, Target);
    if (Status != EFI_NOT_FOUND) {
      return Status;
    }
  }

  if (SdHasUBoot) {
    Print (L"Found a U-Boot FIT on the SD card.\n");
    *Target = ARMBIAN_ONCE_TARGET_SD;
    return EFI_SUCCESS;
  }

  if (EmmcHasUBoot) {
    Print (L"Found a U-Boot FIT on the eMMC (this firmware runs from the SD card).\n");
    *Target = ARMBIAN_ONCE_TARGET_EMMC_FIT;
    return EFI_SUCCESS;
  }

  *Target = ARMBIAN_ONCE_TARGET_EMMC_SLOT;
  Status  = CopyFromOtherDisk (Emmc, AP_DRIVE_ANY);
  if (Status == EFI_NOT_FOUND) {
    Status = CopyFromRootFs (Emmc, AP_DRIVE_ANY);
  }

  //
  // Nothing to copy from any more, but an earlier use left a U-Boot in the
  // slot: boot that one.  The boot manager shows this option for it too.
  //
  if ((Status == EFI_NOT_FOUND) && SlotHasUBoot (Emmc)) {
    Print (L"Using the U-Boot copied to the eMMC slot earlier (its source is not here now).\n");
    Status = EFI_SUCCESS;
  }

  if (Status == EFI_NOT_FOUND) {
    Print (L"No Armbian U-Boot found: none at sector 0x4000 of the SD card,\n");
    Print (L"the eMMC or a USB or NVMe disk, and no\n");
    Print (L"/usr/lib/linux-u-boot-*/u-boot-rockchip.bin on any volume.\n");
  }

  return Status;
}

/**
  The command that has the U-Boot, whose FIT is at Lba of Disk, start the
  system on Drive and no other; empty for AP_DRIVE_ANY.
**/
STATIC
EFI_STATUS
MakeCommand (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Lba,
  IN  UINT8              Drive,
  OUT CHAR8              *Command
  )
{
  AP_MMC  Mmc;

  Command[0] = '\0';
  if (Drive == AP_DRIVE_ANY) {
    return EFI_SUCCESS;
  }

  ArmbianOnceMmcNumbers (Disk, Lba, &Mmc);
  if (!ApCommand (Drive, &Mmc, Command, AP_COMMAND_SIZE)) {
    Print (L"That U-Boot does not say what it calls the %a, so it could start another\n", ApDriveName (Drive));
    Print (L"system. Nothing was changed.\n");
    return EFI_UNSUPPORTED;
  }

  DEBUG ((DEBUG_INFO, "ArmbianOnce: U-Boot is to run \"%a\"\n", Command));
  return EFI_SUCCESS;
}

/**
  Can the SPL do what Drive needs?  Says why not.
**/
STATIC
BOOLEAN
SplIsEnough (
  IN ARMBIAN_ONCE_SPL  Spl,
  IN UINT8             Drive,
  IN CONST CHAR16      *Where
  )
{
  if (Spl == ArmbianOnceSplNone) {
    Print (L"The SPL %s does not take requests (no \"%a\" in it).\n", Where, ARMBIAN_ONCE_SPL_TAG);
  } else if ((Drive != AP_DRIVE_ANY) && (Spl != ArmbianOnceSplCommands)) {
    Print (L"The SPL %s cannot say which drive to start from (no \"%a\" in it).\n", Where, ARMBIAN_ONCE_SPL_COMMAND_TAG);
  } else {
    return TRUE;
  }

  Print (L"It needs the SPL built with uboot/v2026.10 of this firmware.\n");
  return FALSE;
}

/**
  Everything but the return value of UefiMain ().

  @param[in] Drive  the drive to start from, or AP_DRIVE_ANY
**/
STATIC
EFI_STATUS
RequestOnce (
  IN UINT8  Drive
  )
{
  EFI_STATUS         Status;
  ARMBIAN_ONCE_DISK  Emmc;
  ARMBIAN_ONCE_DISK  Sd;
  ARMBIAN_ONCE_DISK  *RequestDisk;
  BOOLEAN            HaveEmmc;
  BOOLEAN            HaveSd;
  BOOLEAN            OnSd;
  UINT32             Target;
  CHAR8              Command[AP_COMMAND_SIZE];
  CONST CHAR16       *Name;

  Print (L"\nArmbian (U-Boot): the next boot runs Armbian's own U-Boot, once.\n\n");

  OnSd     = FixedPcdGetBool (PcdArmbianOnceRequestOnSd);
  HaveEmmc = ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdDwcSdhciBaseAddress), &Emmc);
  HaveSd   = ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdRkSdmmcBaseAddress), &Sd);

  if (Drive == AP_DRIVE_ANY) {
    if (!BootEntryUBootSystemIsHere ()) {
      Print (L"No Armbian found on any connected drive. Nothing was changed.\n");
      return EFI_NO_MEDIA;
    }
  } else if (!DriveHasSystem (HaveEmmc ? &Emmc : NULL, Drive)) {
    Print (L"No Armbian found on the %a any more. Nothing was changed.\n", ApDriveName (Drive));
    return EFI_NO_MEDIA;
  } else {
    Print (L"It starts the system on the %a.\n", ApDriveName (Drive));
  }

  if (OnSd) {
    //
    // SPI NOR board: the SPL and this firmware are in the SPI NOR, and the
    // SPL reads the request from the SD card and boots only that card's
    // U-Boot FIT.
    //
    if (!HaveSd) {
      Print (L"No SD card found. On this board Armbian has to be on the SD card.\n");
      return EFI_NOT_FOUND;
    }

    if (!SplIsEnough (ArmbianOnceSpiSpl (), Drive, L"in the SPI NOR")) {
      return EFI_UNSUPPORTED;
    }

    if (ArmbianOnceClassifyFitOnDisk (&Sd, ARMBIAN_ONCE_FIT_LBA, NULL) != ArmbianOnceFitUBoot) {
      Print (L"No U-Boot FIT at sector 0x4000 of the SD card. On this board the SPL\n");
      Print (L"can only boot an Armbian U-Boot written to the SD card.\n");
      return EFI_NOT_FOUND;
    }

    Print (L"Found a U-Boot FIT on the SD card.\n");
    Target      = ARMBIAN_ONCE_TARGET_SD;
    RequestDisk = &Sd;
    Name        = L"SD card";
  } else {
    if (!HaveEmmc) {
      Print (L"No eMMC found. The request for the SPL is kept on the eMMC.\n");
      return EFI_NOT_FOUND;
    }

    //
    // The BootROM of these boards loads the SPL from the eMMC (from the SD
    // card only when the eMMC has none), and the SPL reads the request from
    // the eMMC either way.
    //
    if (!SplIsEnough (ArmbianOnceBoardSpl (&Emmc, HaveSd ? &Sd : NULL), Drive, L"on this board")) {
      return EFI_UNSUPPORTED;
    }

    Status = FindUBoot (&Emmc, HaveSd ? &Sd : NULL, Drive, &Target);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    RequestDisk = &Emmc;
    Name        = L"eMMC";
  }

  Status = MakeCommand (
             (Target == ARMBIAN_ONCE_TARGET_SD) ? &Sd : &Emmc,
             (Target == ARMBIAN_ONCE_TARGET_EMMC_SLOT) ? ARMBIAN_ONCE_SLOT_LBA : ARMBIAN_ONCE_FIT_LBA,
             Drive,
             Command
             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = WriteRequest (RequestDisk, Target, Command, Name);
  if (EFI_ERROR (Status)) {
    Print (L"Writing the request to %s sector 0x%x failed: %r\n", Name, ARMBIAN_ONCE_REQUEST_LBA, Status);
    return Status;
  }

  Print (L"Request written. Restarting; the boot after Armbian's is this firmware again.\n");
  gBS->Stall (1000 * 1000);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);

  return EFI_SUCCESS;
}

/**
  @retval EFI_ABORTED  it did not work; the user has been told why and has
                       pressed a key (the Boot Manager then adds nothing)
**/
EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_LOADED_IMAGE_PROTOCOL  *Image;
  UINT8                      Drive = AP_DRIVE_ANY;

  if (!EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image))) {
    Drive = ArmbianOnceOptionDrive (Image->LoadOptions, Image->LoadOptionsSize);
  }

  if (EFI_ERROR (RequestOnce (Drive))) {
    WaitForKey ();
    return EFI_ABORTED;
  }

  return EFI_SUCCESS;
}

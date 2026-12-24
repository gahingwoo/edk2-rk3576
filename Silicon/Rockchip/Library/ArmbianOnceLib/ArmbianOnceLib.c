/** @file
 *
 *  Finding a U-Boot for "Armbian (U-Boot)".  See ArmbianOnceLib.h and
 *  docs/ARMBIAN-CHAINLOAD.md.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/ArmbianOnceLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BootEntryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/FdtLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/NorFlashProtocol.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/SimpleFileSystem.h>

#define SECTOR          ARMBIAN_ONCE_SECTOR
#define FIT_HEADER_MAX  ARMBIAN_ONCE_FIT_HEADER_MAX

//
// The partition type package.sh gives the firmware region on the eMMC.
//
STATIC CONST EFI_GUID  mFirmwarePartitionType = {
  0x8DA63339, 0x0007, 0x60C0, { 0xC4, 0x36, 0x08, 0x3A, 0xC8, 0x23, 0x09, 0x08 }
};

STATIC
BOOLEAN
IsControllerAt (
  IN EFI_HANDLE  DeviceHandle,
  IN UINT64      BaseAddress
  )
{
  NON_DISCOVERABLE_DEVICE            *Device;
  EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR  *Descriptor;

  if (EFI_ERROR (gBS->HandleProtocol (DeviceHandle, &gEdkiiNonDiscoverableDeviceProtocolGuid, (VOID **)&Device))) {
    return FALSE;
  }

  Descriptor = &Device->Resources[0];
  return (Descriptor->Desc == ACPI_ADDRESS_SPACE_DESCRIPTOR) &&
         (Descriptor->ResType == ACPI_ADDRESS_SPACE_TYPE_MEM) &&
         (Descriptor->AddrRangeMin == BaseAddress);
}

/**
  Same test as RkFvbDxe: the device path starts at the NonDiscoverableDevice
  node of the controller.
**/
BOOLEAN
EFIAPI
ArmbianOnceIsOnController (
  IN EFI_HANDLE  Handle,
  IN UINT64      BaseAddress
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;
  EFI_HANDLE                DeviceHandle;

  DevicePath = DevicePathFromHandle (Handle);
  if (  (DevicePath == NULL)
     || (DevicePathType (DevicePath) != HARDWARE_DEVICE_PATH)
     || (DevicePathSubType (DevicePath) != HW_VENDOR_DP))
  {
    return FALSE;
  }

  if (EFI_ERROR (gBS->LocateDevicePath (&gEdkiiNonDiscoverableDeviceProtocolGuid, &DevicePath, &DeviceHandle))) {
    return FALSE;
  }

  return IsControllerAt (DeviceHandle, BaseAddress);
}

/**
  TRUE if the device path ends in an eMMC hardware partition other than the
  user data area (boot1, boot2, general purpose ones): EmmcDxe ends those
  in Ctrl(n) with n > 0.
**/
STATIC
BOOLEAN
IsEmmcHwPartition (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Last = NULL;

  for ( ; !IsDevicePathEnd (DevicePath); DevicePath = NextDevicePathNode (DevicePath)) {
    Last = DevicePath;
  }

  return (Last != NULL) &&
         (DevicePathType (Last) == HARDWARE_DEVICE_PATH) &&
         (DevicePathSubType (Last) == HW_CONTROLLER_DP) &&
         (((CONTROLLER_DEVICE_PATH *)Last)->ControllerNumber != 0);
}

BOOLEAN
EFIAPI
ArmbianOnceOpenDisk (
  IN  EFI_HANDLE         Handle,
  OUT ARMBIAN_ONCE_DISK  *Disk
  )
{
  ZeroMem (Disk, sizeof (*Disk));
  Disk->Handle     = Handle;
  Disk->DevicePath = DevicePathFromHandle (Handle);

  if (  (Disk->DevicePath == NULL)
     || EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiBlockIoProtocolGuid, (VOID **)&Disk->BlockIo))
     || EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiDiskIoProtocolGuid, (VOID **)&Disk->DiskIo)))
  {
    return FALSE;
  }

  return Disk->BlockIo->Media->MediaPresent &&
         !Disk->BlockIo->Media->LogicalPartition &&
         !IsEmmcHwPartition (Disk->DevicePath);
}

BOOLEAN
EFIAPI
ArmbianOnceFindMmcDisk (
  IN  UINT64             BaseAddress,
  OUT ARMBIAN_ONCE_DISK  *Disk
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;
  UINTN       Index;
  BOOLEAN     Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (Index = 0; Index < Count && !Found; Index++) {
    Found = ArmbianOnceIsOnController (Handles[Index], BaseAddress) &&
            ArmbianOnceOpenDisk (Handles[Index], Disk);
  }

  FreePool (Handles);
  return Found;
}

EFI_STATUS
EFIAPI
ArmbianOnceDiskRead (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Offset,
  IN  UINTN              Size,
  OUT VOID               *Buffer
  )
{
  return Disk->DiskIo->ReadDisk (Disk->DiskIo, Disk->BlockIo->Media->MediaId, Offset, Size, Buffer);
}

STATIC
BOOLEAN
PropIs (
  IN CONST VOID   *Fdt,
  IN INT32        Node,
  IN CONST CHAR8  *Name,
  IN CONST CHAR8  *Value
  )
{
  CONST CHAR8  *Prop;
  INT32        Len;

  Prop = FdtGetProp (Fdt, Node, Name, &Len);
  return (Prop != NULL) && (Len == (INT32)AsciiStrSize (Value)) &&
         (CompareMem (Prop, Value, Len) == 0);
}

ARMBIAN_ONCE_FIT_KIND
EFIAPI
ArmbianOnceClassifyFit (
  IN  VOID   *Header,
  IN  UINTN  Size,
  OUT UINTN  *Extent  OPTIONAL
  )
{
  UINT32        Total;
  INT32         Images;
  INT32         Node;
  INT32         Len;
  CONST UINT32  *Prop;
  UINT64        Start;
  UINT64        DataSize;
  UINT64        Max;
  BOOLEAN       UBoot = FALSE;
  BOOLEAN       Rk3576 = FALSE;

  if ((Size < sizeof (FDT_HEADER)) || (FdtCheckHeader (Header) != 0)) {
    return ArmbianOnceFitNone;
  }

  Total = FdtTotalSize (Header);
  if ((Total > Size) || (Total > FIT_HEADER_MAX)) {
    return ArmbianOnceFitNone;
  }

  Images = FdtPathOffset (Header, "/images");
  if (Images < 0) {
    return ArmbianOnceFitNone;
  }

  if (FdtSubnodeOffset (Header, Images, "edk2") >= 0) {
    return ArmbianOnceFitFirmware;
  }

  //
  // mkimage -E puts each image's data after the device tree: at an absolute
  // data-position, or at data-offset from the 4-byte aligned end of the tree.
  //
  Max = Total;
  for (Node = FdtFirstSubnode (Header, Images); Node >= 0; Node = FdtNextSubnode (Header, Node)) {
    if (FdtGetProp (Header, Node, "arch", &Len) != NULL) {
      if (!PropIs (Header, Node, "arch", "arm64")) {
        return ArmbianOnceFitNone;     // built for another CPU
      }

      if (PropIs (Header, Node, "os", "u-boot")) {
        UBoot = TRUE;
        Prop  = FdtGetProp (Header, Node, "load", &Len);
        if (  (Prop != NULL) && (Len == sizeof (UINT32))
           && (Fdt32ToCpu (*Prop) >= ARMBIAN_ONCE_UBOOT_LOAD_MIN)
           && (Fdt32ToCpu (*Prop) < ARMBIAN_ONCE_UBOOT_LOAD_END))
        {
          Rk3576 = TRUE;
        }
      }
    }

    Prop = FdtGetProp (Header, Node, "data-size", &Len);
    if ((Prop == NULL) || (Len != sizeof (UINT32))) {
      continue;     // data inside the tree
    }

    DataSize = Fdt32ToCpu (*Prop);
    Prop     = FdtGetProp (Header, Node, "data-position", &Len);
    if ((Prop != NULL) && (Len == sizeof (UINT32))) {
      Start = Fdt32ToCpu (*Prop);
    } else {
      Prop = FdtGetProp (Header, Node, "data-offset", &Len);
      if ((Prop == NULL) || (Len != sizeof (UINT32))) {
        return ArmbianOnceFitNone;
      }

      Start = ALIGN_VALUE ((UINT64)Total, 4) + Fdt32ToCpu (*Prop);
    }

    Max = MAX (Max, Start + DataSize);
  }

  if (!UBoot) {
    return ArmbianOnceFitNone;
  }

  if (!Rk3576) {
    return ArmbianOnceFitOtherSoc;
  }

  if (Extent != NULL) {
    *Extent = (UINTN)ALIGN_VALUE (Max, SECTOR);
  }

  return ArmbianOnceFitUBoot;
}

ARMBIAN_ONCE_FIT_KIND
EFIAPI
ArmbianOnceClassifyFitOnDisk (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Lba,
  OUT UINTN              *Extent  OPTIONAL
  )
{
  VOID                   *Header;
  ARMBIAN_ONCE_FIT_KIND  Kind = ArmbianOnceFitNone;
  UINT64                 Offset;
  UINT64                 DiskBytes;

  Offset    = MultU64x32 (Lba, SECTOR);
  DiskBytes = MultU64x32 (Disk->BlockIo->Media->LastBlock + 1, Disk->BlockIo->Media->BlockSize);
  if (Offset + FIT_HEADER_MAX > DiskBytes) {
    return ArmbianOnceFitNone;
  }

  Header = AllocatePool (FIT_HEADER_MAX);
  if (Header == NULL) {
    return ArmbianOnceFitNone;
  }

  if (!EFI_ERROR (ArmbianOnceDiskRead (Disk, Offset, FIT_HEADER_MAX, Header))) {
    Kind = ArmbianOnceClassifyFit (Header, FIT_HEADER_MAX, Extent);
  }

  FreePool (Header);
  return Kind;
}

STATIC
BOOLEAN
SplHasTag (
  IN ARMBIAN_ONCE_DISK  *Disk,
  IN CONST CHAR8        *Tag
  )
{
  UINTN        TagSize = AsciiStrLen (Tag);
  UINTN        Size    = SIZE_1MB;
  UINT8        *Buffer;
  UINTN        Index;
  BOOLEAN      Found = FALSE;

  Buffer = AllocatePool (Size);
  if (Buffer == NULL) {
    return FALSE;
  }

  if (!EFI_ERROR (ArmbianOnceDiskRead (Disk, 64 * SECTOR, Size, Buffer))) {
    for (Index = 0; Index + TagSize <= Size && !Found; Index++) {
      Found = (Buffer[Index] == Tag[0]) && (CompareMem (Buffer + Index, Tag, TagSize) == 0);
    }
  }

  FreePool (Buffer);
  return Found;
}

//
// Where package.sh puts the idbloader in an SPI NOR image, and how far it
// may reach: the FIT starts at 0x60000.
//
#define SPI_IDB_OFFSET  0x8000
#define SPI_IDB_SIZE    (0x60000 - SPI_IDB_OFFSET)

STATIC
BOOLEAN
SpiSplHasTag (
  IN CONST CHAR8  *Tag
  )
{
  UINTN                   TagSize = AsciiStrLen (Tag);
  UNI_NOR_FLASH_PROTOCOL  *Nor;
  UINT8                   *Buffer;
  UINTN                   Index;
  BOOLEAN                 Found = FALSE;

  if (EFI_ERROR (gBS->LocateProtocol (&gUniNorFlashProtocolGuid, NULL, (VOID **)&Nor))) {
    return FALSE;
  }

  Buffer = AllocatePool (SPI_IDB_SIZE);
  if (Buffer == NULL) {
    return FALSE;
  }

  if (!EFI_ERROR (Nor->Read (Nor, SPI_IDB_OFFSET, Buffer, SPI_IDB_SIZE))) {
    for (Index = 0; Index + TagSize <= SPI_IDB_SIZE && !Found; Index++) {
      Found = (Buffer[Index] == Tag[0]) && (CompareMem (Buffer + Index, Tag, TagSize) == 0);
    }
  }

  FreePool (Buffer);
  return Found;
}

BOOLEAN
EFIAPI
ArmbianOnceSplTakesRequests (
  IN ARMBIAN_ONCE_DISK  *Disk
  )
{
  return SplHasTag (Disk, ARMBIAN_ONCE_SPL_TAG);
}

BOOLEAN
EFIAPI
ArmbianOnceSpiSplTakesRequests (
  VOID
  )
{
  return SpiSplHasTag (ARMBIAN_ONCE_SPL_TAG);
}

BOOLEAN
EFIAPI
ArmbianOnceSplTakesDrive (
  VOID
  )
{
  ARMBIAN_ONCE_DISK  Emmc;

  if (FixedPcdGetBool (PcdArmbianOnceRequestOnSd)) {
    return SpiSplHasTag (ARMBIAN_ONCE_SPL_DRIVE_TAG);
  }

  return (BOOLEAN)(  ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdDwcSdhciBaseAddress), &Emmc)
                  && SplHasTag (&Emmc, ARMBIAN_ONCE_SPL_DRIVE_TAG));
}

BOOLEAN
EFIAPI
ArmbianOnceSlotIsFree (
  IN  ARMBIAN_ONCE_DISK  *Emmc,
  OUT UINT64             *PartStart  OPTIONAL,
  OUT UINT64             *PartEnd    OPTIONAL
  )
{
  EFI_HANDLE                   *Handles;
  UINTN                        Count;
  UINTN                        Index;
  EFI_PARTITION_INFO_PROTOCOL  *Info;
  EFI_DEVICE_PATH_PROTOCOL     *DevicePath;
  UINTN                        PrefixSize;
  UINT64                       Start = 0;
  UINT64                       End   = 0;
  BOOLEAN                      Free  = TRUE;

  if (ARMBIAN_ONCE_SLOT_LBA + ARMBIAN_ONCE_SLOT_SECTORS > Emmc->BlockIo->Media->LastBlock + 1) {
    Free = FALSE;
    goto Done;
  }

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionInfoProtocolGuid, NULL, &Count, &Handles))) {
    goto Done;
  }

  PrefixSize = GetDevicePathSize (Emmc->DevicePath) - END_DEVICE_PATH_LENGTH;
  for (Index = 0; Index < Count && Free; Index++) {
    DevicePath = DevicePathFromHandle (Handles[Index]);
    if (  (DevicePath == NULL)
       || (GetDevicePathSize (DevicePath) <= PrefixSize)
       || (CompareMem (DevicePath, Emmc->DevicePath, PrefixSize) != 0)
       || EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiPartitionInfoProtocolGuid, (VOID **)&Info)))
    {
      continue;
    }

    if (Info->Type == PARTITION_TYPE_GPT) {
      if (CompareGuid (&Info->Info.Gpt.PartitionTypeGUID, &mFirmwarePartitionType)) {
        continue;
      }

      Start = Info->Info.Gpt.StartingLBA;
      End   = Info->Info.Gpt.EndingLBA + 1;
    } else if (Info->Type == PARTITION_TYPE_MBR) {
      Start = ReadUnaligned32 ((UINT32 *)Info->Info.Mbr.StartingLBA);
      End   = Start + ReadUnaligned32 ((UINT32 *)Info->Info.Mbr.SizeInLBA);
    } else {
      continue;
    }

    if ((Start < ARMBIAN_ONCE_SLOT_LBA + ARMBIAN_ONCE_SLOT_SECTORS) && (End > ARMBIAN_ONCE_SLOT_LBA)) {
      Free = FALSE;
    }
  }

  FreePool (Handles);

Done:
  if (!Free) {
    if (PartStart != NULL) {
      *PartStart = Start;
    }

    if (PartEnd != NULL) {
      *PartEnd = (End != 0) ? End - 1 : 0;
    }
  }

  return Free;
}

VOID
EFIAPI
ArmbianOnceConnectSd (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;
  UINTN       Index;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEdkiiNonDiscoverableDeviceProtocolGuid, NULL, &Count, &Handles))) {
    return;
  }

  for (Index = 0; Index < Count; Index++) {
    if (IsControllerAt (Handles[Index], FixedPcdGet32 (PcdRkSdmmcBaseAddress))) {
      gBS->ConnectController (Handles[Index], NULL, NULL, TRUE);
      break;
    }
  }

  FreePool (Handles);
}

/**
  A U-Boot FIT at sector 0x4000 of a whole disk that is neither the eMMC
  nor the SD card (USB, NVMe).
**/
STATIC
BOOLEAN
OtherDiskHasUBoot (
  VOID
  )
{
  EFI_HANDLE         *Handles;
  UINTN              Count;
  UINTN              Index;
  ARMBIAN_ONCE_DISK  Disk;
  BOOLEAN            Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (Index = 0; Index < Count && !Found; Index++) {
    Found = !ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdDwcSdhciBaseAddress)) &&
            !ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdRkSdmmcBaseAddress)) &&
            ArmbianOnceOpenDisk (Handles[Index], &Disk) &&
            (ArmbianOnceClassifyFitOnDisk (&Disk, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot);
  }

  FreePool (Handles);
  return Found;
}

EFI_STATUS
EFIAPI
ArmbianOnceProbe (
  OUT CONST CHAR16  **Where  OPTIONAL
  )
{
  ARMBIAN_ONCE_DISK      Emmc;
  ARMBIAN_ONCE_DISK      Sd;
  BOOLEAN                HaveSd;
  ARMBIAN_ONCE_FIT_KIND  SdKind;
  CONST CHAR16           *Found = NULL;

  if (Where != NULL) {
    *Where = NULL;
  }

  //
  // SPI NOR board: the request goes to the SD card, and the SPL boots only
  // the U-Boot FIT at sector 0x4000 of that card.
  //
  if (FixedPcdGetBool (PcdArmbianOnceRequestOnSd)) {
    if (  !ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdRkSdmmcBaseAddress), &Sd)
       || (ArmbianOnceClassifyFitOnDisk (&Sd, ARMBIAN_ONCE_FIT_LBA, NULL) != ArmbianOnceFitUBoot))
    {
      return EFI_NOT_FOUND;
    }

    if (!ArmbianOnceSpiSplTakesRequests ()) {
      return EFI_UNSUPPORTED;
    }

    if (Where != NULL) {
      *Where = L"the SD card";
    }

    return BootEntryUBootSystemIsHere () ? EFI_SUCCESS : EFI_NO_MEDIA;
  }

  //
  // The request goes to the eMMC, so without one there is nothing to do.
  //
  if (!ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdDwcSdhciBaseAddress), &Emmc)) {
    return EFI_NOT_FOUND;
  }

  //
  // Cheapest first.  With no card in the slot the SD disk has no media and
  // costs no read at all.
  //
  HaveSd = ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdRkSdmmcBaseAddress), &Sd);
  SdKind = HaveSd ? ArmbianOnceClassifyFitOnDisk (&Sd, ARMBIAN_ONCE_FIT_LBA, NULL) : ArmbianOnceFitNone;
  if (SdKind == ArmbianOnceFitOtherSoc) {
    DEBUG ((DEBUG_WARN, "%a: the U-Boot on the SD card is for another SoC, not listed\n", __func__));
  }

  if (SdKind == ArmbianOnceFitUBoot) {
    Found = L"the SD card";
  } else if (ArmbianOnceClassifyFitOnDisk (&Emmc, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot) {
    Found = L"the eMMC";
  } else if (OtherDiskHasUBoot ()) {
    Found = L"a USB or NVMe disk";
  } else if (  ArmbianOnceSlotIsFree (&Emmc, NULL, NULL)
            && (ArmbianOnceClassifyFitOnDisk (&Emmc, ARMBIAN_ONCE_SLOT_LBA, NULL) == ArmbianOnceFitUBoot))
  {
    Found = L"the eMMC slot";
  }

  if (Found == NULL) {
    return EFI_NOT_FOUND;
  }

  //
  // Only now, with something to boot, the 1 MiB read of the SPL.
  //
  if (!ArmbianOnceSplTakesRequests (&Emmc) && !(HaveSd && ArmbianOnceSplTakesRequests (&Sd))) {
    return EFI_UNSUPPORTED;
  }

  if (Where != NULL) {
    *Where = Found;
  }

  //
  // A U-Boot with nothing to start ends at its prompt: the copy in the slot
  // outlives the Armbian it was made for.
  //
  return BootEntryUBootSystemIsHere () ? EFI_SUCCESS : EFI_NO_MEDIA;
}

#define RELEASE_FILE_MAX  SIZE_4KB

/**
  Read up to RELEASE_FILE_MAX - 1 bytes of Path on Root, NUL terminated.
**/
STATIC
BOOLEAN
ReadSmallFile (
  IN  EFI_FILE_PROTOCOL  *Root,
  IN  CHAR16             *Path,
  OUT CHAR8              *Buffer
  )
{
  EFI_FILE_PROTOCOL  *File;
  UINTN              Size = RELEASE_FILE_MAX - 1;
  EFI_STATUS         Status;

  if (EFI_ERROR (Root->Open (Root, &File, Path, EFI_FILE_MODE_READ, 0))) {
    return FALSE;
  }

  Status = File->Read (File, &Size, Buffer);
  File->Close (File);
  if (EFI_ERROR (Status)) {
    return FALSE;
  }

  Buffer[Size] = '\0';
  return TRUE;
}

/**
  The value of Key= on a line of a shell-style release file, without
  quotes, into Value (at most Count characters with the NUL).  Only
  printable ASCII is kept.
**/
STATIC
BOOLEAN
ReleaseValue (
  IN  CONST CHAR8  *Text,
  IN  CONST CHAR8  *Key,
  OUT CHAR16       *Value,
  IN  UINTN        Count
  )
{
  UINTN        KeyLen = AsciiStrLen (Key);
  CONST CHAR8  *Line;
  UINTN        Out;

  for (Line = Text; *Line != '\0'; ) {
    if ((AsciiStrnCmp (Line, Key, KeyLen) == 0) && (Line[KeyLen] == '=')) {
      Line += KeyLen + 1;
      for (Out = 0; *Line != '\0' && *Line != '\n' && *Line != '\r' && Out + 1 < Count; Line++) {
        if ((*Line != '"') && (*Line != '\'') && (*Line >= 0x20) && (*Line < 0x7F)) {
          Value[Out++] = (CHAR16)*Line;
        }
      }

      Value[Out] = L'\0';
      return Out > 0;
    }

    while (*Line != '\0' && *Line != '\n') {
      Line++;
    }

    if (*Line == '\n') {
      Line++;
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
NameFromRoot (
  IN  EFI_FILE_PROTOCOL  *Root,
  IN  CHAR8              *Buffer,
  OUT CHAR16             *Name,
  IN  UINTN              NameCount
  )
{
  CHAR16  Version[32];
  CHAR16  Codename[24];

  if (ReadSmallFile (Root, L"\\etc\\armbian-release", Buffer)) {
    if (ReleaseValue (Buffer, "VERSION", Version, ARRAY_SIZE (Version))) {
      if (ReleaseValue (Buffer, "DISTRIBUTION_CODENAME", Codename, ARRAY_SIZE (Codename))) {
        UnicodeSPrint (Name, NameCount * sizeof (CHAR16), L"Armbian %s %s", Version, Codename);
      } else {
        UnicodeSPrint (Name, NameCount * sizeof (CHAR16), L"Armbian %s", Version);
      }

      return TRUE;
    }
  }

  return (ReadSmallFile (Root, L"\\etc\\os-release", Buffer) ||
          ReadSmallFile (Root, L"\\usr\\lib\\os-release", Buffer)) &&
         ReleaseValue (Buffer, "PRETTY_NAME", Name, NameCount);
}

EFI_STATUS
EFIAPI
ArmbianOnceSdSystemName (
  OUT CHAR16  *Name,
  IN  UINTN   NameCount
  )
{
  EFI_HANDLE                       *Handles;
  UINTN                            Count;
  UINTN                            Index;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  CHAR8                            *Buffer;
  BOOLEAN                          Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles))) {
    return EFI_NOT_FOUND;
  }

  Buffer = AllocatePool (RELEASE_FILE_MAX);
  for (Index = 0; Index < Count && Buffer != NULL && !Found; Index++) {
    if (  !ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdRkSdmmcBaseAddress))
       || EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))
       || EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
    {
      continue;
    }

    Found = NameFromRoot (Root, Buffer, Name, NameCount);
    Root->Close (Root);
  }

  if (Buffer != NULL) {
    FreePool (Buffer);
  }

  FreePool (Handles);
  return Found ? EFI_SUCCESS : EFI_NOT_FOUND;
}

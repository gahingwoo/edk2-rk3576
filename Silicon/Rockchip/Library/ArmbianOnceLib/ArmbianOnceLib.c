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

UINT8
EFIAPI
ArmbianOnceDriveOf (
  IN EFI_HANDLE  Handle
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  if (ArmbianOnceIsOnController (Handle, FixedPcdGet32 (PcdDwcSdhciBaseAddress))) {
    return AP_DRIVE_EMMC;
  }

  if (ArmbianOnceIsOnController (Handle, FixedPcdGet32 (PcdRkSdmmcBaseAddress))) {
    return AP_DRIVE_SD;
  }

  Node = DevicePathFromHandle (Handle);
  for ( ; (Node != NULL) && !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {
    if (DevicePathType (Node) != MESSAGING_DEVICE_PATH) {
      continue;
    }

    switch (DevicePathSubType (Node)) {
      case MSG_SD_DP:
        return AP_DRIVE_SD;
      case MSG_NVME_NAMESPACE_DP:
        return AP_DRIVE_NVME;
      case MSG_SATA_DP:
        return AP_DRIVE_SATA;
      case MSG_USB_DP:
      case MSG_USB_CLASS_DP:
      case MSG_USB_WWID_DP:
        return AP_DRIVE_USB;
      default:
        break;
    }
  }

  return AP_DRIVE_ANY;
}

UINT8
EFIAPI
ArmbianOnceOptionDrive (
  IN CONST VOID  *Data  OPTIONAL,
  IN UINTN       Size
  )
{
  ARMBIAN_ONCE_OPTION  Option;

  if ((Data == NULL) || (Size != sizeof (Option))) {
    return AP_DRIVE_ANY;
  }

  CopyMem (&Option, Data, sizeof (Option));
  if ((Option.Signature != ARMBIAN_ONCE_OPTION_SIGNATURE) || (Option.Drive >= AP_DRIVE_MAX)) {
    return AP_DRIVE_ANY;
  }

  return (UINT8)Option.Drive;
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

/**
  Where the device tree of the U-Boot in the FIT at Header is, from the start
  of the FIT: the one of the default configuration.
**/
STATIC
BOOLEAN
FindUBootFdt (
  IN  VOID    *Header,
  OUT UINT64  *Start,
  OUT UINTN   *Size
  )
{
  INT32         Images;
  INT32         Node;
  INT32         Len;
  CONST CHAR8   *Name;
  CONST UINT32  *Prop;

  Images = FdtPathOffset (Header, "/images");
  Node   = FdtPathOffset (Header, "/configurations");
  if ((Images < 0) || (Node < 0)) {
    return FALSE;
  }

  Name = FdtGetProp (Header, Node, "default", &Len);
  if ((Name == NULL) || (Len <= 0) || (Name[Len - 1] != '\0')) {
    return FALSE;
  }

  Node = FdtSubnodeOffset (Header, Node, Name);
  if (Node < 0) {
    return FALSE;
  }

  Name = FdtGetProp (Header, Node, "fdt", &Len);
  if ((Name == NULL) || (Len <= 0) || (Name[Len - 1] != '\0')) {
    return FALSE;
  }

  Node = FdtSubnodeOffset (Header, Images, Name);
  if (  (Node < 0)
     || ((FdtGetProp (Header, Node, "compression", &Len) != NULL) && !PropIs (Header, Node, "compression", "none")))
  {
    return FALSE;
  }

  Prop = FdtGetProp (Header, Node, "data", &Len);
  if ((Prop != NULL) && (Len > 0)) {
    *Start = (UINTN)Prop - (UINTN)Header;
    *Size  = (UINTN)Len;
    return TRUE;
  }

  Prop = FdtGetProp (Header, Node, "data-size", &Len);
  if ((Prop == NULL) || (Len != sizeof (UINT32))) {
    return FALSE;
  }

  *Size = Fdt32ToCpu (*Prop);
  Prop  = FdtGetProp (Header, Node, "data-position", &Len);
  if ((Prop != NULL) && (Len == sizeof (UINT32))) {
    *Start = Fdt32ToCpu (*Prop);
    return TRUE;
  }

  Prop = FdtGetProp (Header, Node, "data-offset", &Len);
  if ((Prop == NULL) || (Len != sizeof (UINT32))) {
    return FALSE;
  }

  *Start = ALIGN_VALUE ((UINT64)FdtTotalSize (Header), 4) + Fdt32ToCpu (*Prop);
  return TRUE;
}

//
// U-Boot's device trees have about 200 KiB.
//
#define UBOOT_FDT_MAX  SIZE_1MB

BOOLEAN
EFIAPI
ArmbianOnceMmcNumbers (
  IN  ARMBIAN_ONCE_DISK  *Disk,
  IN  UINT64             Lba,
  OUT AP_MMC             *Mmc
  )
{
  VOID     *Header;
  UINT8    *Fdt    = NULL;
  UINT64   Offset  = MultU64x32 (Lba, SECTOR);
  UINT64   Start   = 0;
  UINTN    Size    = 0;
  BOOLEAN  Known   = FALSE;

  Mmc->Sd   = AP_MMC_UNKNOWN;
  Mmc->Emmc = AP_MMC_UNKNOWN;

  Header = AllocatePool (FIT_HEADER_MAX);
  if (Header == NULL) {
    return FALSE;
  }

  if (  !EFI_ERROR (ArmbianOnceDiskRead (Disk, Offset, FIT_HEADER_MAX, Header))
     && (ArmbianOnceClassifyFit (Header, FIT_HEADER_MAX, NULL) == ArmbianOnceFitUBoot)
     && FindUBootFdt (Header, &Start, &Size)
     && (Size <= UBOOT_FDT_MAX))
  {
    Fdt = AllocatePool (Size);
  }

  FreePool (Header);
  if (Fdt != NULL) {
    Known = !EFI_ERROR (ArmbianOnceDiskRead (Disk, Offset + Start, Size, Fdt)) &&
            ApMmcFromFdt (
              Fdt,
              (UINT32)Size,
              FixedPcdGet32 (PcdRkSdmmcBaseAddress),
              FixedPcdGet32 (PcdDwcSdhciBaseAddress),
              Mmc
              );
    FreePool (Fdt);
  }

  DEBUG ((
    DEBUG_INFO,
    "%a: U-Boot calls the SD card mmc%d and the eMMC mmc%d (-1: not said)\n",
    __func__,
    (Mmc->Sd == AP_MMC_UNKNOWN) ? -1 : (INT32)Mmc->Sd,
    (Mmc->Emmc == AP_MMC_UNKNOWN) ? -1 : (INT32)Mmc->Emmc
    ));
  return Known;
}

STATIC
BOOLEAN
HasText (
  IN CONST UINT8  *Buffer,
  IN UINTN        Size,
  IN CONST CHAR8  *Text
  )
{
  UINTN  Length = AsciiStrLen (Text);
  UINTN  Index;

  for (Index = 0; Index + Length <= Size; Index++) {
    if ((Buffer[Index] == (UINT8)Text[0]) && (CompareMem (Buffer + Index, Text, Length) == 0)) {
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
ARMBIAN_ONCE_SPL
SplInBuffer (
  IN CONST UINT8  *Buffer,
  IN UINTN        Size
  )
{
  if (!HasText (Buffer, Size, ARMBIAN_ONCE_SPL_TAG)) {
    return ArmbianOnceSplNone;
  }

  return HasText (Buffer, Size, ARMBIAN_ONCE_SPL_COMMAND_TAG) ? ArmbianOnceSplCommands : ArmbianOnceSplRequests;
}

ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceDiskSpl (
  IN ARMBIAN_ONCE_DISK  *Disk
  )
{
  UINT8             *Buffer;
  ARMBIAN_ONCE_SPL  Spl = ArmbianOnceSplNone;

  Buffer = AllocatePool (SIZE_1MB);
  if (Buffer == NULL) {
    return ArmbianOnceSplNone;
  }

  if (!EFI_ERROR (ArmbianOnceDiskRead (Disk, 64 * SECTOR, SIZE_1MB, Buffer))) {
    Spl = SplInBuffer (Buffer, SIZE_1MB);
  }

  FreePool (Buffer);
  return Spl;
}

ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceBoardSpl (
  IN ARMBIAN_ONCE_DISK  *Emmc,
  IN ARMBIAN_ONCE_DISK  *Sd  OPTIONAL
  )
{
  ARMBIAN_ONCE_SPL  Spl;

  Spl = ArmbianOnceDiskSpl (Emmc);
  if ((Spl == ArmbianOnceSplNone) && (Sd != NULL)) {
    Spl = ArmbianOnceDiskSpl (Sd);
  }

  return Spl;
}

//
// Where package.sh puts the idbloader in an SPI NOR image, and how far it
// may reach: the FIT starts at 0x60000.
//
#define SPI_IDB_OFFSET  0x8000
#define SPI_IDB_SIZE    (0x60000 - SPI_IDB_OFFSET)

ARMBIAN_ONCE_SPL
EFIAPI
ArmbianOnceSpiSpl (
  VOID
  )
{
  UNI_NOR_FLASH_PROTOCOL  *Nor;
  UINT8                   *Buffer;
  ARMBIAN_ONCE_SPL        Spl = ArmbianOnceSplNone;

  if (EFI_ERROR (gBS->LocateProtocol (&gUniNorFlashProtocolGuid, NULL, (VOID **)&Nor))) {
    return ArmbianOnceSplNone;
  }

  Buffer = AllocatePool (SPI_IDB_SIZE);
  if (Buffer == NULL) {
    return ArmbianOnceSplNone;
  }

  if (!EFI_ERROR (Nor->Read (Nor, SPI_IDB_OFFSET, Buffer, SPI_IDB_SIZE))) {
    Spl = SplInBuffer (Buffer, SPI_IDB_SIZE);
  }

  FreePool (Buffer);
  return Spl;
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
FindOtherUBoot (
  OUT ARMBIAN_ONCE_DISK  *Disk
  )
{
  EFI_HANDLE         *Handles;
  UINTN              Count;
  UINTN              Index;
  BOOLEAN            Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (Index = 0; Index < Count && !Found; Index++) {
    Found = !ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdDwcSdhciBaseAddress)) &&
            !ArmbianOnceIsOnController (Handles[Index], FixedPcdGet32 (PcdRkSdmmcBaseAddress)) &&
            ArmbianOnceOpenDisk (Handles[Index], Disk) &&
            (ArmbianOnceClassifyFitOnDisk (Disk, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot);
  }

  FreePool (Handles);
  return Found;
}

EFI_STATUS
EFIAPI
ArmbianOnceProbe (
  OUT ARMBIAN_ONCE_FOUND  *Found
  )
{
  ARMBIAN_ONCE_DISK      Emmc;
  ARMBIAN_ONCE_DISK      Sd;
  ARMBIAN_ONCE_DISK      Other;
  ARMBIAN_ONCE_DISK      *Disk = NULL;
  UINT64                 Lba   = ARMBIAN_ONCE_FIT_LBA;
  BOOLEAN                HaveSd;
  ARMBIAN_ONCE_FIT_KIND  SdKind;

  Found->Where    = NULL;
  Found->Spl      = ArmbianOnceSplNone;
  Found->Mmc.Sd   = AP_MMC_UNKNOWN;
  Found->Mmc.Emmc = AP_MMC_UNKNOWN;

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

    Found->Spl = ArmbianOnceSpiSpl ();
    if (Found->Spl == ArmbianOnceSplNone) {
      return EFI_UNSUPPORTED;
    }

    Found->Where = L"the SD card";
    ArmbianOnceMmcNumbers (&Sd, ARMBIAN_ONCE_FIT_LBA, &Found->Mmc);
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
    Found->Where = L"the SD card";
    Disk         = &Sd;
  } else if (ArmbianOnceClassifyFitOnDisk (&Emmc, ARMBIAN_ONCE_FIT_LBA, NULL) == ArmbianOnceFitUBoot) {
    Found->Where = L"the eMMC";
    Disk         = &Emmc;
  } else if (FindOtherUBoot (&Other)) {
    Found->Where = L"a USB or NVMe disk";
    Disk         = &Other;
  } else if (  ArmbianOnceSlotIsFree (&Emmc, NULL, NULL)
            && (ArmbianOnceClassifyFitOnDisk (&Emmc, ARMBIAN_ONCE_SLOT_LBA, NULL) == ArmbianOnceFitUBoot))
  {
    Found->Where = L"the eMMC slot";
    Disk         = &Emmc;
    Lba          = ARMBIAN_ONCE_SLOT_LBA;
  }

  if (Disk == NULL) {
    return EFI_NOT_FOUND;
  }

  //
  // Only now, with something to boot, the 1 MiB read of the SPL.
  //
  Found->Spl = ArmbianOnceBoardSpl (&Emmc, HaveSd ? &Sd : NULL);
  if (Found->Spl == ArmbianOnceSplNone) {
    return EFI_UNSUPPORTED;
  }

  ArmbianOnceMmcNumbers (Disk, Lba, &Found->Mmc);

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

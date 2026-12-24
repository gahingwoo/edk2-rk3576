/** @file
 *
 *  This firmware for the start list, edk2-extras' SystemPickerLib: the board's
 *  name and link, Armbian's own U-Boot (docs/ARMBIAN-CHAINLOAD.md) and the GPU
 *  that can be hidden from Windows.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/ArmbianOnceLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/SystemPickerLib.h>
#include <VarStoreData.h>

#include "PlatformBm.h"
#include "ProjectLink.h"

STATIC CHAR16  mBoard[64];

STATIC
BOOLEAN
EFIAPI
SystemsHaveTouchKeys (
  VOID
  )
{
  return PlatformHasTouchKeys ();
}

/**
  A U-Boot on the SD card is named after the card, and after the system on it
  when the card says which ("SD card U-Boot (Armbian 26.11.0 resolute)").  The
  others keep "Armbian (U-Boot)".
**/
STATIC
EFI_STATUS
EFIAPI
SystemsProbeUBoot (
  IN OUT CHAR16  *Name,
  IN     UINTN   NameChars
  )
{
  EFI_STATUS    Status;
  CONST CHAR16  *Where;
  CHAR16        System[64];

  ArmbianOnceConnectSd ();
  Status = ArmbianOnceProbe (&Where);
  if (Status == EFI_NO_MEDIA) {
    Status = EFI_SUCCESS;                // a U-Boot; SystemPickerLib looks for the system
  }

  DEBUG ((DEBUG_INFO, "%a: U-Boot on %s (%r)\n", __func__, (Where != NULL) ? Where : L"no disk", Status));
  if (EFI_ERROR (Status) || (Where == NULL) || (StrCmp (Where, L"the SD card") != 0)) {
    return Status;
  }

  if (!EFI_ERROR (ArmbianOnceSdSystemName (System, ARRAY_SIZE (System)))) {
    UnicodeSPrint (Name, NameChars * sizeof (CHAR16), L"SD card U-Boot (%s)", System);
  } else {
    StrCpyS (Name, NameChars, L"SD card U-Boot");
  }

  return EFI_SUCCESS;
}

/**
  The eMMC's device path says eMMC on a board, but not in QEMU
  (Platform/QemuTest).
**/
STATIC
BOOT_ENTRY_DRIVE
EFIAPI
SystemsDriveOf (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  )
{
  ARMBIAN_ONCE_DISK  Emmc;
  UINTN              Size;

  if (ArmbianOnceFindMmcDisk (FixedPcdGet32 (PcdDwcSdhciBaseAddress), &Emmc)) {
    Size = GetDevicePathSize (Emmc.DevicePath) - END_DEVICE_PATH_LENGTH;
    if ((GetDevicePathSize (DevicePath) > Size) && (CompareMem (DevicePath, Emmc.DevicePath, Size) == 0)) {
      return BootEntryDriveEmmc;
    }
  }

  return BootEntryDriveUnknown;
}

STATIC
BOOLEAN
EFIAPI
SystemsWindowsHasGpu (
  VOID
  )
{
  return (BOOLEAN)(  ((PcdGet32 (PcdConfigTableMode) & CONFIG_TABLE_MODE_ACPI) != 0)
                  && (PcdGet8 (PcdAcpiGpu) == ACPI_GPU_ON));
}

STATIC
EFI_STATUS
EFIAPI
SystemsHideGpu (
  IN BOOLEAN  Hide
  )
{
  return PcdSetBoolS (PcdAcpiGpuHideOnce, Hide);
}

STATIC
BOOLEAN
EFIAPI
SystemsUBootTakesDrive (
  VOID
  )
{
  return ArmbianOnceSplTakesDrive ();
}

/**
  Volatile: it is for ArmbianOnce, which is started next.
**/
STATIC
EFI_STATUS
EFIAPI
SystemsSendUBootTo (
  IN BOOT_ENTRY_DRIVE  Drive
  )
{
  EFI_STATUS  Status;
  UINT8       Value;

  Value  = (UINT8)Drive;
  Status = gRT->SetVariable (
                  ARMBIAN_ONCE_DRIVE_VARIABLE,
                  &gRockchipArmbianOnceFileGuid,
                  (Drive != BootEntryDriveUnknown) ? EFI_VARIABLE_BOOTSERVICE_ACCESS : 0,
                  (Drive != BootEntryDriveUnknown) ? sizeof (Value) : 0,
                  &Value
                  );
  return ((Drive == BootEntryDriveUnknown) && (Status == EFI_NOT_FOUND)) ? EFI_SUCCESS : Status;
}

STATIC SYSTEM_PICKER_PLATFORM  mSystems = {
  .Board           = mBoard,
  .Link            = PROJECT_LINK,
  .LinkMore        = PROJECT_LINK_MORE,
  .Qr              = mProjectQr,
  .QrSize          = PROJECT_QR_SIZE,
  .SettingsGuid    = &gRK3576DxeFormSetGuid,
  .DriveOf         = SystemsDriveOf,
  .HasTouchKeys    = SystemsHaveTouchKeys,
  .ProbeUBoot      = SystemsProbeUBoot,
  .WindowsHasGpu   = SystemsWindowsHasGpu,
  .HideGpu         = SystemsHideGpu,
  .UBootTakesDrive = SystemsUBootTakesDrive,
  .SendUBootTo     = SystemsSendUBootTo,
  .NoLateUBoot     = TRUE
};

VOID
PlatformInitSystems (
  VOID
  )
{
  UnicodeSPrint (mBoard, sizeof (mBoard), L"%a", (CHAR8 *)PcdGetPtr (PcdPlatformName));
  mSystems.Version = (CONST CHAR16 *)PcdGetPtr (PcdFirmwareVersionString);
  if (PlatformFvHasFile (&gRockchipArmbianOnceFileGuid)) {
    mSystems.ArmbianFile = &gRockchipArmbianOnceFileGuid;
  }

  SystemPickerInit (&mSystems);
}

VOID
PlatformFindSystems (
  VOID
  )
{
  EFI_HANDLE  *Handles;
  UINTN       Count;

  //
  // RkFvbDxe marks the disk this firmware and its variables are on.
  //
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gRockchipFirmwareBootDeviceProtocolGuid, NULL, &Count, &Handles))) {
    SystemPickerFindSystems (NULL);
    return;
  }

  SystemPickerFindSystems ((Count == 1) ? Handles[0] : NULL);
  FreePool (Handles);
}

/** @file
  Head file for BDS Platform specific code

  Copyright (C) 2015-2016, Red Hat, Inc.
  Copyright (c) 2004 - 2008, Intel Corporation. All rights reserved.<BR>
  Copyright (c) 2016, Linaro Ltd. All rights reserved.<BR>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#ifndef PLATFORM_BM_H_
#define PLATFORM_BM_H_

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

/**
  Use SystemTable Conout to stop video based Simple Text Out consoles from
  going to the video device. Put up LogoFile on every video device that is a
  console.

  @param[in]  LogoFile   File name of logo to display on the center of the
                         screen.

  @retval EFI_SUCCESS     ConsoleControl has been flipped to graphics and logo
                          displayed.
  @retval EFI_UNSUPPORTED Logo not found
**/
EFI_STATUS
EnableQuietBoot (
  IN  EFI_GUID  *LogoFile
  );

/**
  Use SystemTable Conout to turn on video based Simple Text Out consoles. The
  Simple Text Out screens will now be synced up with all non video output
  devices

  @retval EFI_SUCCESS     UGA devices are back in text mode and synced up.
**/
EFI_STATUS
DisableQuietBoot (
  VOID
  );

/**
  On a board that offers "CPU Maximum Frequency" Max, ask once which to use
  (CpuMaxFreqAsk.c).  Restarts the board when the answer changes it.
**/
VOID
PlatformAskCpuMaxFreqOnce (
  VOID
  );

/**
  Give each Windows installation a boot option named after its version,
  first in BootOrder when it is added (WindowsBoot.c).
**/
VOID
PlatformSyncWindowsBootOptions (
  VOID
  );

/**
  Move Boot#### OptionNumber to the front of BootOrder, adding it there if
  BootOrder does not list it (WindowsBoot.c).
**/
VOID
PlatformMoveBootOptionToFront (
  IN UINTN  OptionNumber
  );

//
// Vendor GUID of WindowsBootPartitions and DefaultBootTarget.
//
extern EFI_GUID  gPlatformWindowsBootVarGuid;

/**
  The Windows ESPs the last PlatformSyncWindowsBootOptions found: kind and
  first-sighting place of each, and its boot target (WindowsBoot.c).
**/
UINTN
PlatformWindowsFound (
  OUT UINT8   *Kind,
  OUT UINT32  *SeenIndex,
  IN  UINTN   Max
  );

EFI_DEVICE_PATH_PROTOCOL *
PlatformWindowsTarget (
  IN UINTN  Index
  );

/**
  Put the default boot entry first in BootOrder (DefaultBoot.c).  After
  PlatformSyncWindowsBootOptions.
**/
VOID
PlatformApplyDefaultBootEntry (
  VOID
  );

/**
  Note the first boot option now, and from here on take a different first
  option, put there in setup or the UEFI Shell before the OS starts, as the
  new default (DefaultBoot.c).  At the end of AfterConsole.
**/
VOID
PlatformWatchDefaultBootEntry (
  VOID
  );

/**
  TRUE when DefaultBootOs is Armbian (U-Boot) (DefaultBoot.c).
**/
BOOLEAN
PlatformDefaultIsArmbian (
  VOID
  );

/**
  The drive of the Armbian that is the default (AP_DRIVE_*, ArmbianPlan.h), or
  AP_DRIVE_ANY when none is remembered (DefaultBoot.c).
**/
UINT8
PlatformDefaultArmbianDrive (
  VOID
  );

/**
  Remember Drive for PlatformDefaultArmbianDrive; AP_DRIVE_ANY forgets it.
**/
VOID
PlatformSetDefaultArmbianDrive (
  IN UINT8  Drive
  );

/**
  TRUE when the remembered default is a Windows whose partition is not
  connected: its drive is slow or unplugged (DefaultBoot.c).  After
  PlatformApplyDefaultBootEntry, which forgets one that is gone.
**/
BOOLEAN
PlatformDefaultWindowsIsAway (
  VOID
  );

/**
  TRUE when Option boots one of the Windows installations
  PlatformSyncWindowsBootOptions found this boot (DefaultBoot.c).
**/
BOOLEAN
PlatformIsWindowsOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

/**
  The name of the Windows on ESP Index, from its BCD (WindowsBoot.c).
**/
CONST CHAR16 *
PlatformWindowsName (
  IN UINTN  Index
  );

/**
  The ESP index (PlatformWindowsTarget) of the Windows Option boots, or
  MAX_UINTN (DefaultBoot.c).
**/
UINTN
PlatformWindowsOptionEsp (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

//
// A system the picker lists, and Boot Settings > Default System.
//
typedef struct {
  UINTN           Option;     // its place in the Options array
  CONST CHAR16    *Name;      // what both show
  CONST CHAR16    *Detail;    // less important, dim behind it, or NULL
} PLATFORM_SYSTEM;

/**
  The systems the picker lists, in BootOrder order: one per Windows the
  firmware found (its first shown, active option) and each "Armbian (U-Boot)"
  (OsPicker.c).  A Windows is named after its BCD (PlatformWindowsName),
  whatever its option's description says, so that every page shows the
  same name.  Fills Systems and returns how many, at most Max.
**/
UINTN
PlatformListSystems (
  IN  EFI_BOOT_MANAGER_LOAD_OPTION  *Options,
  IN  UINTN                         Count,
  OUT PLATFORM_SYSTEM               *Systems,
  IN  UINTN                         Max
  );

/**
  "Boot Style": BOOT_STYLE_QUICK (the picker) or BOOT_STYLE_NORMAL
  (BootSettings.c).
**/
UINT8
PlatformBootStyle (
  VOID
  );

/**
  Add the "Boot Settings" page to the HII database (BootSettings.c).  In
  AfterConsole, before the picker, which can open Setup.
**/
VOID
PlatformInstallBootSettings (
  VOID
  );

/**
  What the list calls Option, an "Armbian (U-Boot)": the drive it is for, or
  for an option without one the drive of the system its U-Boot starts first, "Armbian (NVMe)", or "Linux (NVMe)" when it does not say that it is
  Armbian, with *Detail "via U-Boot" (PlatformBm.c).  The boot option keeps
  its description.  Name stays valid until the next call for the same drive.

  @param[in]  Option    PlatformIsArmbianOnceOption
  @param[in]  Language  for HiiGetString, NULL: the one set in Setup
  @param[out] Detail    NULL when NULL is returned

  @return  NULL when the drive cannot be told
**/
CONST CHAR16 *
PlatformArmbianName (
  IN  CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option,
  IN  CONST CHAR8                         *Language  OPTIONAL,
  OUT CONST CHAR16                        **Detail
  );

/**
  The same for the default Armbian when its drive is not here this time, else
  NULL (PlatformBm.c).
**/
CONST CHAR16 *
PlatformArmbianAwayName (
  IN CONST CHAR8  *Language  OPTIONAL
  );

/**
  The drive Option, an "Armbian (U-Boot)", starts from (AP_DRIVE_*,
  ArmbianPlan.h), AP_DRIVE_ANY when it does not say (PlatformBm.c).
**/
UINT8
PlatformArmbianDrive (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

/**
  FALSE when the drive Option, an "Armbian (U-Boot)", starts from has no
  system any more: the card was taken out (PlatformBm.c).
**/
BOOLEAN
PlatformArmbianIsHere (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

/**
  TRUE when Option is "Armbian (U-Boot)" (PlatformBm.c).
**/
BOOLEAN
PlatformIsArmbianOnceOption (
  IN CONST EFI_BOOT_MANAGER_LOAD_OPTION  *Option
  );

/**
  The kind of disk DevicePath is on: "eMMC", "SD", "NVMe", "USB", ...
  (WindowsBoot.c).
**/
CONST CHAR16 *
PlatformDiskKind (
  IN EFI_DEVICE_PATH_PROTOCOL  *DevicePath
  );

/**
  Why the picker did not list the systems this time, in the language being
  shown, when an OS installation is the only reason; else NULL.  The caller
  frees it (OsPicker.c).
**/
CHAR16 *
PlatformPickerNotice (
  VOID
  );

/**
  TRUE while an OS installation may be running, so that Armbian must not be
  started as the default: a FAT volume holds \sources\boot.wim or
  \EFI\Rockchip\os-setup-pending (OsPicker.c, WbpHoldArmbian).
**/
BOOLEAN
PlatformOsSetupPending (
  VOID
  );

/**
  The HII handle of PlatformBmStrings.uni (PlatformBm.c), or NULL.
**/
EFI_HII_HANDLE
PlatformBmStrings (
  VOID
  );

/**
  With two or more systems to start, list them on the screen for the
  OsPickerTimeout seconds and start the one chosen, or the default
  (OsPicker.c).  Last in AfterConsole.  Returns when nothing was started,
  or what was started came back.
**/
VOID
PlatformPickOs (
  VOID
  );

/**
  Whether a touch screen drives the keys (TouchKeysDxe's text input with an
  absolute pointer).  PlatformBm.c.
**/
BOOLEAN
PlatformHasTouchKeys (
  VOID
  );

/**
  Start the USB disk mode when an installer has left a request for it
  (UsbDiskAuto.c).  Does not return then; otherwise nothing has changed.
**/
VOID
PlatformUsbDiskAuto (
  VOID
  );

/**
  Whether this firmware has USB disk mode, for somebody at the board.
**/
BOOLEAN
PlatformUsbDiskBuilt (
  VOID
  );

/**
  From now on F3 is noted, for PlatformUsbDiskKey.
**/
VOID
PlatformUsbDiskWatchKey (
  VOID
  );

/**
  Open USB disk mode's setup pages.  A session ends with a restart; returns,
  with an empty screen, when the pages were left.
**/
VOID
PlatformUsbDiskOpen (
  VOID
  );

/**
  PlatformUsbDiskOpen when F3 was typed.  TRUE: it was, and the pages were
  left again.
**/
BOOLEAN
PlatformUsbDiskKey (
  VOID
  );

#endif // PLATFORM_BM_H_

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
  The HII handle of PlatformBmStrings.uni (PlatformBm.c), or NULL.
**/
EFI_HII_HANDLE
PlatformBmStrings (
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
  Is there an application FileGuid in the firmware volume this is in
  (PlatformBm.c)?
**/
BOOLEAN
PlatformFvHasFile (
  CONST EFI_GUID  *FileGuid
  );

/**
  Tell SystemPickerLib about this board (Systems.c).  First in BeforeConsole.
**/
VOID
PlatformInitSystems (
  VOID
  );

/**
  Find the systems and give them their boot options (Systems.c).  Once the
  disks are connected.
**/
VOID
PlatformFindSystems (
  VOID
  );

#endif // PLATFORM_BM_H_

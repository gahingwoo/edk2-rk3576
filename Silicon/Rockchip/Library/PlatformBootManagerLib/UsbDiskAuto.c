/** @file
 *
 *  An installer on a PC asks for the storage of this board as a USB disk,
 *  once: edk2-extras docs/USB-DISK-AUTO.md.  The work is in UsbDiskModeDxe.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/UsbDiskAuto.h>

#include "PlatformBm.h"

VOID
PlatformUsbDiskAuto (
  VOID
  )
{
  EXTRAS_USB_DISK_AUTO_PROTOCOL  *Auto;

  if (EFI_ERROR (gBS->LocateProtocol (&gExtrasUsbDiskAutoProtocolGuid, NULL, (VOID **)&Auto)) ||
      EFI_ERROR (Auto->Take (Auto)))
  {
    return;
  }

  EfiBootManagerConnectAll ();
  Auto->Run (Auto);                      // ends with a restart
}

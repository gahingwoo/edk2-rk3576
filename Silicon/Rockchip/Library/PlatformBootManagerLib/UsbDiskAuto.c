/** @file
 *
 *  An installer on a PC asks for the storage of this board as a USB disk,
 *  once: edk2-extras docs/USB-DISK-AUTO.md.  The work is in UsbDiskModeDxe.
 *
 *  And the short way for somebody at the board: the last entry of the list
 *  of systems (OsPicker.c), and F3 there or, with no list, under the logo.
 *  Both open the setup pages of USB disk mode, which ask for the storage and
 *  read only or not.  Neither is there in a firmware without the mode.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/SimpleTextInEx.h>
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

//
// UefiBootManagerLib's hotkey service (BmHotkey.c), in this same module
// (BdsDxe): it sees the keys typed in the pages too, and Esc there would
// open Setup afterwards.
//
extern EFI_EVENT                     mBmHotkeyTriggered;
extern EFI_BOOT_MANAGER_LOAD_OPTION  mBmHotkeyBootOption;

STATIC volatile BOOLEAN  mKeyTyped;

STATIC
EFI_STATUS
EFIAPI
UsbDiskKeyNotify (
  IN EFI_KEY_DATA  *KeyData
  )
{
  mKeyTyped = TRUE;
  return EFI_SUCCESS;
}

STATIC
EXTRAS_USB_DISK_AUTO_PROTOCOL *
UsbDiskPages (
  VOID
  )
{
  EXTRAS_USB_DISK_AUTO_PROTOCOL  *Auto;

  if (EFI_ERROR (gBS->LocateProtocol (&gExtrasUsbDiskAutoProtocolGuid, NULL, (VOID **)&Auto)) || (Auto->Revision < 2)) {
    return NULL;
  }

  return Auto;
}

BOOLEAN
PlatformUsbDiskBuilt (
  VOID
  )
{
  return (BOOLEAN)(UsbDiskPages () != NULL);
}

VOID
PlatformUsbDiskWatchKey (
  VOID
  )
{
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *InputEx;
  EFI_KEY_DATA                       Key;
  VOID                               *Handle;
  EFI_STATUS                         Status;

  if (!PlatformUsbDiskBuilt ()) {
    return;
  }

  ZeroMem (&Key, sizeof (Key));
  Key.Key.ScanCode = SCAN_F3;
  Status           = gBS->HandleProtocol (gST->ConsoleInHandle, &gEfiSimpleTextInputExProtocolGuid, (VOID **)&InputEx);
  if (!EFI_ERROR (Status)) {
    Status = InputEx->RegisterKeyNotify (InputEx, &Key, UsbDiskKeyNotify, &Handle);
  }

  DEBUG ((DEBUG_INFO, "%a: F3 opens USB disk mode: %r\n", __func__, Status));
}

VOID
PlatformUsbDiskOpen (
  VOID
  )
{
  EXTRAS_USB_DISK_AUTO_PROTOCOL  *Auto;

  Auto = UsbDiskPages ();
  if (Auto == NULL) {
    return;
  }

  EfiBootManagerConnectAll ();           // any disk may be the wanted one
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  gST->ConOut->ClearScreen (gST->ConOut);
  Auto->Open (Auto);

  //
  // Left again without a session.  What was typed there is not for the boot
  // manager.
  //
  mKeyTyped = FALSE;
  if (mBmHotkeyTriggered != NULL) {
    gBS->CheckEvent (mBmHotkeyTriggered);
  }

  if (mBmHotkeyBootOption.OptionNumber != LoadOptionNumberUnassigned) {
    EfiBootManagerFreeLoadOption (&mBmHotkeyBootOption);
    mBmHotkeyBootOption.OptionNumber = LoadOptionNumberUnassigned;
  }

  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  gST->ConOut->ClearScreen (gST->ConOut);
}

BOOLEAN
PlatformUsbDiskKey (
  VOID
  )
{
  if (!mKeyTyped) {
    return FALSE;
  }

  mKeyTyped = FALSE;
  DEBUG ((DEBUG_INFO, "%a: F3\n", __func__));
  PlatformUsbDiskOpen ();
  return TRUE;
}

/** @file
 *
 *  DRD0, the port MaskROM uses, as a USB device: the platform side of
 *  ExtrasPkg's USB disk mode (Protocol/UsbDevicePort.h).
 *
 *  Normally this firmware runs DRD0 as a host, at high speed, without its
 *  USBDP PHY.  When the mode starts:
 *
 *    Enter       XhciDxe is made to let go of the controller for good, and
 *                the board turns the port's 5 V off and shows itself as a
 *                device on the CC lines (UsbDevicePortPrepare).
 *    GetState    What the board's Type-C controller says: VBUS there, and
 *                which way round the plug is.
 *    Connect     The USBDP PHY's USB3 half, for that orientation, the core
 *                reset and in device mode, and "VBUS valid" for the core.
 *    Disconnect  VBUS not valid, U3 port off.
 *
 *  VBUS valid: the core connects only while its USB2 PHY says so.  Whether
 *  the SoC's VBUS detect pin is wired differs from board to board, so the
 *  PHY's input is overridden through its GRF, the way mainline's
 *  phy-rockchip-usbdp.c does when a Type-C cable is attached
 *  (rk3576_udphy_cfgs: bvalid_phy_con and bvalid_grf_con).
 *
 *  There is no way back to host mode but a reset, which the mode ends with.
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/OtpLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/RockchipPlatformLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/PciIo.h>
#include <Protocol/NorFlashProtocol.h>
#include <Protocol/UsbDevicePort.h>
#include <Protocol/UsbDiskAuto.h>

#include <Soc.h>
#include "UsbHcd.h"

#define PORT  0

//
// USB2PHY0 GRF.  High 16 bits: write enable.
//
#define U2PHY0_BVALID_GRF_CON  (USB2PHY0_BASE + 0x0000)   // bits 15:14, 3 on, 1 off
#define U2PHY0_BVALID_PHY_CON  (USB2PHY0_BASE + 0x0010)   // bits 1:0, 3 on, 2 off
#define U2PHY0_STATUS          (USB2PHY0_BASE + 0x0080)   // bit 0 bvalid, bit 1 avalid

STATIC CHAR8                  mSerial[17];
STATIC USB_TYPEC_ORIENTATION  mOrientation;

STATIC
VOID
VbusValid (
  IN BOOLEAN  On
  )
{
  MmioWrite32 (U2PHY0_BVALID_PHY_CON, (0x3U << 16) | (On ? 0x3U : 0x2U));
  MmioWrite32 (U2PHY0_BVALID_GRF_CON, (0xC000U << 16) | (On ? 0xC000U : 0x4000U));
}

/**
  The handle UsbHcd.c registered DRD0 on.
**/
STATIC
EFI_HANDLE
FindController (
  VOID
  )
{
  EFI_HANDLE               *Handles;
  EFI_HANDLE               Found;
  UINTN                    Count;
  UINTN                    Index;
  NON_DISCOVERABLE_DEVICE  *Device;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEdkiiNonDiscoverableDeviceProtocolGuid, NULL, &Count, &Handles))) {
    return NULL;
  }

  Found = NULL;
  for (Index = 0; Index < Count; Index++) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[Index], &gEdkiiNonDiscoverableDeviceProtocolGuid, (VOID **)&Device)) &&
        (Device->Resources != NULL) && (Device->Resources->AddrRangeMin == USB_DRD0_BASE))
    {
      Found = Handles[Index];
      break;
    }
  }

  FreePool (Handles);
  return Found;
}

STATIC
EFI_STATUS
EFIAPI
PortEnter (
  IN EXTRAS_USB_DEVICE_PORT_PROTOCOL  *This
  )
{
  EFI_STATUS           Status;
  EFI_HANDLE           Controller;
  EFI_PCI_IO_PROTOCOL  *PciIo;

  Controller = FindController ();
  if (Controller == NULL) {
    return EFI_NOT_FOUND;
  }

  //
  // Exclusive: DxeCore stops XhciDxe on this controller, with everything
  // plugged into it, and keeps every driver from starting on it again.
  //
  Status = gBS->OpenProtocol (
                  Controller,
                  &gEfiPciIoProtocolGuid,
                  (VOID **)&PciIo,
                  gImageHandle,
                  Controller,
                  EFI_OPEN_PROTOCOL_BY_DRIVER | EFI_OPEN_PROTOCOL_EXCLUSIVE
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "UsbDevicePort: the host stack keeps DRD0: %r\n", Status));
    return Status;
  }

  //
  // The port is no display any more: UsbcDpDisplayDxe, if it runs a monitor
  // there, stops talking to the Type-C controller.
  //
  PcdSet32S (PcdUsbcDpBootState, 0);

  VbusValid (FALSE);
  Status = UsbDevicePortPrepare (PORT);
  if (EFI_ERROR (Status)) {
    //
    // Without the Type-C controller: Rd is its power-on state, so the port
    // may well work.  GetState will say.
    //
    DEBUG ((DEBUG_ERROR, "UsbDevicePort: UsbDevicePortPrepare: %r\n", Status));
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PortGetState (
  IN  EXTRAS_USB_DEVICE_PORT_PROTOCOL  *This,
  OUT EXTRAS_USB_DEVICE_PORT_STATE     *State
  )
{
  EFI_STATUS             Status;
  USB_TYPEC_ORIENTATION  Orientation;

  Status = UsbDevicePortAttached (PORT, &State->Attached, &Orientation);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (State->Attached && (Orientation == UsbTypeCOrientationUnknown) && (mOrientation != UsbTypeCOrientationUnknown)) {
    //
    // VBUS and no Rp for a moment: a measurement that fell into a message
    // on the CC line.  The plug has not turned round.
    //
    Orientation = mOrientation;
  }

  mOrientation       = State->Attached ? Orientation : UsbTypeCOrientationUnknown;
  State->Orientation = (UINT8)mOrientation;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PortConnect (
  IN     EXTRAS_USB_DEVICE_PORT_PROTOCOL  *This,
  IN OUT BOOLEAN                          *SuperSpeed
  )
{
  EFI_STATUS  Status;

  Status = UsbHcdDeviceModeInit (mOrientation, SuperSpeed);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  VbusValid (TRUE);
  DEBUG ((
    DEBUG_INFO,
    "UsbDevicePort: DRD0 in device mode, orientation %u, USB3 PHY %a, u2phy0 status 0x%08x\n",
    mOrientation,
    *SuperSpeed ? "up" : "off",
    MmioRead32 (U2PHY0_STATUS)
    ));
  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
PortDisconnect (
  IN EXTRAS_USB_DEVICE_PORT_PROTOCOL  *This
  )
{
  VbusValid (FALSE);
  UsbHcdDeviceModeOff ();
}

STATIC EXTRAS_USB_DEVICE_PORT_PROTOCOL  mPort = {
  EXTRAS_USB_DEVICE_PORT_REVISION,
  USB_DRD0_BASE,
  TRUE,                                  // the USBDP PHY's lanes, on all three boards
  ExtrasUsbConnectorTypeC,
  NULL,
  mSerial,
  PortEnter,
  PortGetState,
  PortConnect,
  PortDisconnect
};

//
// For an installer: edk2-extras docs/USB-DISK-AUTO.md.
//
STATIC CONST EXTRAS_USB_DISK_REGION  mRegions[] = {
  { 34 * 512,     0x3FFF * 512  },       // the place, idblock; then the Armbian request
  { 0x4000 * 512, 0x10000 * 512 }        // FIT with the variable store; then the Armbian slot
};
STATIC EXTRAS_USB_DISK_PLATFORM_PROTOCOL  mPlatform = {
  EXTRAS_USB_DISK_PLATFORM_REVISION,
  0,                                     // PcdUsbDiskBoardId
  NULL,
  ARRAY_SIZE (mRegions),
  mRegions,
  &gRockchipResetTypeMaskromGuid,
  NULL
};

/**
  Firmware on the SPI NOR flash (ROCK 4D): the request is there too.
**/
STATIC
EFI_STATUS
EFIAPI
SpiPlaceAccess (
  IN     EXTRAS_USB_DISK_PLATFORM_PROTOCOL  *This,
  IN     BOOLEAN                            Write,
  IN OUT VOID                               *Buffer
  )
{
  EFI_STATUS              Status;
  UNI_NOR_FLASH_PROTOCOL  *Flash;

  Status = gBS->LocateProtocol (&gUniNorFlashProtocolGuid, NULL, (VOID **)&Flash);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Flash->GetSize (Flash) == 0) {
    return EFI_NOT_FOUND;
  }

  if (!Write) {
    return Flash->Read (Flash, EXTRAS_USB_DISK_PLACE_OFFSET, Buffer, EXTRAS_USB_DISK_PLACE_SIZE);
  }

  Status = Flash->Erase (Flash, EXTRAS_USB_DISK_PLACE_OFFSET, EXTRAS_USB_DISK_PLACE_SIZE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return Flash->Write (Flash, EXTRAS_USB_DISK_PLACE_OFFSET, Buffer, EXTRAS_USB_DISK_PLACE_SIZE);
}

EFI_STATUS
UsbDevicePortInstall (
  VOID
  )
{
  EFI_STATUS    Status;
  EFI_HANDLE    Handle;
  UINT8         Id[16];
  UINT64        Hash;
  UINTN         Index;
  CONST CHAR16  *Marking;

  switch (FixedPcdGet8 (PcdUsbDevicePortConnector)) {
    case 1:
      mPort.Connector = ExtrasUsbConnectorTypeC;
      break;
    case 2:
      mPort.Connector = ExtrasUsbConnectorTypeAUpper;
      break;
    default:
      return EFI_UNSUPPORTED;
  }

  Marking = (CONST CHAR16 *)FixedPcdGetPtr (PcdUsbDevicePortMarking);
  if (Marking[0] != L'\0') {
    mPort.Marking = Marking;
  }

  //
  // A serial number that is this board's own and stays the same, so that a
  // PC tells two boards apart: the FNV-1a hash of the SoC's ID.
  //
  OtpReadId (Id);
  Hash = 0xCBF29CE484222325ULL;
  for (Index = 0; Index < sizeof (Id); Index++) {
    Hash = MultU64x64 (Hash ^ Id[Index], 0x100000001B3ULL);
  }

  AsciiSPrint (mSerial, sizeof (mSerial), "%016lX", Hash);

  Handle = NULL;
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Handle,
                  &gExtrasUsbDevicePortProtocolGuid,
                  &mPort,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mPlatform.BoardId = FixedPcdGet32 (PcdUsbDiskBoardId);
  switch (mPlatform.BoardId) {
    case 0x35760001:
      mPlatform.BoardName = "TaishanPi 3M";
      break;
    case 0x35760002:
      mPlatform.BoardName = "ArmSoM CM5-IO";
      break;
    case 0x35760003:
      mPlatform.BoardName = "Radxa ROCK 4D";
      break;
    default:
      return EFI_SUCCESS;                // no ID, nothing for an installer
  }

  if (FixedPcdGetBool (PcdNvStoragePreferSpiFlash)) {
    mPlatform.PlaceAccess = SpiPlaceAccess;
    mPlatform.RegionCount = 0;           // the flash is never shown as a disk
  }

  return gBS->InstallMultipleProtocolInterfaces (
                &Handle,
                &gExtrasUsbDiskPlatformProtocolGuid,
                &mPlatform,
                NULL
                );
}

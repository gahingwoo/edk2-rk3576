/** @file
 *
 *  Stands in for the board in QEMU, below the drivers under test:
 *
 *    - a CRTC (instead of Vop2Dxe) that hands the frame buffer to QEMU's
 *      ramfb as it is scanned out, so that a screenshot shows what the panel
 *      or the monitor would;
 *    - an HDMI connector (DwHdmiQpLib) and a DSI connector (DwMipiDsi2Lib)
 *      with the same answers to LcdGraphicsOutputDxe;
 *    - the DSI panel and its Goodix touch controller on I2C0, whose touches
 *      come from the test through the mailbox;
 *    - the eMMC controller: the "mmio" disk of a test, by its address only
 *      (ArmbianOnceIsOnController).
 *
 *    - the firmware's own disk, for a request of an installer: the NVMe one
 *      stands in for the eMMC (edk2-extras docs/USB-DISK-AUTO.md).
 *
 *  What is plugged in comes from fw_cfg, "opt/qemutest/display"
 *  (QEMU_BOARD_DISPLAY) and "opt/qemutest/edid".
 *
 *  Copyright (c) 2026, Jiaxing Hu <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <PiDxe.h>
#include <IndustryStandard/Virtio.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/DrmModes.h>
#include <Library/PcdLib.h>
#include <Library/QemuFwCfgLib.h>
#include <Library/RockchipDisplayLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/DevicePath.h>
#include <Protocol/DiskHandover.h>
#include <Protocol/I2cMaster.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/QemuTestMailbox.h>
#include <Protocol/RockchipConnectorProtocol.h>
#include <Protocol/RockchipCrtcProtocol.h>
#include <Protocol/RockchipDsiPanel.h>
#include <Protocol/UsbDiskAuto.h>
#include <Protocol/VirtioDevice.h>

VOID
EFIAPI
SetupDisplayVariables (
  VOID
  );

//
// scripts/tests/qemu-boot/test.py writes the same.
//
#define HDMI_GONE     0u   // seen at PreInit and gone at Detect: a cable being plugged in
#define HDMI_EDID     1u   // a monitor, with the EDID of the other file
#define HDMI_NO_EDID  2u   // a monitor that does not answer on DDC, or no monitor (assumed)

typedef struct {
  UINT32    Hdmi;             // HDMI_*
  UINT32    PanelAttached;
  UINT32    PanelWidth;
  UINT32    PanelHeight;
  UINT32    PanelRotation;
} QEMU_BOARD_DISPLAY;

//
// The TaishanPi 3M's panel, not plugged in, and a monitor without an EDID.
//
STATIC QEMU_BOARD_DISPLAY  mDisplay = { HDMI_NO_EDID, 0, 800, 1280, 270 };

STATIC QEMU_TEST_MAILBOX  *mMailbox;

STATIC
VOID
ReadFwCfg (
  IN  CONST CHAR8  *Name,
  OUT VOID         *Buffer,
  IN  UINTN        Size
  )
{
  FIRMWARE_CONFIG_ITEM  Item;
  UINTN                 FileSize;

  if (!EFI_ERROR (QemuFwCfgFindFile (Name, &Item, &FileSize)) && (FileSize == Size)) {
    QemuFwCfgSelectItem (Item);
    QemuFwCfgReadBytes (Size, Buffer);
  }
}

//
// The CRTC.
//

#pragma pack (1)
typedef struct {
  UINT64    Address;
  UINT32    FourCc;
  UINT32    Flags;
  UINT32    Width;
  UINT32    Height;
  UINT32    Stride;
} RAMFB_CONFIG;
#pragma pack ()

#define RAMFB_XRGB8888  0x34325258

STATIC
EFI_STATUS
EFIAPI
CrtcOk (
  IN ROCKCHIP_CRTC_PROTOCOL  *This,
  IN OUT DISPLAY_STATE       *DisplayState
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
CrtcSetPlane (
  IN ROCKCHIP_CRTC_PROTOCOL  *This,
  IN OUT DISPLAY_STATE       *DisplayState
  )
{
  EFI_STATUS            Status;
  FIRMWARE_CONFIG_ITEM  Item;
  UINTN                 Size;
  RAMFB_CONFIG          Config;
  CRTC_STATE            *Crtc;

  Crtc           = &DisplayState->CrtcState;
  Config.Address = SwapBytes64 (Crtc->DMAAddress);
  Config.FourCc  = SwapBytes32 (RAMFB_XRGB8888);
  Config.Flags   = 0;
  Config.Width   = SwapBytes32 (Crtc->SrcW);
  Config.Height  = SwapBytes32 (Crtc->SrcH);
  Config.Stride  = SwapBytes32 (Crtc->XVirtual * sizeof (UINT32));

  Status = QemuFwCfgFindFile ("etc/ramfb", &Item, &Size);
  if (!EFI_ERROR (Status) && (Size == sizeof (Config))) {
    QemuFwCfgSelectItem (Item);
    QemuFwCfgWriteBytes (sizeof (Config), &Config);
  }

  DEBUG ((
    DEBUG_INFO,
    "QEMUTEST: scan out %ux%u on %a: %r\n",
    Crtc->SrcW,
    Crtc->SrcH,
    GetVopOutputIfName (DisplayState->ConnectorState.OutputInterface),
    Status
    ));
  return Status;
}

STATIC ROCKCHIP_CRTC_PROTOCOL  mCrtc = {
  NULL,
  CrtcOk,
  CrtcOk,
  NULL,
  CrtcSetPlane,
  NULL,
  CrtcOk
};

//
// The connectors.
//

STATIC
EFI_STATUS
EFIAPI
ConnectorOk (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
HdmiPreinit (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  DisplayState->ConnectorState.Type            = DRM_MODE_CONNECTOR_HDMIA;
  DisplayState->ConnectorState.OutputInterface = VOP_OUTPUT_IF_HDMI0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
HdmiDetect (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  return (mDisplay.Hdmi == HDMI_GONE) ? EFI_NOT_FOUND : EFI_SUCCESS;
}

/**
  As DwHdmiQpConnectorGetEdid: a good EDID, or success with 1920x1080.
**/
STATIC
EFI_STATUS
EFIAPI
HdmiGetEdid (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  STATIC CONST DISPLAY_MODE  Fallback = {
    16, 148500, 1920, 88, 44, 148, 1, 1080, 4, 5, 36, 1, 0, 0
  };
  CONNECTOR_STATE            *State;

  State = &DisplayState->ConnectorState;
  if (mDisplay.Hdmi == HDMI_EDID) {
    ReadFwCfg ("opt/qemutest/edid", State->Edid, EDID_BLOCK_SIZE);
    if (!EFI_ERROR (CheckEdidBlock (State->Edid, 0))) {
      return EFI_SUCCESS;
    }
  }

  State->SinkInfo.IsHdmi        = TRUE;
  State->SinkInfo.PreferredMode = Fallback;
  return EFI_SUCCESS;
}

STATIC ROCKCHIP_CONNECTOR_PROTOCOL  mHdmi = {
  NULL,
  HdmiPreinit,
  ConnectorOk,
  NULL,
  HdmiDetect,
  NULL,
  HdmiGetEdid,
  NULL,
  ConnectorOk
};

STATIC
EFI_STATUS
EFIAPI
PanelPrepare (
  IN ROCKCHIP_DSI_PANEL_PROTOCOL  *This
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
PanelDetect (
  IN ROCKCHIP_DSI_PANEL_PROTOCOL  *This
  )
{
  return (mDisplay.PanelAttached != 0) ? EFI_SUCCESS : EFI_NOT_FOUND;
}

STATIC ROCKCHIP_DSI_PANEL_PROTOCOL  mPanel;

STATIC
EFI_STATUS
EFIAPI
DsiPreinit (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  DisplayState->ConnectorState.Type            = DRM_MODE_CONNECTOR_DSI;
  DisplayState->ConnectorState.OutputInterface = VOP_OUTPUT_IF_MIPI0;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
DsiDetect (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  return mPanel.Detect (&mPanel);
}

STATIC
EFI_STATUS
EFIAPI
DsiGetTiming (
  IN ROCKCHIP_CONNECTOR_PROTOCOL  *This,
  IN OUT DISPLAY_STATE            *DisplayState
  )
{
  CopyMem (&DisplayState->ConnectorState.SinkInfo.PreferredMode, &mPanel.NativeMode, sizeof (mPanel.NativeMode));
  return EFI_SUCCESS;
}

STATIC ROCKCHIP_CONNECTOR_PROTOCOL  mDsi = {
  NULL,
  DsiPreinit,
  ConnectorOk,
  NULL,
  DsiDetect,
  DsiGetTiming,
  NULL,
  NULL,
  ConnectorOk
};

//
// The touch controller, as TouchKeysDxe talks to it.
//

#define TOUCH_ADDRESS  0x5d
#define GT_REG_ID      0x8140
#define GT_REG_STATUS  0x814E
#define GT_REG_POINT0  0x814F

STATIC BOOLEAN  mTouched;

STATIC
EFI_STATUS
EFIAPI
I2cSetBusFrequency (
  IN CONST EFI_I2C_MASTER_PROTOCOL  *This,
  IN OUT UINTN                      *BusClockHertz
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
I2cReset (
  IN CONST EFI_I2C_MASTER_PROTOCOL  *This
  )
{
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
I2cStartRequest (
  IN CONST EFI_I2C_MASTER_PROTOCOL  *This,
  IN UINTN                          SlaveAddress,
  IN EFI_I2C_REQUEST_PACKET         *RequestPacket,
  IN EFI_EVENT                      Event      OPTIONAL,
  OUT EFI_STATUS                    *I2cStatus OPTIONAL
  )
{
  EFI_I2C_OPERATION  *Operation;
  UINT8              Answer[5];
  UINT16             Register;

  Operation = RequestPacket->Operation;
  if ((SlaveAddress != TOUCH_ADDRESS) || (mDisplay.PanelAttached == 0)) {
    return EFI_TIMEOUT;
  }

  if (RequestPacket->OperationCount != 2) {
    return EFI_SUCCESS;                  // a write: the report was taken
  }

  ZeroMem (Answer, sizeof (Answer));
  Register = (UINT16)((Operation[0].Buffer[0] << 8) | Operation[0].Buffer[1]);
  switch (Register) {
    case GT_REG_ID:
      CopyMem (Answer, "9271", 4);
      break;
    case GT_REG_STATUS:
      if ((mMailbox->Fingers != 0) || mTouched) {
        Answer[0] = (UINT8)(0x80 | mMailbox->Fingers);
        mTouched  = (BOOLEAN)(mMailbox->Fingers != 0);
        mMailbox->Reports++;
      }

      break;
    case GT_REG_POINT0:
      WriteUnaligned16 ((UINT16 *)&Answer[1], (UINT16)mMailbox->X);
      WriteUnaligned16 ((UINT16 *)&Answer[3], (UINT16)mMailbox->Y);
      break;
    default:
      break;
  }

  CopyMem (Operation[1].Buffer, Answer, MIN (Operation[1].LengthInBytes, sizeof (Answer)));
  return EFI_SUCCESS;
}

STATIC EFI_I2C_MASTER_PROTOCOL  mI2c = {
  I2cSetBusFrequency,
  I2cReset,
  I2cStartRequest,
  NULL
};

#pragma pack (1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  UINT64                      Bus;       // I2cDxe's paths have the bus number here
  EFI_DEVICE_PATH_PROTOCOL    End;
} I2C_BUS_PATH;
#pragma pack ()

STATIC I2C_BUS_PATH  mI2cPath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH) + sizeof (UINT64), 0 } },
    { 0x3f2b6d1c, 0x7a5e, 0x4c0d, { 0x9e, 0x11, 0x5c, 0x0b, 0x6a, 0x7d, 0x2e, 0x94 } }
  },
  0,
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

//
// USB disk mode asked for by an installer.
//

STATIC CONST EXTRAS_USB_DISK_REGION  mRegions[] = {
  { 34 * 512, 64 * 512 }
};

STATIC EXTRAS_USB_DISK_PLATFORM_PROTOCOL  mUsbDisk = {
  EXTRAS_USB_DISK_PLATFORM_REVISION,
  0x35760001,
  "QEMU test",
  ARRAY_SIZE (mRegions),
  mRegions,
  NULL,
  NULL                                   // on a disk, as on the eMMC boards
};

/**
  As RkFvbDxe on a board: which disk the firmware came from.
**/
STATIC
EFI_STATUS
EFIAPI
BoardHandoverQuery (
  IN  EXTRAS_DISK_HANDOVER_PROTOCOL  *This,
  IN  EFI_HANDLE                     Disk,
  OUT UINT32                         *Flags
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;

  *Flags = 0;
  for (Path = DevicePathFromHandle (Disk); (Path != NULL) && !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if ((DevicePathType (Path) == MESSAGING_DEVICE_PATH) && (DevicePathSubType (Path) == MSG_NVME_NAMESPACE_DP)) {
      *Flags = EXTRAS_DISK_RUNNING_FIRMWARE | EXTRAS_DISK_SETTINGS;
    }
  }

  return EFI_SUCCESS;
}

//
// The eMMC controller.
//

STATIC EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR  mEmmcResource[2] = {
  {
    .Desc         = ACPI_ADDRESS_SPACE_DESCRIPTOR,
    .Len          = sizeof (EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR) - 3,
    .ResType      = ACPI_ADDRESS_SPACE_TYPE_MEM,
    .AddrRangeMin = FixedPcdGet32 (PcdDwcSdhciBaseAddress)
  },
  {
    .Desc = ACPI_END_TAG_DESCRIPTOR
  }
};

//
// Of no type a driver knows: only the address is looked at.
//
STATIC EFI_GUID  mEmmcType = {
  0x0b6b2d0f, 0x5a57, 0x4f1e, { 0x8d, 0x0a, 0x1f, 0x6e, 0x3b, 0x92, 0x7c, 0x55 }
};

STATIC NON_DISCOVERABLE_DEVICE  mEmmc = {
  .Type      = &mEmmcType,
  .Resources = mEmmcResource
};

/**
  A virtio disk on the platform bus is on the eMMC controller.
**/
STATIC
VOID
EFIAPI
OnVirtioDevice (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  VOID                      *Registration = *(VOID **)Context;
  UINTN                     Size;
  EFI_HANDLE                Handle;
  VIRTIO_DEVICE_PROTOCOL    *Virtio;
  EFI_DEVICE_PATH_PROTOCOL  *DevicePath;
  VOID                      *Known;

  while (TRUE) {
    Size = sizeof (Handle);
    if (EFI_ERROR (gBS->LocateHandle (ByRegisterNotify, NULL, Registration, &Size, &Handle))) {
      return;
    }

    if (  EFI_ERROR (gBS->HandleProtocol (Handle, &gVirtioDeviceProtocolGuid, (VOID **)&Virtio))
       || (Virtio->SubSystemDeviceId != VIRTIO_SUBSYSTEM_BLOCK_DEVICE)
       || EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiDevicePathProtocolGuid, (VOID **)&DevicePath))
       || (DevicePath->Type != HARDWARE_DEVICE_PATH)
       || (DevicePath->SubType != HW_VENDOR_DP)
       || !EFI_ERROR (gBS->HandleProtocol (Handle, &gEdkiiNonDiscoverableDeviceProtocolGuid, &Known)))
    {
      continue;
    }

    gBS->InstallProtocolInterface (&Handle, &gEdkiiNonDiscoverableDeviceProtocolGuid, EFI_NATIVE_INTERFACE, &mEmmc);
    DEBUG ((DEBUG_INFO, "QEMUTEST: a disk on the eMMC controller\n"));
  }
}

EFI_STATUS
EFIAPI
QemuBoardEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                     Status;
  EFI_HANDLE                     Hdmi;
  EFI_HANDLE                     Dsi;
  EFI_HANDLE                     I2c;
  EFI_HANDLE                     UsbDisk;
  DISPLAY_MODE                   *Mode;
  EXTRAS_DISK_HANDOVER_PROTOCOL  *Handover;

  STATIC VOID   *VirtioRegistration;

  Status = gBS->LocateProtocol (&gQemuTestMailboxProtocolGuid, NULL, (VOID **)&mMailbox);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  EfiCreateProtocolNotifyEvent (
    &gVirtioDeviceProtocolGuid,
    TPL_CALLBACK,
    OnVirtioDevice,
    &VirtioRegistration,
    &VirtioRegistration
    );

  ReadFwCfg ("opt/qemutest/display", &mDisplay, sizeof (mDisplay));
  DEBUG ((
    DEBUG_INFO,
    "QEMUTEST: HDMI %u, panel %ux%u rotation %u %a\n",
    mDisplay.Hdmi,
    mDisplay.PanelWidth,
    mDisplay.PanelHeight,
    mDisplay.PanelRotation,
    (mDisplay.PanelAttached != 0) ? "attached" : "not attached"
    ));

  mPanel.DsiLanes  = 4;
  mPanel.Prepare   = PanelPrepare;
  mPanel.Detect    = PanelDetect;
  mPanel.Rotation  = (UINT16)mDisplay.PanelRotation;
  Mode             = &mPanel.NativeMode;
  Mode->OscFreq    = 70000;
  Mode->HActive    = mDisplay.PanelWidth;
  Mode->HFrontPorch = 40;
  Mode->HSync      = 20;
  Mode->HBackPorch = 40;
  Mode->VActive    = mDisplay.PanelHeight;
  Mode->VFrontPorch = 20;
  Mode->VSync      = 4;
  Mode->VBackPorch = 20;

  SetupDisplayVariables ();
  DEBUG ((
    DEBUG_INFO,
    "QEMUTEST: force output %u, duplicate %u, rotation %u\n",
    PcdGetBool (PcdDisplayForceOutput),
    PcdGetBool (PcdDisplayDuplicateOutput),
    PcdGet16 (PcdDisplayRotation)
    ));

  Hdmi = NULL;
  Dsi  = NULL;
  I2c  = NULL;

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Dsi,
                  &gRockchipConnectorProtocolGuid,
                  &mDsi,
                  &gRockchipDsiPanelProtocolGuid,
                  &mPanel,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Hdmi,
                  &gRockchipConnectorProtocolGuid,
                  &mHdmi,
                  &gRockchipCrtcProtocolGuid,
                  &mCrtc,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);
  Status = gBS->InstallMultipleProtocolInterfaces (
                  &I2c,
                  &gEfiI2cMasterProtocolGuid,
                  &mI2c,
                  &gEfiDevicePathProtocolGuid,
                  &mI2cPath,
                  &gRockchipPlatformConfigAppliedProtocolGuid,
                  NULL,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);

  //
  // QemuTestDxe has the port and knows no disk of the firmware.
  //
  if (!EFI_ERROR (gBS->LocateProtocol (&gExtrasDiskHandoverProtocolGuid, NULL, (VOID **)&Handover))) {
    Handover->Query = BoardHandoverQuery;
    UsbDisk         = NULL;
    Status          = gBS->InstallProtocolInterface (
                             &UsbDisk,
                             &gExtrasUsbDiskPlatformProtocolGuid,
                             EFI_NATIVE_INTERFACE,
                             &mUsbDisk
                             );
    ASSERT_EFI_ERROR (Status);
  }

  return EFI_SUCCESS;
}

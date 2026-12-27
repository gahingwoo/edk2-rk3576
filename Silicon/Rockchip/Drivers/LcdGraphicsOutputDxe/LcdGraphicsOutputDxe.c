/** @file
  This file implements the Graphics Output protocol for Arm platforms

  Copyright (c) 2011 - 2020, Arm Limited. All rights reserved.<BR>
  Copyright (c) 2022 Rockchip Electronics Co. Ltd.
  Copyright (c) 2023-2025, Mario Bălănică <mariobalanica02@gmail.com>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

#include <PiDxe.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/DrmModes.h>
#include <Library/MediaBusFormat.h>

#include <Guid/GlobalVariable.h>

#include <Protocol/FirmwareVolume2.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/RockchipDsiPanel.h>

#include "LcdGraphicsOutputDxe.h"
#include "BgrtNative.h"
#include "DisplayPolicy.h"
#include "EdidLimits.h"

STATIC EFI_CPU_ARCH_PROTOCOL  *mCpu;

//
// Rotation of the firmware's own drawing.
//
// The setting (PcdDisplayRotation, "Screen Rotation" in setup):
//   0    default: a DSI panel's own mounting rotation, nothing on HDMI
//   1    none
//   90, 270
//
// A rotated GOP swaps the two dimensions it reports and only offers Blt,
// because the framebuffer is still the panel's native scan.  That is fine
// for the firmware's menus and useless to an OS: Windows and Linux's efifb
// write the framebuffer themselves.  So the rotation is taken off around
// every application that does not come from the firmware volume, and put
// back if it returns.  The firmware's own applications (the menus, the
// Shell, the touch test) draw through Blt and stay rotated.
//
STATIC LCD_INSTANCE  *mLcdInstance;
STATIC BOOLEAN       mPrimaryIsDsi;
STATIC BOOLEAN       mRotationEnded;
STATIC BOOLEAN       mRotationKnown;
STATIC UINT16        mRotation;
STATIC EFI_IMAGE_START  mOriginalStartImage;
STATIC BOOLEAN          mLogoDue;     // ReadyToBoot has come, its image has not started

STATIC
VOID
LcdGraphicsSetModeInfo (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL          *This,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info,
  IN  CONST DISPLAY_MODE                    *DisplayMode,
  IN  BOOLEAN                               Update
  );

UINT16
LcdGraphicsEffectiveRotation (
  VOID
  )
{
  UINT16                       Rotation;
  ROCKCHIP_DSI_PANEL_PROTOCOL  *Panel;

  if (mRotationEnded) {
    return 0;
  }

  //
  // Work it out once.  The setting is a variable-backed PCD and the panel
  // is found with LocateProtocol; the rotated Blt asks for every call, and
  // the first version asked for every pixel, which drew the menus a line at
  // a time.  Neither input changes without a reset.  GetSupportedDisplayModes
  // takes the rotation back when the turned picture would be too small.
  //
  if (mRotationKnown) {
    return mRotation;
  }

  mRotation = 0;
  Rotation = PcdGet16 (PcdDisplayRotation);
  if ((Rotation == 90) || (Rotation == 270)) {
    mRotation = Rotation;
  } else if ((Rotation == 0) && mPrimaryIsDsi &&
             !EFI_ERROR (gBS->LocateProtocol (&gRockchipDsiPanelProtocolGuid, NULL, (VOID **)&Panel)) &&
             ((Panel->Rotation == 90) || (Panel->Rotation == 270)))
  {
    mRotation = Panel->Rotation;
  }

  mRotationKnown = TRUE;
  return mRotation;
}

STATIC
UINT32
ConnectorKind (
  IN CONST DISPLAY_STATE  *DisplayState
  )
{
  UINT32  Interface;

  Interface = DisplayState->ConnectorState.OutputInterface;
  if ((Interface & (VOP_OUTPUT_IF_MIPI0 | VOP_OUTPUT_IF_MIPI1)) != 0) {
    return DSP_DSI;
  }

  return ((Interface & (VOP_OUTPUT_IF_HDMI0 | VOP_OUTPUT_IF_HDMI1)) != 0) ? DSP_HDMI : DSP_OTHER;
}

STATIC LCD_INSTANCE  mLcdTemplate = {
  LCD_INSTANCE_SIGNATURE,
  NULL,                                        // Handle
  {               // ModeInfo
    0,            // Version
    0,            // HorizontalResolution
    0,            // VerticalResolution
    PixelBltOnly, // PixelFormat
    { 0 },        // PixelInformation
    0,            // PixelsPerScanLine
  },
  {
    0,    // MaxMode;
    0,    // Mode;
    NULL, // Info;
    0,    // SizeOfInfo;
    0,    // FrameBufferBase;
    0     // FrameBufferSize;
  },
  {                       // Gop
    LcdGraphicsQueryMode, // QueryMode
    LcdGraphicsSetMode,   // SetMode
    LcdGraphicsBlt,       // Blt
    NULL                  // *Mode
  },
  { // DevicePath
    {
      {
        HARDWARE_DEVICE_PATH,                  HW_VENDOR_DP,
        {
          (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
          (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
        },
      },
      // Hardware Device Path for Lcd
      EFI_CALLER_ID_GUID // Use the driver's GUID
    },

    {
      END_DEVICE_PATH_TYPE,
      END_ENTIRE_DEVICE_PATH_SUBTYPE,
      {
        sizeof (EFI_DEVICE_PATH_PROTOCOL),
        0
      }
    }
  },
  { 0 },                                       // DisplayStates
  0,                                           // DisplayStatesCount
  NULL,                                        // DisplayModes
};

STATIC
EFI_STATUS
PrepareDisplays (
  IN LCD_INSTANCE  *Instance
  )
{
  EFI_STATUS                                 Status;
  ROCKCHIP_CRTC_PROTOCOL                     *Crtc;
  UINTN                                      ConnectorCount;
  EFI_HANDLE                                 *ConnectorHandles = NULL;
  DISPLAY_CONNECTORS_PRIORITY_VARSTORE_DATA  *ConnectorsPriority;
  ROCKCHIP_CONNECTOR_PROTOCOL                *Connector;
  UINTN                                      ConnectorIndex;
  UINTN                                      Index;
  DISPLAY_STATE                              *DisplayState;
  CONNECTOR_STATE                            *ConnectorState;
  CRTC_STATE                                 *CrtcState;

  Status = gBS->LocateProtocol (
                  &gRockchipCrtcProtocolGuid,
                  NULL,
                  (VOID **)&Crtc
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Failed to locate gRockchipCrtcProtocolGuid. Status=%r\n",
      __func__,
      Status
      ));
    return Status;
  }

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gRockchipConnectorProtocolGuid,
                  NULL,
                  &ConnectorCount,
                  &ConnectorHandles
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Failed to locate gRockchipConnectorProtocolGuid. Status=%r\n",
      __func__,
      Status
      ));
    return Status;
  }

  ConnectorsPriority = PcdGetPtr (PcdDisplayConnectorsPriority);
  if (ConnectorsPriority == NULL) {
    ASSERT (FALSE);
    Status = EFI_INVALID_PARAMETER;
    goto Exit;
  }

  Instance->DisplayStatesCount = PcdGetSize (PcdDisplayConnectors) / sizeof (UINT32);
  ASSERT (Instance->DisplayStatesCount <= VOP_OUTPUT_IF_NUMS);

  for (ConnectorIndex = 0; ConnectorIndex < ConnectorCount; ConnectorIndex++) {
    Status = gBS->HandleProtocol (
                    ConnectorHandles[ConnectorIndex],
                    &gRockchipConnectorProtocolGuid,
                    (VOID **)&Connector
                    );
    if (EFI_ERROR (Status)) {
      ASSERT_EFI_ERROR (Status);
      continue;
    }

    DisplayState = AllocateZeroPool (sizeof (DISPLAY_STATE));
    if (DisplayState == NULL) {
      ASSERT (FALSE);
      Status = EFI_OUT_OF_RESOURCES;
      goto Exit;
    }

    ConnectorState = &DisplayState->ConnectorState;
    CrtcState      = &DisplayState->CrtcState;

    ConnectorState->Connector = (VOID *)Connector;
    CrtcState->Crtc           = (VOID *)Crtc;

    if (Connector->Preinit != NULL) {
      Status = Connector->Preinit (Connector, DisplayState);
      if (EFI_ERROR (Status)) {
        ASSERT_EFI_ERROR (Status);
        goto DiscardState;
      }
    }

    if (Connector->Init != NULL) {
      Status = Connector->Init (Connector, DisplayState);
      if (EFI_ERROR (Status)) {
        ASSERT_EFI_ERROR (Status);
        goto DiscardState;
      }
    } else if (Connector->Preinit == NULL) {
      ASSERT (FALSE);
      goto DiscardState;
    }

    for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
      if (ConnectorsPriority->Order[Index] == ConnectorState->OutputInterface) {
        Instance->DisplayStates[Index] = DisplayState;
        break;
      }
    }

    if (Index == Instance->DisplayStatesCount) {
      ASSERT (FALSE);
      goto DiscardState;
    }

    continue;

DiscardState:
    FreePool (DisplayState);
  }

  Status = EFI_SUCCESS;

Exit:
  if (EFI_ERROR (Status)) {
    for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
      if (Instance->DisplayStates[Index] != NULL) {
        FreePool (Instance->DisplayStates[Index]);
        Instance->DisplayStates[Index] = NULL;
      }
    }
  }

  if (ConnectorHandles != NULL) {
    FreePool (ConnectorHandles);
  }

  return Status;
}

STATIC
EFI_STATUS
DetectDisplays (
  IN  LCD_INSTANCE   *Instance,
  IN  BOOLEAN        ForceDetect,
  IN  BOOLEAN        DetectAll,
  OUT DISPLAY_STATE  **PrimaryDisplayState
  )
{
  EFI_STATUS                   Status;
  UINTN                        Index;
  UINTN                        NewCount;
  DISPLAY_STATE                *DisplayState;
  CONNECTOR_STATE              *ConnectorState;
  ROCKCHIP_CONNECTOR_PROTOCOL  *Connector;

  for (Index = 0, NewCount = 0; Index < Instance->DisplayStatesCount; Index++) {
    DisplayState = Instance->DisplayStates[Index];
    if (DisplayState == NULL) {
      continue;
    }

    ConnectorState = &DisplayState->ConnectorState;
    Connector      = (ROCKCHIP_CONNECTOR_PROTOCOL *)ConnectorState->Connector;

    if (Connector->Detect != NULL) {
      Status = Connector->Detect (Connector, DisplayState);
    } else {
      Status = EFI_SUCCESS; // Assume always connected.
    }

    DEBUG ((
      DEBUG_INFO,
      "%a: %a status: %r\n",
      __func__,
      GetVopOutputIfName (ConnectorState->OutputInterface),
      Status
      ));

    if (!EFI_ERROR (Status)) {
      if (*PrimaryDisplayState == NULL) {
        *PrimaryDisplayState = DisplayState;
      }
    } else if (!DspKeep (ConnectorKind (DisplayState), 0, ForceDetect)) {
      FreePool (DisplayState);
      Instance->DisplayStates[Index] = NULL;
      continue;
    }

    Instance->DisplayStates[NewCount++] = DisplayState;

    if ((*PrimaryDisplayState != NULL) && !DetectAll) {
      break;
    }
  }

  Instance->DisplayStatesCount = NewCount;

  if (Instance->DisplayStatesCount == 0) {
    DEBUG ((DEBUG_ERROR, "%a: No displays found!\n", __func__));
    return EFI_NOT_FOUND;
  }

  if (*PrimaryDisplayState != NULL) {
    DEBUG ((
      DEBUG_INFO,
      "%a: Primary: %a\n",
      __func__,
      GetVopOutputIfName ((*PrimaryDisplayState)->ConnectorState.OutputInterface)
      ));
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
IdentifyDisplay (
  IN DISPLAY_STATE  *DisplayState
  )
{
  EFI_STATUS                   Status;
  CONNECTOR_STATE              *ConnectorState;
  ROCKCHIP_CONNECTOR_PROTOCOL  *Connector;

  ConnectorState = &DisplayState->ConnectorState;
  Connector      = (ROCKCHIP_CONNECTOR_PROTOCOL *)ConnectorState->Connector;

  Status = EFI_UNSUPPORTED;

  //
  // Get predefined native mode.
  //
  if (Connector->GetTiming != NULL) {
    Status = Connector->GetTiming (Connector, DisplayState);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Failed to get predefined native mode. Status=%r\n",
        __func__,
        Status
        ));
      return Status;
    }
  }

  //
  // Get sink info from EDID.
  //
  if (Connector->GetEdid != NULL) {
    Status = Connector->GetEdid (Connector, DisplayState);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Failed to get EDID. Status=%r\n",
        __func__,
        Status
        ));
      if (Status == EFI_CRC_ERROR) {
        DEBUG ((DEBUG_INFO, "%a: ", __func__));
        DebugPrintEdid (ConnectorState->Edid);
      }

      return Status;
    }

    DEBUG ((DEBUG_INFO, "%a: ", __func__));
    DebugPrintEdid (ConnectorState->Edid);

    Status = EdidGetDisplaySinkInfo (ConnectorState);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Failed to get sink info from EDID. Status=%r\n",
        __func__,
        Status
        ));
    }
  }

  DEBUG ((DEBUG_INFO, "%a: Sink Info:\n", __func__));
  DebugPrintDisplaySinkInfo (&ConnectorState->SinkInfo, 2);

  return Status;
}

STATIC
EFI_STATUS
SetupDisplay (
  IN DISPLAY_STATE  *DisplayState
  )
{
  EFI_STATUS              Status;
  CRTC_STATE              *CrtcState;
  ROCKCHIP_CRTC_PROTOCOL  *Crtc;
  CONNECTOR_STATE         *ConnectorState;

  CrtcState      = &DisplayState->CrtcState;
  Crtc           = (ROCKCHIP_CRTC_PROTOCOL *)CrtcState->Crtc;
  ConnectorState = &DisplayState->ConnectorState;

  //
  // RK3576: use VP0 (CRTC port 0) and plane config 0 (Cluster0 + Esmart0).
  //   VP0 connects to HDMI0 via the IF_CTRL mux and its DCLK is already
  //   sourced from the HDMI PHY PLL by U-Boot/SPL.
  //   Using VP2 (config 1) is wrong for RK3576: config slot [1][2] maps
  //   Cluster2/3 which do not exist on RK3576 (only 2 clusters present).
  // RK3588: keep the existing VP2 / config 1 assignment.
  //
  CrtcState->CrtcID             = 0;
  DisplayState->VpsConfigModeID = 0;

  //
  // Use RGB888_1X24 by default as it's the most compatible.
  // The connector could override this, but it may break other
  // sinks if the output is shared between multiple connectors.
  //
  ConnectorState->BusFormat = MEDIA_BUS_FMT_RGB888_1X24;

  Crtc->Vps[CrtcState->CrtcID].Enable     = TRUE;
  Crtc->Vps[CrtcState->CrtcID].OutputType = ConnectorState->Type;

  if (Crtc->Preinit != NULL) {
    Status = Crtc->Preinit (Crtc, DisplayState);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  DisplayState->IsEnable = TRUE;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
SetupAllDisplays (
  IN LCD_INSTANCE   *Instance,
  IN DISPLAY_STATE  *PrimaryDisplayState
  )
{
  EFI_STATUS     Status;
  UINTN          Index;
  DISPLAY_STATE  *DisplayState;
  BOOLEAN        ChosenIsDp;

  //
  // DisplayPort (USB-C DP alt mode) is never a duplicate, and never
  // duplicated: VP0 takes its pixel clock from the CRU for DP and from the
  // HDMI PHY for HDMI (Vop2IfConfig), so the two cannot share the port.
  //
  ChosenIsDp = FALSE;
  for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
    DisplayState = Instance->DisplayStates[Index];
    if ((DisplayState != NULL) && DisplayState->IsEnable) {
      ChosenIsDp = (DisplayState->ConnectorState.OutputInterface & VOP_OUTPUT_IF_DP0) != 0;
      break;
    }
  }

  for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
    DisplayState = Instance->DisplayStates[Index];
    if ((DisplayState == NULL) || DisplayState->IsEnable) {
      continue;
    }

    if (ChosenIsDp ||
        ((DisplayState->ConnectorState.OutputInterface & VOP_OUTPUT_IF_DP0) != 0))
    {
      DEBUG ((
        DEBUG_INFO,
        "%a: %a not duplicated (DP0 has VP0 to itself)\n",
        __func__,
        GetVopOutputIfName (DisplayState->ConnectorState.OutputInterface)
        ));
      continue;
    }

    if (PrimaryDisplayState != NULL) {
      //
      // Clone primary display sink info.
      // This is a best effort to support multiple outputs on
      // a single CRTC port. All sinks are assumed to have more
      // or less the same capabilities.
      //
      CopyMem (
        &DisplayState->ConnectorState.SinkInfo,
        &PrimaryDisplayState->ConnectorState.SinkInfo,
        sizeof (DisplayState->ConnectorState.SinkInfo)
        );
    }

    Status = SetupDisplay (DisplayState);
    if (EFI_ERROR (Status)) {
      continue;
    }
  }

  return EFI_SUCCESS;
}

STATIC
UINT32
ValidEdidSize (
  IN CONST UINT8  *Edid
  );

/**
  The porches and sync widths of a custom mode: the range the setup menu
  offers.  A stored mode can be older than the menu, or written by a tool.
**/
STATIC
BOOLEAN
IsCustomBlankingSupported (
  IN CONST DISPLAY_MODE  *Mode
  )
{
  UINTN   Index;
  UINT32  Horizontal[] = { Mode->HFrontPorch, Mode->HSync, Mode->HBackPorch };
  UINT32  Vertical[]   = { Mode->VFrontPorch, Mode->VSync, Mode->VBackPorch };

  for (Index = 0; Index < ARRAY_SIZE (Horizontal); Index++) {
    if ((Horizontal[Index] < VOP_HORIZONTAL_BLANK_MIN) ||
        (Horizontal[Index] > VOP_HORIZONTAL_BLANK_MAX) ||
        (Vertical[Index] < VOP_VERTICAL_BLANK_MIN) ||
        (Vertical[Index] > VOP_VERTICAL_BLANK_MAX))
    {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC
int
VicLimits (
  unsigned int  Vic,
  EDID_LIMITS   *Limits
  )
{
  CONST DISPLAY_MODE  *Mode;

  //
  // The list calls a mode without a code 0.
  //
  Mode = (Vic != 0) ? GetPredefinedDisplayModeByVic ((UINT8)Vic) : NULL;
  if (Mode == NULL) {
    return 0;
  }

  Limits->Width  = Mode->HActive;
  Limits->Height = Mode->VActive;
  Limits->Clock  = Mode->OscFreq;
  return 1;
}

/**
  Whether the mode chosen in setup can show on this HDMI monitor.  Without a
  readable EDID only the link's own limits count: the choice may be there
  because the monitor's EDID is broken.
**/
STATIC
BOOLEAN
CanShowChosenMode (
  IN CONNECTOR_STATE     *ConnectorState,
  IN CONST DISPLAY_MODE  *Mode
  )
{
  EDID_LIMITS         Limits;
  UINT32              Size;
  CONST DISPLAY_MODE  *Preferred;

  if (!IsDisplayModeSupported (ConnectorState, Mode)) {
    return FALSE;
  }

  Size = ValidEdidSize (ConnectorState->Edid);
  if (Size == 0) {
    return TRUE;
  }

  EdlRead (&Limits, ConnectorState->Edid, Size, VicLimits);
  Preferred = &ConnectorState->SinkInfo.PreferredMode;
  EdlAdd (&Limits, Preferred->HActive, Preferred->VActive, Preferred->OscFreq);
  DEBUG ((
    DEBUG_INFO,
    "%a: %ux%u %u kHz, the monitor takes up to %ux%u %u kHz\n",
    __func__,
    Mode->HActive,
    Mode->VActive,
    Mode->OscFreq,
    Limits.Width,
    Limits.Height,
    Limits.Clock
    ));

  return EdlFits (&Limits, Mode->HActive, Mode->VActive, Mode->OscFreq) ? TRUE : FALSE;
}

STATIC
EFI_STATUS
GetSupportedDisplayModes (
  IN LCD_INSTANCE   *Instance,
  IN DISPLAY_STATE  *DisplayState
  )
{
  UINT32                             Kind;
  UINT32                             Rotation;
  UINT32                             Source;
  CONST DISPLAY_MODE                 *Mode;
  DISPLAY_MODE_PRESET_VARSTORE_DATA  *ModePreset;
  DISPLAY_SINK_INFO                  *SinkInfo;

  //
  // Only expose a single mode to GOP.
  //
  Instance->Gop.Mode->MaxMode = 1;

  Instance->Gop.Mode->Mode = MAX_UINT32;

  Instance->DisplayModes = AllocateZeroPool (
                             sizeof (DISPLAY_MODE) *
                             Instance->Gop.Mode->MaxMode
                             );
  if (Instance->DisplayModes == NULL) {
    ASSERT (FALSE);
    return EFI_OUT_OF_RESOURCES;
  }

  Mode     = NULL;
  Kind     = ConnectorKind (DisplayState);
  SinkInfo = &DisplayState->ConnectorState.SinkInfo;

  ModePreset = PcdGetPtr (PcdDisplayModePreset);
  ASSERT (ModePreset != NULL);

  if (ModePreset != NULL) {
    //
    // A DSI panel only has its own mode; the setting is for monitors.
    //
    if ((ModePreset->Preset == DISPLAY_MODE_NATIVE) || (Kind == DSP_DSI)) {
      DEBUG ((DEBUG_INFO, "%a: Native\n", __func__));
      if (SinkInfo->PreferredMode.OscFreq != 0) {
        Mode = &SinkInfo->PreferredMode;
      }
    } else if (ModePreset->Preset == DISPLAY_MODE_CUSTOM) {
      DEBUG ((DEBUG_INFO, "%a: Custom:\n", __func__));
      Mode = PcdGetPtr (PcdDisplayModeCustom);
      ASSERT (Mode != NULL);
      if (Mode != NULL) {
        DebugPrintDisplayMode (Mode, 2, TRUE, TRUE);

        if ((Mode->OscFreq < VOP_PIXEL_CLOCK_MIN) ||
            (Mode->OscFreq > VOP_PIXEL_CLOCK_MAX) ||
            (Mode->HActive < VOP_HORIZONTAL_RES_MIN) ||
            (Mode->HActive > VOP_HORIZONTAL_RES_MAX) ||
            (Mode->VActive < VOP_VERTICAL_RES_MIN) ||
            (Mode->VActive > VOP_VERTICAL_RES_MAX) ||
            !IsCustomBlankingSupported (Mode))
        {
          Mode = NULL;
          DEBUG ((DEBUG_ERROR, "%a: Custom mode unsupported!\n", __func__));
        }
      }
    } else if (ModePreset->Preset < GetPredefinedDisplayModesCount ()) {
      DEBUG ((DEBUG_INFO, "%a: Preset %u\n", __func__, ModePreset->Preset));
      Mode = GetPredefinedDisplayMode (ModePreset->Preset);
    } else {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Invalid preferred mode: %u\n",
        __func__,
        ModePreset->Preset
        ));
    }

    //
    // The setting stays as it is: it applies again when a monitor that can
    // show it is connected.
    //
    if ((Mode != NULL) && (Mode != &SinkInfo->PreferredMode) && (Kind == DSP_HDMI) &&
        !CanShowChosenMode (&DisplayState->ConnectorState, Mode))
    {
      DEBUG ((DEBUG_WARN, "%a: the monitor cannot show the chosen mode, using its own\n", __func__));
      Mode = (SinkInfo->PreferredMode.OscFreq != 0) ? &SinkInfo->PreferredMode : NULL;
    }
  }

  //
  // Never a mode the text console asserts on (DisplayPolicy.h).
  //
  Rotation = LcdGraphicsEffectiveRotation ();
  Source   = DspChooseMode (
               Kind,
               (Mode != NULL) ? Mode->HActive : 0,
               (Mode != NULL) ? Mode->VActive : 0,
               &Rotation
               );
  if (Source == DSP_MODE_NONE) {
    DEBUG ((DEBUG_ERROR, "%a: the panel has no mode the console can use, no GOP\n", __func__));
    return EFI_UNSUPPORTED;
  }

  if (Source == DSP_MODE_FALLBACK) {
    DEBUG ((DEBUG_WARN, "%a: No usable mode found! Falling back to 1920x1080.\n", __func__));
    Mode = GetPredefinedDisplayMode (DISPLAY_MODE_1920_1080_60);
  }

  if (Rotation != mRotation) {
    DEBUG ((
      DEBUG_WARN,
      "%a: %ux%u is too small to be turned by %u, shown as it is\n",
      __func__,
      Mode->HActive,
      Mode->VActive,
      mRotation
      ));
    mRotation = (UINT16)Rotation;
  }

  CopyMem (&Instance->DisplayModes[0], Mode, sizeof (*Mode));

  return EFI_SUCCESS;
}

//
// How much of a connector's EDID buffer is a whole, valid EDID: the base
// block and every extension it announces (up to what was read), or 0.
//
// DwHdmiQpConnectorGetEdid returns EFI_SUCCESS when its DDC read fails, after
// setting a fallback mode, and leaves whatever it had read in the buffer. So
// success from GetEdid says nothing about the bytes; they are checked here
// before anything outside this driver is shown them.
//
STATIC
UINT32
ValidEdidSize (
  IN CONST UINT8  *Edid
  )
{
  STATIC CONST UINT8  Header[EDID_HEADER_SIZE] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
  };
  UINT32              Blocks;
  UINT32              Index;

  if (CompareMem (Edid, Header, sizeof (Header)) != 0) {
    return 0;   // nothing was read: no message, this is the no-monitor case
  }

  Blocks = 1 + MIN (((CONST EDID_BASE *)Edid)->ExtensionFlag, EDID_MAX_EXTENSION_BLOCKS);
  for (Index = 0; Index < Blocks; Index++) {
    if (EFI_ERROR (CheckEdidBlock ((UINT8 *)EDID_BLOCK (Edid, Index), (UINT8)Index))) {
      return 0;
    }
  }

  return Blocks * EDID_BLOCK_SIZE;
}

STATIC
VOID
PublishEdid (
  IN LCD_INSTANCE   *Instance,
  IN DISPLAY_STATE  *PrimaryDisplayState
  )
{
  UINT8   *Edid;
  UINT32  Size;

  Edid = NULL;
  Size = 0;
  if (PrimaryDisplayState != NULL) {
    Size = ValidEdidSize (PrimaryDisplayState->ConnectorState.Edid);
    if (Size != 0) {
      Edid = PrimaryDisplayState->ConnectorState.Edid;
    }
  }

  DEBUG ((DEBUG_INFO, "%a: EDID %u bytes\n", __func__, Size));

  Instance->EdidDiscovered.SizeOfEdid = Size;
  Instance->EdidDiscovered.Edid       = Edid;
  Instance->EdidActive.SizeOfEdid     = Size;
  Instance->EdidActive.Edid           = Edid;
}

STATIC
VOID
LcdGraphicsOutputDestroy (
  IN LCD_INSTANCE  *Instance
  )
{
  UINTN  Index;

  if (Instance == NULL) {
    return;
  }

  if (mLcdInstance == Instance) {
    mLcdInstance = NULL;
  }

  if (Instance->Handle != NULL) {
    gBS->UninstallMultipleProtocolInterfaces (
           Instance->Handle,
           &gEfiGraphicsOutputProtocolGuid,
           &Instance->Gop,
           &gEfiDevicePathProtocolGuid,
           &Instance->DevicePath,
           &gEfiEdidDiscoveredProtocolGuid,
           &Instance->EdidDiscovered,
           &gEfiEdidActiveProtocolGuid,
           &Instance->EdidActive,
           NULL
           );
  }

  if (Instance->DisplayModes != NULL) {
    FreePool (Instance->DisplayModes);
  }

  for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
    if (Instance->DisplayStates[Index] != NULL) {
      FreePool (Instance->DisplayStates[Index]);
    }
  }

  FreePool (Instance);
}

STATIC
EFI_STATUS
EFIAPI
LcdGraphicsOutputInit (
  VOID
  )
{
  EFI_STATUS     Status;
  LCD_INSTANCE   *Instance = NULL;
  DISPLAY_STATE  *DisplayState;
  DISPLAY_STATE  *PrimaryDisplayState;
  BOOLEAN        ForceOutput;
  BOOLEAN        DuplicateOutput;
  ROCKCHIP_DSI_PANEL_PROTOCOL  *Panel;

  Instance = AllocateCopyPool (sizeof (LCD_INSTANCE), &mLcdTemplate);
  if (Instance == NULL) {
    ASSERT (FALSE);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = PrepareDisplays (Instance);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  ForceOutput     = PcdGetBool (PcdDisplayForceOutput);
  DuplicateOutput = PcdGetBool (PcdDisplayDuplicateOutput);

  PrimaryDisplayState = NULL;

  Status = DetectDisplays (
             Instance,
             ForceOutput,
             DuplicateOutput,
             &PrimaryDisplayState
             );
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  //
  // Whether a sink answered, or the output is only forced (GOP with no
  // screen): the boot manager asks questions only on a screen
  // (PlatformBootManagerLib CpuMaxFreqAsk.c).  Volatile.
  //
  {
    UINT8  Detected;

    Detected = (PrimaryDisplayState != NULL) ? 1 : 0;
    gRT->SetVariable (
           L"DisplayDetected",
           &gRK3576DxeFormSetGuid,
           EFI_VARIABLE_BOOTSERVICE_ACCESS,
           sizeof (Detected),
           &Detected
           );
  }

  DisplayState = NULL;

  if (PrimaryDisplayState != NULL) {
    DisplayState = PrimaryDisplayState;

    IdentifyDisplay (PrimaryDisplayState);
  } else if (ForceOutput) {
    UINT32  Kinds[VOP_OUTPUT_IF_NUMS];
    UINTN   Index;

    for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
      Kinds[Index] = ConnectorKind (Instance->DisplayStates[Index]);
    }

    DisplayState = Instance->DisplayStates[DspForced (Kinds, (UINT32)Instance->DisplayStatesCount)];

    //
    // An HDMI sink may be there by now.  If not, this sets the 1920x1080
    // HDMI mode that is used for a sink without an EDID.
    //
    if (ConnectorKind (DisplayState) == DSP_HDMI) {
      IdentifyDisplay (DisplayState);
    }

    DuplicateOutput = TRUE;
  }

  if (DisplayState == NULL) {
    ASSERT (FALSE);
    goto Exit;
  }

  mLcdInstance  = Instance;
  mPrimaryIsDsi = (DisplayState->ConnectorState.OutputInterface &
                   (VOP_OUTPUT_IF_MIPI0 | VOP_OUTPUT_IF_MIPI1)) != 0;

  //
  // Tell the panel that it is the screen an OS will be handed, so that its
  // backlight is described to the OS (RK3576AcpiPlatformDxe) only then: a
  // DSI screen lit as a duplicate of HDMI is not what the OS drives.
  //
  if (mPrimaryIsDsi &&
      !EFI_ERROR (gBS->LocateProtocol (&gRockchipDsiPanelProtocolGuid, NULL, (VOID **)&Panel)))
  {
    Panel->GopPrimary = TRUE;
  }

  Status = SetupDisplay (DisplayState);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  if (DuplicateOutput) {
    SetupAllDisplays (Instance, PrimaryDisplayState);
  }

  Instance->Gop.Mode  = &Instance->Mode;
  Instance->Mode.Info = &Instance->ModeInfo;

  Status = GetSupportedDisplayModes (Instance, DisplayState);
  if (EFI_ERROR (Status)) {
    goto Exit;
  }

  PublishEdid (Instance, PrimaryDisplayState);

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Instance->Handle,
                  &gEfiGraphicsOutputProtocolGuid,
                  &Instance->Gop,
                  &gEfiDevicePathProtocolGuid,
                  &Instance->DevicePath,
                  &gEfiEdidDiscoveredProtocolGuid,
                  &Instance->EdidDiscovered,
                  &gEfiEdidActiveProtocolGuid,
                  &Instance->EdidActive,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Failed to install GOP. Status=%r\n",
      __func__,
      Status
      ));
    goto Exit;
  }

Exit:
  if (EFI_ERROR (Status)) {
    LcdGraphicsOutputDestroy (Instance);
  }

  return Status;
}

/**
  Make the GOP describe the screen for the rotation that is in force now,
  blank the screen, and let the console drivers bind again so that they pick
  the new geometry up.
**/
STATIC
VOID
LcdGraphicsApplyRotation (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop = &mLcdInstance->Gop;

  LcdGraphicsSetModeInfo (Gop, Gop->Mode->Info, &mLcdInstance->DisplayModes[Gop->Mode->Mode], TRUE);
  ZeroMem ((VOID *)(UINTN)Gop->Mode->FrameBufferBase, Gop->Mode->FrameBufferSize);

  gBS->DisconnectController (mLcdInstance->Handle, NULL, NULL);
  gBS->ConnectController (mLcdInstance->Handle, NULL, NULL, TRUE);
}

/**
  Whether an image is one the rotation has to come off for: an application
  (not a driver) that was not loaded from a firmware volume.  That is an OS
  loader, or something run from a disk, which may write the framebuffer
  directly.
**/
STATIC
BOOLEAN
LcdGraphicsImageWantsNativeScan (
  IN EFI_HANDLE  ImageHandle
  )
{
  EFI_LOADED_IMAGE_PROTOCOL  *Image;
  VOID                       *Fv;

  if (EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Image))) {
    return FALSE;
  }

  if (Image->ImageCodeType != EfiLoaderCode) {
    return FALSE;
  }

  if ((Image->DeviceHandle != NULL) &&
      !EFI_ERROR (gBS->HandleProtocol (Image->DeviceHandle, &gEfiFirmwareVolume2ProtocolGuid, &Fv)))
  {
    return FALSE;
  }

  return TRUE;
}

/**
  gBS->StartImage, wrapped.

  The rotation has to be off while an OS loader or an application from a
  disk runs, and back on when it returns: an application leaves, a boot
  option fails and the boot manager menu comes up again.  There is no event
  for "the image came back", so the image is bracketed here.  An OS that
  boots never returns, which is the case that matters.

  ReadyToBoot is not the test: the Shell is started as a boot option too,
  and it has to stay rotated, while a loader started from the Shell is not
  announced at all and has to have the rotation off.
**/
STATIC
EFI_STATUS
EFIAPI
LcdGraphicsStartImage (
  IN  EFI_HANDLE  ImageHandle,
  OUT UINTN       *ExitDataSize,
  OUT CHAR16      **ExitData  OPTIONAL
  )
{
  EFI_STATUS  Status;
  BOOLEAN     Ended = FALSE;
  BOOLEAN     Logo;

  Logo     = mLogoDue;
  mLogoDue = FALSE;
  if ((mLcdInstance != NULL) && !mRotationEnded &&
      (mLcdInstance->Gop.Mode->Mode < mLcdInstance->Gop.Mode->MaxMode) &&
      (LcdGraphicsEffectiveRotation () != 0) &&
      LcdGraphicsImageWantsNativeScan (ImageHandle))
  {
    DEBUG ((DEBUG_INFO, "%a: rotation off for the image being started\n", __func__));
    mRotationEnded = TRUE;
    LcdGraphicsApplyRotation ();
    Ended = TRUE;
    if (Logo) {
      BgrtDrawNative (&mLcdInstance->Gop);
    }
  }

  Status = mOriginalStartImage (ImageHandle, ExitDataSize, ExitData);

  if (Ended) {
    DEBUG ((DEBUG_INFO, "%a: image returned (%r), rotation back on\n", __func__, Status));
    mRotationEnded = FALSE;
    LcdGraphicsApplyRotation ();
  }

  return Status;
}

/**
  The boot manager starts a boot option next.  Only that image gets the logo,
  not one that is started from the Shell later.
**/
STATIC
VOID
EFIAPI
LcdGraphicsReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mLogoDue = TRUE;
}

VOID
EFIAPI
LcdGraphicsOutputEndOfDxeEventHandler (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  gBS->CloseEvent (Event);

  LcdGraphicsOutputInit ();
}

EFI_STATUS
EFIAPI
LcdGraphicsOutputDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   ReadyToBootEvent;
  EFI_EVENT   EndOfDxeEvent;

  Status = gBS->LocateProtocol (
                  &gEfiCpuArchProtocolGuid,
                  NULL,
                  (VOID **)&mCpu
                  );
  if (EFI_ERROR (Status)) {
    ASSERT_EFI_ERROR (Status);
    return Status;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  LcdGraphicsOutputEndOfDxeEventHandler,
                  NULL,
                  &gEfiEndOfDxeEventGroupGuid,
                  &EndOfDxeEvent
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  LcdGraphicsReadyToBoot,
                  NULL,
                  &gEfiEventReadyToBootGuid,
                  &ReadyToBootEvent
                  );
  ASSERT_EFI_ERROR (Status);

  {
    //
    // Put the wrapper in the boot services table.  The table carries a
    // CRC, so that is redone.
    //
    {
      EFI_TPL  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);

      mOriginalStartImage = gBS->StartImage;
      gBS->StartImage     = LcdGraphicsStartImage;
      gBS->Hdr.CRC32      = 0;
      gBS->CalculateCrc32 (gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
      gBS->RestoreTPL (Tpl);
    }
  }

  return Status;
}

STATIC
VOID
LcdGraphicsSetModeInfo (
  IN  EFI_GRAPHICS_OUTPUT_PROTOCOL          *This,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info,
  IN  CONST DISPLAY_MODE                    *DisplayMode,
  IN  BOOLEAN                               Update
  )
{
  UINT16  Rotation = LcdGraphicsEffectiveRotation ();

  This->Mode->Info->Version = 0;

  if ((Rotation == 90) || (Rotation == 270)) {
    //
    // Swap the reported resolution and only allow Blt operations.
    //
    Info->HorizontalResolution = DisplayMode->VActive;
    Info->VerticalResolution   = DisplayMode->HActive;
    Info->PixelFormat          = PixelBltOnly;
  } else {
    Info->HorizontalResolution = DisplayMode->HActive;
    Info->VerticalResolution   = DisplayMode->VActive;
    Info->PixelFormat          = PixelBlueGreenRedReserved8BitPerColor;
  }

  Info->PixelsPerScanLine = Info->HorizontalResolution;

  if (Update) {
    switch (Rotation) {
      case 90:
      case 270:
        This->Blt = LcdGraphicsBltRotated;
        break;

      default:
        This->Blt = LcdGraphicsBlt;

        if (Rotation != 0) {
          DEBUG ((DEBUG_ERROR, "%a: Unsupported rotation %u\n", __func__, Rotation));
          ASSERT (FALSE);
        }

        break;
    }
  }
}

EFI_STATUS
EFIAPI
LcdGraphicsQueryMode (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL           *This,
  IN UINT32                                 ModeNumber,
  OUT UINTN                                 *SizeOfInfo,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  **Info
  )
{
  LCD_INSTANCE  *Instance;
  DISPLAY_MODE  *Mode;

  if ((This == NULL) ||
      (Info == NULL) ||
      (SizeOfInfo == NULL) ||
      (ModeNumber >= This->Mode->MaxMode))
  {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Invalid parameter! (ModeNumber=%d)\n",
      __func__,
      ModeNumber
      ));
    return EFI_INVALID_PARAMETER;
  }

  *Info = AllocateZeroPool (sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION));
  if (*Info == NULL) {
    ASSERT (FALSE);
    return EFI_OUT_OF_RESOURCES;
  }

  Instance = LCD_INSTANCE_FROM_GOP_THIS (This);
  Mode     = &Instance->DisplayModes[ModeNumber];

  *SizeOfInfo = sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION);

  LcdGraphicsSetModeInfo (This, *Info, Mode, FALSE);

  return EFI_SUCCESS;
}

//
// ---------------------------------------------------------------------------
// VOP2 bring-up test pattern
// ---------------------------------------------------------------------------
//
// Set to 0 for a production build.
//
// "Signal locks but the picture is black" and "nothing is drawn into the
// framebuffer" look identical from the far end of an HDMI cable, and the whole
// EDK2 console stack (GraphicsConsole -> ConSplitter -> Blt -> LogoDxe) sits
// between the two.  This writes a known pattern straight into the framebuffer
// with plain 32-bit stores, so a photograph of the screen answers the question
// on its own without needing a single VOP2 register read.
//
// What each element tells us:
//
//   colour bars   scanout works at all, and the pixel format and stride are
//                 right.  Wrong stride shears the bars diagonally; a swapped
//                 format reorders them (expected left to right: white, yellow,
//                 cyan, green, magenta, red, blue, black).
//   white border  the active area lines up with the timing.  A border that is
//                 clipped or offset is the bg/pre-scan delay problem, not a
//                 compositing problem.
//   corner blocks orientation and that the last scanline is reached: red near
//                 the top-left, green near the bottom-right.
//   centre block  drawn *after* the connector is enabled.  Bars but no centre
//                 block means writes stop landing once scanout is running,
//                 which would point at the write-combining mapping rather than
//                 at VOP2.
//
//
// Off.  With the pattern on, the GOP paints colour bars over the black fill
// the UEFI spec asks for on mode set, so the shipping firmware showed bars
// instead of the console.  That was the right trade while a picture at all was
// in question; it is not something to ship.  Flip to 1 for a bring-up build.
//
#define RK_VOP2_TEST_PATTERN  0

//
// Phase 1 writes the framebuffer while scanout is already running. That was
// worth having when the framebuffer contents were in question; with an external
// capture card supplying ground truth it is just one more thing touching the
// hardware mid-flight, so it is off by default.
//
#define RK_VOP2_TEST_PATTERN_PHASE1  0

#if RK_VOP2_TEST_PATTERN

//
// PixelBlueGreenRedReserved8BitPerColor: byte 0 blue, byte 1 green, byte 2
// red.  Little-endian, so a pixel is (R << 16) | (G << 8) | B.
//
#define RK_TP_WHITE    0x00FFFFFFu
#define RK_TP_YELLOW   0x00FFFF00u
#define RK_TP_CYAN     0x0000FFFFu
#define RK_TP_GREEN    0x0000FF00u
#define RK_TP_MAGENTA  0x00FF00FFu
#define RK_TP_RED      0x00FF0000u
#define RK_TP_BLUE     0x000000FFu
#define RK_TP_BLACK    0x00000000u

#define RK_TP_BORDER   4     // white frame thickness, pixels
#define RK_TP_CORNER   64    // corner block size, pixels
#define RK_TP_INSET    8     // corner block distance from the edge
#define RK_TP_CENTRE   128   // phase-1 centre block size, pixels

STATIC
VOID
RkFillRect (
  IN volatile UINT32  *Fb,
  IN UINT32           PixelsPerScanLine,
  IN UINT32           X,
  IN UINT32           Y,
  IN UINT32           W,
  IN UINT32           H,
  IN UINT32           Colour
  )
{
  UINT32  Row;
  UINT32  Col;

  for (Row = 0; Row < H; Row++) {
    volatile UINT32  *Line = Fb + ((UINTN)(Y + Row) * PixelsPerScanLine) + X;

    for (Col = 0; Col < W; Col++) {
      Line[Col] = Colour;
    }
  }
}

STATIC
VOID
RkDrawTestPattern (
  IN EFI_PHYSICAL_ADDRESS  FbBase,
  IN UINT32                Width,
  IN UINT32                Height,
  IN UINT32                PixelsPerScanLine,
  IN UINT32                Phase
  )
{
  STATIC CONST UINT32  Bars[8] = {
    RK_TP_WHITE, RK_TP_YELLOW, RK_TP_CYAN,  RK_TP_GREEN,
    RK_TP_MAGENTA, RK_TP_RED,  RK_TP_BLUE,  RK_TP_BLACK
  };

  volatile UINT32  *Fb;
  UINT32           BarWidth;
  UINT32           X;
  UINT32           Y;

  if ((FbBase == 0) || (Width == 0) || (Height == 0)) {
    return;
  }

  Fb = (volatile UINT32 *)(UINTN)FbBase;

  if (Phase == 0) {
    //
    // Colour bars across the whole visible area. The last bar absorbs the
    // remainder when the width does not divide by eight.
    //
    BarWidth = Width / ARRAY_SIZE (Bars);
    if (BarWidth == 0) {
      BarWidth = 1;
    }

    for (Y = 0; Y < Height; Y++) {
      volatile UINT32  *Line = Fb + ((UINTN)Y * PixelsPerScanLine);

      for (X = 0; X < Width; X++) {
        UINT32  Bar = X / BarWidth;

        Line[X] = Bars[MIN (Bar, ARRAY_SIZE (Bars) - 1)];
      }
    }

    //
    // White frame, so a clipped or shifted active area is obvious.
    //
    if ((Width > 2 * RK_TP_BORDER) && (Height > 2 * RK_TP_BORDER)) {
      RkFillRect (Fb, PixelsPerScanLine, 0, 0, Width, RK_TP_BORDER, RK_TP_WHITE);
      RkFillRect (Fb, PixelsPerScanLine, 0, Height - RK_TP_BORDER, Width, RK_TP_BORDER, RK_TP_WHITE);
      RkFillRect (Fb, PixelsPerScanLine, 0, 0, RK_TP_BORDER, Height, RK_TP_WHITE);
      RkFillRect (Fb, PixelsPerScanLine, Width - RK_TP_BORDER, 0, RK_TP_BORDER, Height, RK_TP_WHITE);
    }

    //
    // Corner markers, inset so they sit inside the frame.
    //
    if ((Width > 2 * (RK_TP_INSET + RK_TP_CORNER)) &&
        (Height > 2 * (RK_TP_INSET + RK_TP_CORNER)))
    {
      RkFillRect (
        Fb, PixelsPerScanLine,
        RK_TP_INSET, RK_TP_INSET,
        RK_TP_CORNER, RK_TP_CORNER, RK_TP_RED
        );
      RkFillRect (
        Fb, PixelsPerScanLine,
        Width - RK_TP_INSET - RK_TP_CORNER,
        Height - RK_TP_INSET - RK_TP_CORNER,
        RK_TP_CORNER, RK_TP_CORNER, RK_TP_GREEN
        );
    }

    DEBUG ((
      DEBUG_ERROR,
      "[RK3576-TP] phase 0: bars+frame+corners drawn at 0x%lx (%ux%u, ppsl %u)\n",
      (UINT64)FbBase, Width, Height, PixelsPerScanLine
      ));
  } else {
    //
    // Drawn after the connector is live. Blue so it cannot be confused with
    // anything from phase 0 at that position.
    //
    if ((Width > RK_TP_CENTRE) && (Height > RK_TP_CENTRE)) {
      RkFillRect (
        Fb, PixelsPerScanLine,
        (Width - RK_TP_CENTRE) / 2,
        (Height - RK_TP_CENTRE) / 2,
        RK_TP_CENTRE, RK_TP_CENTRE, RK_TP_BLUE
        );
    }

    DEBUG ((
      DEBUG_ERROR,
      "[RK3576-TP] phase 1: centre block drawn after connector enable\n"
      ));
  }

  //
  // The framebuffer is mapped write-combining; make sure the stores are out of
  // the write buffers before the VOP2 DMA reads them.
  //
  MemoryFence ();
}

#endif /* RK_VOP2_TEST_PATTERN */

EFI_STATUS
EFIAPI
LcdGraphicsSetMode (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL  *This,
  IN UINT32                        ModeNumber
  )
{
  EFI_STATUS                     Status;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  FillColour;
  LCD_INSTANCE                   *Instance;
  EFI_PHYSICAL_ADDRESS           VramBaseAddress;
  UINTN                          VramSize;
  UINTN                          NumVramPages;
  UINTN                          NumPreviousVramPages;
  DISPLAY_MODE                   *Mode;
  DRM_DISPLAY_MODE               *DrmMode;
  DISPLAY_STATE                  *DisplayState;
  ROCKCHIP_CRTC_PROTOCOL         *Crtc;
  CRTC_STATE                     *CrtcState;
  ROCKCHIP_CONNECTOR_PROTOCOL    *Connector;
  CONNECTOR_STATE                *ConnectorState;
  UINTN                          Index;

  Instance = LCD_INSTANCE_FROM_GOP_THIS (This);

  if (ModeNumber >= This->Mode->MaxMode) {
    DEBUG ((
      DEBUG_ERROR,
      "%a: Unsupported mode number %d\n",
      __func__,
      ModeNumber
      ));
    Status = EFI_UNSUPPORTED;
    goto EXIT;
  }

  if (ModeNumber == This->Mode->Mode) {
    Status = EFI_SUCCESS;
    goto EXIT;
  }

  Mode = &Instance->DisplayModes[ModeNumber];

  VramBaseAddress = This->Mode->FrameBufferBase;

  VramSize = Mode->HActive * Mode->VActive * RK_BYTES_PER_PIXEL;

  NumVramPages         = EFI_SIZE_TO_PAGES (VramSize);
  NumPreviousVramPages = EFI_SIZE_TO_PAGES (This->Mode->FrameBufferSize);

  if (NumPreviousVramPages < NumVramPages) {
    if (NumPreviousVramPages != 0) {
      gBS->FreePages (VramBaseAddress, NumPreviousVramPages);
      This->Mode->FrameBufferSize = 0;
    }

    VramBaseAddress = SIZE_4GB - 1; // VOP2 only supports 32-bit addresses
    Status          = gBS->AllocatePages (
                             AllocateMaxAddress,
                             EfiRuntimeServicesData,
                             NumVramPages,
                             &VramBaseAddress
                             );
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Could not allocate %u pages for mode %u: %r\n",
        __func__,
        NumVramPages,
        ModeNumber,
        Status
        ));
      return Status;
    }

    Status = mCpu->SetMemoryAttributes (
                     mCpu,
                     VramBaseAddress,
                     ALIGN_VALUE (VramSize, EFI_PAGE_SIZE),
                     EFI_MEMORY_WC
                     );
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "%a: Couldn't set framebuffer attributes: %r\n",
        __func__,
        Status
        ));
      goto EXIT;
    }
  }

  // Update the UEFI mode information
  LcdGraphicsSetModeInfo (This, This->Mode->Info, Mode, TRUE);

  Instance->Mode.SizeOfInfo = sizeof (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION);

  This->Mode->FrameBufferBase = VramBaseAddress;
  This->Mode->FrameBufferSize = VramSize;

  // Last: a timer callback that looks at the mode must not see the new
  // number without its frame buffer.
  This->Mode->Mode = ModeNumber;

  DEBUG ((DEBUG_INFO,
    "[RK3576-GOP] FB installed: %ux%u PPSL=%u stride=%u bytes "
    "FbBase=0x%lx FbSize=%u (mode HxV = %ux%u)\n",
    This->Mode->Info->HorizontalResolution,
    This->Mode->Info->VerticalResolution,
    This->Mode->Info->PixelsPerScanLine,
    This->Mode->Info->PixelsPerScanLine * RK_BYTES_PER_PIXEL,
    (UINT64)VramBaseAddress,
    VramSize,
    Mode->HActive,
    Mode->VActive));

  // The UEFI spec requires that we now clear the visible portions of the
  // output display to black.

  // Set the fill colour to black
  SetMem (&FillColour, sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL), 0x0);

  // Fill the entire visible area with the same colour.
  Status = This->Blt (
                   This,
                   &FillColour,
                   EfiBltVideoFill,
                   0,
                   0,
                   0,
                   0,
                   This->Mode->Info->HorizontalResolution,
                   This->Mode->Info->VerticalResolution,
                   0
                   );

#if RK_VOP2_TEST_PATTERN
  //
  // Overwrite the black fill the UEFI spec just asked for. This is a bring-up
  // build; the pattern has to be in memory before scanout starts.
  //
  RkDrawTestPattern (
    VramBaseAddress,
    This->Mode->Info->HorizontalResolution,
    This->Mode->Info->VerticalResolution,
    This->Mode->Info->PixelsPerScanLine,
    0
    );
#endif

  for (Index = 0; Index < Instance->DisplayStatesCount; Index++) {
    DisplayState = Instance->DisplayStates[Index];
    if ((DisplayState == NULL) || !DisplayState->IsEnable) {
      continue;
    }

    Crtc           = (ROCKCHIP_CRTC_PROTOCOL *)DisplayState->CrtcState.Crtc;
    Connector      = (ROCKCHIP_CONNECTOR_PROTOCOL *)DisplayState->ConnectorState.Connector;
    CrtcState      = &DisplayState->CrtcState;
    ConnectorState = &DisplayState->ConnectorState;
    DrmMode        = &DisplayState->ConnectorState.DisplayMode;

    DisplayModeToDrm (Mode, DrmMode);
    ConnectorState->DisplayModeVic = Mode->Vic;

    DEBUG ((
      DEBUG_INFO,
      "%a: detailed mode clock %u kHz, flags[%x]\n"
      "          H: %04d %04d %04d %04d\n"
      "          V: %04d %04d %04d %04d\n"
      "      bus_format: %x\n",
      __func__,
      DrmMode->Clock,
      DrmMode->Flags,
      DrmMode->HDisplay,
      DrmMode->HSyncStart,
      DrmMode->HSyncEnd,
      DrmMode->HTotal,
      DrmMode->VDisplay,
      DrmMode->VSyncStart,
      DrmMode->VSyncEnd,
      DrmMode->VTotal,
      ConnectorState->BusFormat
      ));

    Status = DisplaySetCrtcInfo (DrmMode, CRTC_INTERLACE_HALVE_V);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "%a: DisplaySetCrtcInfo failed: %r\n", __func__, Status));
      goto EXIT;
    }

    if (Crtc->Init != NULL) {
      Status = Crtc->Init (Crtc, DisplayState);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "%a: Crtc->Init failed: %r\n", __func__, Status));
        goto EXIT;
      }
    } else {
      DEBUG ((DEBUG_WARN, "%a: CRTC has no Init; display will not come up\n", __func__));
    }

    /* adapt to uefi display architecture */
    CrtcState->Format  = ROCKCHIP_FMT_ARGB8888;
    CrtcState->SrcW    = ConnectorState->DisplayMode.HDisplay;
    CrtcState->SrcH    = ConnectorState->DisplayMode.VDisplay;
    CrtcState->SrcX    = 0;
    CrtcState->SrcY    = 0;
    CrtcState->CrtcW   = ConnectorState->DisplayMode.HDisplay;
    CrtcState->CrtcH   = ConnectorState->DisplayMode.VDisplay;
    CrtcState->CrtcX   = 0;
    CrtcState->CrtcY   = 0;
    CrtcState->YMirror = 0;
    CrtcState->RBSwap  = 0;

    CrtcState->XVirtual   = ALIGN (CrtcState->SrcW * RK_BYTES_PER_PIXEL * 8, 32) >> 5;
    CrtcState->DMAAddress = (UINT32)VramBaseAddress;

    if (Crtc->SetPlane != NULL) {
      Crtc->SetPlane (Crtc, DisplayState);
    } else {
      DEBUG ((DEBUG_WARN, "%a: CRTC has no SetPlane; nothing will be composited\n", __func__));
    }

    if (Crtc->Enable != NULL) {
      Crtc->Enable (Crtc, DisplayState);
    } else {
      DEBUG ((DEBUG_WARN, "%a: CRTC has no Enable; scanout will not start\n", __func__));
    }

    if (Connector->Enable != NULL) {
      Connector->Enable (Connector, DisplayState);
    } else {
      DEBUG ((DEBUG_WARN, "%a: connector has no Enable; no link will be brought up\n", __func__));
    }
  }

#if RK_VOP2_TEST_PATTERN && RK_VOP2_TEST_PATTERN_PHASE1
  //
  // Second marker, written while scanout is already running.
  //
  RkDrawTestPattern (
    VramBaseAddress,
    This->Mode->Info->HorizontalResolution,
    This->Mode->Info->VerticalResolution,
    This->Mode->Info->PixelsPerScanLine,
    1
    );
#endif

EXIT:
  return Status;
}

BOOLEAN
IsDisplayModeSupported (
  IN CONNECTOR_STATE     *ConnectorState,
  IN CONST DISPLAY_MODE  *DisplayMode
  )
{
  DISPLAY_SINK_INFO  *SinkInfo;

  SinkInfo = &ConnectorState->SinkInfo;

  // TODO: should query CRTC and connector instead.

  if ((DisplayMode->OscFreq < VOP_PIXEL_CLOCK_MIN) ||
      (DisplayMode->OscFreq > VOP_PIXEL_CLOCK_MAX) ||
      (DisplayMode->HActive < VOP_HORIZONTAL_RES_MIN) ||
      (DisplayMode->HActive > VOP_HORIZONTAL_RES_MAX) ||
      (DisplayMode->VActive < VOP_VERTICAL_RES_MIN) ||
      (DisplayMode->VActive > VOP_VERTICAL_RES_MAX))
  {
    return FALSE;
  }

  if ((ConnectorState->MaxPixelClock != 0) &&
      (DisplayMode->OscFreq > ConnectorState->MaxPixelClock))
  {
    return FALSE;
  }

  if (ConnectorState->Type == DRM_MODE_CONNECTOR_HDMIA) {
    if ((DisplayMode->OscFreq > 340000) &&
        (!SinkInfo->HdmiInfo.Hdmi20Supported ||
         SinkInfo->HdmiInfo.Hdmi20SpeedLimited ||
         !SinkInfo->HdmiInfo.ScdcSupported))
    {
      return FALSE;
    }
  }

  return TRUE;
}

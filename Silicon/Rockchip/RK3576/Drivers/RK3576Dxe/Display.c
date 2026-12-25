/** @file
 *
 *  RK3576 DXE display variable management.
 *
 *  Ported from Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/Display.c
 *  Key differences from RK3588:
 *   - Uses gRK3576DxeFormSetGuid as the NVRAM variable namespace
 *   - No HDMI0/EDP0 mutual exclusion (RK3576 has no EDP connector)
 *   - ROCK 4D has a single HDMI0 output
 *
 *  Copyright (c) 2025, Mario Bălănică <mariobalanica02@gmail.com>
 *  Copyright (c) 2026, gahingwoo <gahing@gahingwoo.com>
 *
 *  SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 **/

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SimpleTextInEx.h>
#include <VarStoreData.h>

#include "RK3576DxeFormSetGuid.h"
#include "Display.h"
#include "DisplayModeMigrate.h"
#include "SettingStored.h"

STATIC VOID  *mTextInExInstallRegistration;

STATIC
EFI_STATUS
InitializeDisplayVariables (
  IN BOOLEAN  Reset
  )
{
  EFI_STATUS                                 Status;
  UINTN                                      Index;
  UINT32                                     *Connectors;
  UINTN                                      ConnectorsCount;
  UINT32                                     ConnectorsMask;
  UINTN                                      Size;
  UINT8                                      Var8;
  UINT16                                     Var16;
  VOID                                       *PcdData;
  DISPLAY_MODE_PRESET_VARSTORE_DATA          ModePreset;
  DISPLAY_MODE_STORED                        Stored;
  DISPLAY_MODE_ACTION                        Action;
  DISPLAY_MODE                               ModeCustom;
  DISPLAY_CONNECTORS_PRIORITY_VARSTORE_DATA  ConnectorsPriority;

  Connectors      = PcdGetPtr (PcdDisplayConnectors);
  ConnectorsCount = PcdGetSize (PcdDisplayConnectors) / sizeof (*Connectors);
  ASSERT (ConnectorsCount <= VOP_OUTPUT_IF_NUMS);

  ConnectorsMask = 0;
  for (Index = 0; Index < ConnectorsCount; Index++) {
    ConnectorsMask |= Connectors[Index];
  }

  Status = PcdSet32S (PcdDisplayConnectorsMask, ConnectorsMask);
  SETTING_STORED (Status);

  if (ConnectorsMask == 0) {
    return EFI_UNSUPPORTED;
  }

  //
  // Write a boot-time (volatile) variable so the VFR browser can evaluate
  // suppressif conditions that reference get(DisplayConnectorsMask).
  //
  Size = sizeof (ConnectorsMask);
  gRT->SetVariable (
         L"DisplayConnectorsMask",
         &gRK3576DxeFormSetGuid,
         EFI_VARIABLE_BOOTSERVICE_ACCESS,
         Size,
         &ConnectorsMask
         );

  //
  // DisplayModePreset: write boot-time default hint var for VFR, then the
  // default when no mode is stored, or, once, when an older firmware may
  // have stored it (DisplayModeMigrate.h).  After that it is the user's.
  //
  PcdData = PcdGetPtr (PcdDisplayModePresetDefault);
  ASSERT (PcdData != NULL);
  if (PcdData != NULL) {
    Size   = sizeof (ModePreset);
    Status = gRT->SetVariable (
                    L"DisplayModeDefault",
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    Size,
                    PcdData
                    );
    SETTING_STORED (Status);

    ZeroMem (&Stored, sizeof (Stored));
    ZeroMem (&ModePreset, sizeof (ModePreset));
    Stored.Default = ((DISPLAY_MODE_PRESET_VARSTORE_DATA *)PcdData)->Preset;

    Size   = sizeof (ModePreset);
    Status = !Reset ? gRT->GetVariable (
                             L"DisplayModePreset",
                             &gRK3576DxeFormSetGuid,
                             NULL,
                             &Size,
                             &ModePreset
                             ) : EFI_NOT_FOUND;
    Stored.HaveMode = !EFI_ERROR (Status) && (Size == sizeof (ModePreset));
    Stored.Mode     = ModePreset.Preset;

    Var8   = 0;
    Size   = sizeof (Var8);
    Status = gRT->GetVariable (
                    L"DisplayModeVersion",
                    &gRK3576DxeFormSetGuid,
                    NULL,
                    &Size,
                    &Var8
                    );
    Stored.HaveVersion  = !EFI_ERROR (Status) || (Status == EFI_BUFFER_TOO_SMALL);
    Stored.VersionValid = !EFI_ERROR (Status) && (Size == sizeof (Var8));
    Stored.Version      = Var8;

    Action = DisplayModeMigrate (&Stored);
    Status = EFI_SUCCESS;
    if (Action.WriteDefault) {
      Size   = sizeof (ModePreset);
      Status = PcdSetPtrS (PcdDisplayModePreset, &Size, PcdData);

      //
      // The variable itself too: a stored one of another size keeps that
      // size through the PCD.
      //
      Status = gRT->SetVariable (
                      L"DisplayModePreset",
                      &gRK3576DxeFormSetGuid,
                      EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                      sizeof (ModePreset),
                      PcdData
                      );
      DEBUG ((
        EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
        "RK3576Dxe: Display Mode 0x%x (stored: %d) -> default 0x%x: %r\n",
        Stored.Mode,
        Stored.HaveMode,
        Stored.Default,
        Status
        ));
    }

    if (Action.WriteVersion && !EFI_ERROR (Status)) {
      Var8   = DISPLAY_MODE_VERSION;
      Status = gRT->SetVariable (
                      L"DisplayModeVersion",
                      &gRK3576DxeFormSetGuid,
                      EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                      sizeof (Var8),
                      &Var8
                      );
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "RK3576Dxe: could not store DisplayModeVersion: %r\n", Status));
      }
    }
  }

  //
  // DisplayModeCustom: write boot-time default for VFR, seed PCD on first boot.
  //
  PcdData = PcdGetPtr (PcdDisplayModeCustomDefault);
  ASSERT (PcdData != NULL);
  if (PcdData != NULL) {
    Size   = sizeof (ModeCustom);
    Status = gRT->SetVariable (
                    L"DisplayModeCustomDefault",
                    &gRK3576DxeFormSetGuid,
                    EFI_VARIABLE_BOOTSERVICE_ACCESS,
                    Size,
                    PcdData
                    );
    SETTING_STORED (Status);

    Status = !Reset ? gRT->GetVariable (
                             L"DisplayModeCustom",
                             &gRK3576DxeFormSetGuid,
                             NULL,
                             &Size,
                             &ModeCustom
                             ) : EFI_NOT_FOUND;
    //
    // GetVariable sets Size to the saved variable's.  One of another size is
    // no mode, and its size must not be the one the default is written with.
    //
    if (EFI_ERROR (Status) || (Size != sizeof (ModeCustom))) {
      Size   = sizeof (ModeCustom);
      Status = PcdSetPtrS (PcdDisplayModeCustom, &Size, PcdData);
      SETTING_STORED (Status);
    }
  }

  //
  // DisplayConnectorsPriority: seed from board connector list on first boot.
  //
  Size   = sizeof (ConnectorsPriority);
  Status = !Reset ? gRT->GetVariable (
                           L"DisplayConnectorsPriority",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &ConnectorsPriority
                           ) : EFI_NOT_FOUND;
  //
  // A saved order from an older firmware lists only the connectors that
  // firmware knew.  LcdGraphicsOutputDxe drops a connector the order does not
  // name, so a board that gains one (the TaishanPi 3M's DSI screen) would
  // never use it.  Seed again when the saved order misses a connector.
  //
  if (!EFI_ERROR (Status) && (Size != sizeof (ConnectorsPriority))) {
    DEBUG ((DEBUG_WARN, "Display: saved connector order has %u bytes, seeding again\n", (UINT32)Size));
    Status = EFI_NOT_FOUND;
  }

  if (!EFI_ERROR (Status)) {
    for (Index = 0; Index < ConnectorsCount; Index++) {
      UINTN  Slot;

      for (Slot = 0; Slot < ARRAY_SIZE (ConnectorsPriority.Order); Slot++) {
        if (ConnectorsPriority.Order[Slot] == Connectors[Index]) {
          break;
        }
      }

      if (Slot == ARRAY_SIZE (ConnectorsPriority.Order)) {
        DEBUG ((DEBUG_INFO, "Display: saved connector order lacks 0x%x, seeding again\n", Connectors[Index]));
        Status = EFI_NOT_FOUND;
        break;
      }
    }
  }

  if (EFI_ERROR (Status)) {
    ZeroMem (&ConnectorsPriority, sizeof (ConnectorsPriority));
    CopyMem (&ConnectorsPriority.Order, Connectors, ConnectorsCount * sizeof (*Connectors));

    Size   = sizeof (ConnectorsPriority);
    Status = PcdSetPtrS (PcdDisplayConnectorsPriority, &Size, &ConnectorsPriority);
    SETTING_STORED (Status);
  }

  //
  // DisplayForceOutput
  //
  Size   = sizeof (Var8);
  Status = !Reset ? gRT->GetVariable (
                           L"DisplayForceOutput",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &Var8
                           ) : EFI_NOT_FOUND;
  if (EFI_ERROR (Status)) {
    Status = PcdSetBoolS (PcdDisplayForceOutput, FixedPcdGetBool (PcdDisplayForceOutputDefault));
    SETTING_STORED (Status);
  }

  //
  // DisplayDuplicateOutput
  //
  Size   = sizeof (Var8);
  Status = !Reset ? gRT->GetVariable (
                           L"DisplayDuplicateOutput",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &Var8
                           ) : EFI_NOT_FOUND;
  if (EFI_ERROR (Status)) {
    Status = PcdSetBoolS (PcdDisplayDuplicateOutput, FixedPcdGetBool (PcdDisplayDuplicateOutputDefault));
    SETTING_STORED (Status);
  }

  //
  // DisplayRotation
  //
  Size   = sizeof (Var16);
  Status = !Reset ? gRT->GetVariable (
                           L"DisplayRotation",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &Var16
                           ) : EFI_NOT_FOUND;
  if (EFI_ERROR (Status)) {
    Status = PcdSet16S (PcdDisplayRotation, FixedPcdGet16 (PcdDisplayRotationDefault));
    SETTING_STORED (Status);
  }

  //
  // HdmiSignalingMode
  //
  Size   = sizeof (Var8);
  Status = !Reset ? gRT->GetVariable (
                           L"HdmiSignalingMode",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &Var8
                           ) : EFI_NOT_FOUND;
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdHdmiSignalingMode, FixedPcdGet8 (PcdHdmiSignalingModeDefault));
    SETTING_STORED (Status);
  }

  //
  // DisplayBrightness: the backlight of a MIPI DSI screen, read by the
  // board's panel code when it lights the screen.  The option is shown only
  // on a board with a DSI connector (RK3576DxeHii.vfr).
  //
  Size   = sizeof (Var8);
  Status = !Reset ? gRT->GetVariable (
                           L"DisplayBrightness",
                           &gRK3576DxeFormSetGuid,
                           NULL,
                           &Size,
                           &Var8
                           ) : EFI_NOT_FOUND;
  if (EFI_ERROR (Status)) {
    Status = PcdSet8S (PcdDisplayBrightness, FixedPcdGet8 (PcdDisplayBrightnessDefault));
    SETTING_STORED (Status);
  }

  DEBUG ((DEBUG_INFO, "RK3576Dxe: Display ConnectorsMask=0x%08x, %u connector(s)\n",
          ConnectorsMask, (UINT32)ConnectorsCount));

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
ResetKeyHandler (
  IN EFI_KEY_DATA  *KeyData
  )
{
  DEBUG ((DEBUG_INFO, "RK3576Dxe: Display reset key pressed, restoring default settings.\n"));

  InitializeDisplayVariables (TRUE);

  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);

  return EFI_SUCCESS;
}

STATIC
VOID
EFIAPI
OnTextInExInstallNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                         Status;
  UINTN                              HandleCount;
  EFI_HANDLE                         *HandleBuffer;
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *SimpleTextInEx;
  EFI_HANDLE                         KeyNotifyHandle;
  EFI_KEY_DATA                       ResetKey;

  while (TRUE) {
    Status = gBS->LocateHandleBuffer (
                    ByRegisterNotify,
                    NULL,
                    mTextInExInstallRegistration,
                    &HandleCount,
                    &HandleBuffer
                    );
    if (EFI_ERROR (Status)) {
      if (Status != EFI_NOT_FOUND) {
        ASSERT_EFI_ERROR (Status);
      }

      break;
    }

    ASSERT (HandleCount == 1);

    Status = gBS->HandleProtocol (
                    HandleBuffer[0],
                    &gEfiSimpleTextInputExProtocolGuid,
                    (VOID **)&SimpleTextInEx
                    );
    FreePool (HandleBuffer);
    if (EFI_ERROR (Status)) {
      ASSERT_EFI_ERROR (Status);
      continue;
    }

    // LCtrl + LShift + F6  →  cold reset, restoring display defaults
    ResetKey.Key.ScanCode            = SCAN_F6;
    ResetKey.Key.UnicodeChar         = CHAR_NULL;
    ResetKey.KeyState.KeyShiftState  = EFI_SHIFT_STATE_VALID |
                                       EFI_LEFT_CONTROL_PRESSED |
                                       EFI_LEFT_SHIFT_PRESSED;
    ResetKey.KeyState.KeyToggleState = 0;

    KeyNotifyHandle = NULL;

    Status = SimpleTextInEx->RegisterKeyNotify (
                               SimpleTextInEx,
                               &ResetKey,
                               ResetKeyHandler,
                               &KeyNotifyHandle
                               );
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_ERROR,
        "RK3576Dxe: Failed to register display reset key: %r\n",
        Status
        ));
    }
  }
}

STATIC
VOID
RegisterResetHandlers (
  VOID
  )
{
  EFI_EVENT  Event;

  Event = EfiCreateProtocolNotifyEvent (
            &gEfiSimpleTextInputExProtocolGuid,
            TPL_CALLBACK,
            OnTextInExInstallNotify,
            NULL,
            &mTextInExInstallRegistration
            );

  ASSERT (Event != NULL);
}

VOID
EFIAPI
ApplyDisplayVariables (
  VOID
  )
{
  // On RK3576, display hardware init is performed by the VOP2 and DW HDMI QP
  // DXE drivers which read the display PCDs directly.  Nothing to do here.
}

VOID
EFIAPI
SetupDisplayVariables (
  VOID
  )
{
  EFI_STATUS  Status;

  Status = InitializeDisplayVariables (FALSE);
  if (EFI_ERROR (Status)) {
    return;
  }

  RegisterResetHandlers ();
}
